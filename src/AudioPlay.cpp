#include "AudioPlay.h"
#include "FaultResolver.h"

#include <ros/package.h>

#include <algorithm>
#include <cmath>
#include <utility>

/*
    加载配置，将 /plc_res_nav_data、/nav_data 和 /state 的消息合并为车辆状态。
    处理各话题的超时与恢复，按需重算故障并向调度器提交最新快照。
*/

namespace audioplay_detail{
    namespace{
        // 各字段都要更新，调用处用 |= 避免逻辑短路跳过后续赋值。
        template <typename T> bool UpdateField(T& field, const T& value){
            if (field == value){
                return false;
            }

            field = value;
            return true;
        }

        OperatingMode PlcMode(int mode){
            switch (mode){
                case 1:
                    return OperatingMode::Automatic;
                case 2:
                    return OperatingMode::Manual;
                default:
                    return OperatingMode::Unknown;
            }
        }
    } // namespace

    bool AudioPlay::Init(){
        InitializeLogging();

        // launch 通过私有参数传入配置路径。显式指定的路径有误时直接报错。
        std::string config_path;
        if (private_nh_.hasParam("config_file")){
            if (!private_nh_.getParam("config_file", config_path) || config_path.empty()){
                ROS_ERROR("AudioPlay parameter ~config_file must be a non-empty string.");
                return false;
            }
        }
        else{
            // 直接使用 rosrun 启动时，从当前 ROS 环境中的 audioplay 包读取默认配置。
            const auto package_path = ros::package::getPath("audioplay");
            if (package_path.empty()){
                ROS_ERROR("Cannot locate the audioplay package. Check the ROS workspace environment.");
                return false;
            }
            config_path = package_path + "/config/audioplay.json";
        }

        RuntimeConfig config;
        std::string error;
        if (!LoadJsonConfig(config_path, config, error)){
            ROS_ERROR_STREAM("Cannot load AudioPlay config [" << config_path << "]: " << error);
            return false;
        }

        if (!config.enabled){
            ROS_INFO_STREAM("AudioPlay disabled by configuration: " << config_path);
            return true;
        }

        input_timeout_ = config.input_timeout;
        scheduler_ = std::make_unique<PlaybackScheduler>(std::move(config), audio_engine::CreatePlaybackEngine());
        if (!scheduler_->IsReady()){
            ROS_ERROR("AudioPlay engine initialization failed.");
            return false;
        }

        // PLC 队列保留短时间内的模式切换，NAV 和 State 各自更新自己的字段。
        plc_data_sub_ = nh_.subscribe(plc_status_.name, 10, &AudioPlay::PlcDataCallback, this);
        nav_data_sub_ = nh_.subscribe(nav_status_.name, 10, &AudioPlay::NavDataCallback, this);
        state_sub_ = nh_.subscribe(state_status_.name, 5, &AudioPlay::StateCallback, this);
        timeout_timer_ = nh_.createSteadyTimer(ros::WallDuration(0.1), &AudioPlay::CheckTopicTimeout, this);
        ROS_INFO_STREAM("AudioPlay started with " << config_path);
        return true;
    }

    bool AudioPlay::MarkReceived(TopicStatus& topic){
        const auto now = Clock::now();
        const bool expired = now - topic.last_received >= input_timeout_;
        const bool changed = !topic.received || topic.timed_out || expired;
        if (topic.timed_out){
            ROS_INFO_STREAM("AudioPlay input recovered: " << topic.name);
        }
        topic.received = true;
        topic.timed_out = false;
        topic.last_received = now;
        return changed;
    }

    void AudioPlay::PlcDataCallback(const common_msgs::plc_res_nav_data::ConstPtr& msg){
        auto& state = audio_state_;
        bool changed = MarkReceived(plc_status_);
        state.plc_received_at = plc_status_.last_received;

        // 手自动模式与行驶状态取自同一帧，行驶中切换不会在停车后补播。
        const bool valid = std::isfinite(msg->v_x) && std::isfinite(msg->v_y) && std::isfinite(msg->w);
        const bool moving = std::abs(msg->v_x) > 0.01 || std::abs(msg->v_y) > 0.01 || std::abs(msg->w) > 0.01;
        changed |= UpdateField(state.motion_valid, valid);
        changed |= UpdateField(state.driving, moving);
        changed |= UpdateField(state.vx_m_s, valid ? msg->v_x : 0.0);
        changed |= UpdateField(state.vy_m_s, valid ? msg->v_y : 0.0);
        changed |= UpdateField(state.omega_rad_s, valid ? msg->w : 0.0);
        changed |= UpdateField(state.mode, PlcMode(msg->status_auto_manual));
        changed |= UpdateField(state.charging, msg->status_charge == 1);
        changed |= UpdateField(state.obstacle, msg->status_avoid != 0);
        changed |= UpdateField(state.battery_valid, msg->capacity_remain >= 0 && msg->capacity_remain <= 100);
        changed |= UpdateField(state.battery_percent, static_cast<double>(msg->capacity_remain));

        // warn_info 属于 WARNING，不参与播报。故障码按无符号原值处理，例如 -1 表示 0xFFFF。
        bool faults_changed = UpdateField(raw_faults_.common, static_cast<std::uint16_t>(msg->error_normal));
        faults_changed |= UpdateField(raw_faults_.device_id, static_cast<std::uint8_t>(msg->id_error_device));
        faults_changed |=
            UpdateField(raw_faults_.device_code, static_cast<std::uint16_t>(msg->error_code_device));

        if (changed || faults_changed){
            UpdateAudioState(faults_changed);
        }
        else{
            scheduler_->RefreshPlc(state.plc_received_at);
        }
    }

    void AudioPlay::NavDataCallback(const common_msgs::nav_data::ConstPtr& msg){
        bool changed = MarkReceived(nav_status_);
        const auto mask = static_cast<std::uint8_t>(msg->flag_enable_func);
        changed |= UpdateField(audio_state_.obstacle_disabled, (mask & 0x01) != 0);
        changed |= UpdateField(audio_state_.voice_disabled, (mask & 0x04) != 0);

        // 触边和料车屏蔽变化时，必须重新过滤当前 PLC 故障。
        bool faults_changed = UpdateField(audio_state_.touch_disabled, (mask & 0x02) != 0);
        faults_changed |= UpdateField(audio_state_.cart_alarm_disabled, (mask & 0x08) != 0);
        faults_changed |= UpdateField(raw_faults_.ipc, static_cast<std::uint16_t>(msg->error_code));
        faults_changed |= UpdateField(raw_faults_.epc, msg->error_list_epc);

        // task_manager 的监控心跳超时分支只写入 56，其他编号不直接当作录音编号。
        faults_changed |= UpdateField(raw_faults_.rosnode, msg->id_voice == 56);
        if (changed || faults_changed){
            UpdateAudioState(faults_changed);
        }
    }

    void AudioPlay::StateCallback(const vda5050_msgs::State::ConstPtr& msg){
        // 慢速 State 只提供任务暂停和 RCS 任务异常，不能覆盖 PLC 与 NAV。
        bool changed = MarkReceived(state_status_);
        changed |= UpdateField(audio_state_.paused, static_cast<bool>(msg->paused));
        const bool rcs_task = std::any_of(msg->errors.begin(), msg->errors.end(),
                                          [](const vda5050_msgs::Error& error){
                                              return error.errorType == "ERROR_RCS_TASK";
                                          });

        const bool faults_changed = UpdateField(raw_faults_.rcs_task, rcs_task);
        if (changed || faults_changed){
            UpdateAudioState(faults_changed);
        }
    }

    void AudioPlay::CheckTopicTimeout(const ros::SteadyTimerEvent&){
        const auto now = Clock::now();
        bool need_update = false;

        for (auto* topic : {&plc_status_, &nav_status_, &state_status_}){
            if (topic->timed_out || now - topic->last_received < input_timeout_){
                continue;
            }

            topic->timed_out = true;
            ROS_WARN_STREAM("AudioPlay input timeout: " << topic->name);

            // 未收到首帧时没有历史数据。PLC 超时仍由 VoicePolicy 处理。
            if (!topic->received || topic == &plc_status_){
                continue;
            }

            if (topic == &nav_status_){
                // 清除过期的上位机故障，保留最后一次收到的 HMI 屏蔽设置。
                raw_faults_.ipc = 0;
                raw_faults_.epc.clear();
                raw_faults_.rosnode = false;
                need_update = true;
            }
            else if (topic == &state_status_){
                // 解除过期的任务暂停和 RCS 任务异常对播报的影响。
                audio_state_.paused = false;
                raw_faults_.rcs_task = false;
                need_update = true;
            }
        }

        // 同一轮多个话题超时，只重算并提交一次，保留其他来源的故障。
        if (need_update){
            UpdateAudioState(true);
        }
    }

    void AudioPlay::UpdateAudioState(bool faults_changed){
        if (faults_changed){
            ResolveFaults(raw_faults_, audio_state_);
        }

        if (scheduler_->UpdateState(audio_state_) != SubmitResult::Accepted){
            ROS_ERROR_THROTTLE(5.0, "AudioPlay scheduler rejected vehicle state.");
        }
    }
} // namespace audioplay_detail
