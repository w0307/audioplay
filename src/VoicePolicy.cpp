#include "VoicePolicy.h"
#include "AnnouncementTable.h"

#include <algorithm>
#include <cmath>

/*
    根据 PLC 数据时效、车辆状态和场景优先级决定播报内容、静音状态和重复间隔。
    设备故障优先匹配具体故障码，再查设备通用录音和通用故障配置。缺少文案时使用内置文本。
*/

namespace audioplay_detail{

    void VoicePolicy::ObserveMode(OperatingMode mode, bool driving){
        // 过滤无效模式和重复模式
        if (mode == OperatingMode::Unknown || mode == mode_){
            return;
        }

        // 判断是不是第一次收到有效模式
        const bool had_valid_mode = mode_ != OperatingMode::Unknown;

        // 更新模式和事件编号
        mode_ = mode;
        ++mode_event_;
        // 首次有效模式仅记录，不生成播报事件
        // 行驶中切换仍更新模式与事件编号，但不留待播事件，停车后也不补播
        mode_pending_ = config_.mode_prompt_enabled && had_valid_mode && !driving;
    }

    void VoicePolicy::ResetMotion(){
        translating_ = false;
        sideways_ = false;
        turn_ = 0;
    }

    void VoicePolicy::ObserveMotion(const AudioState& s, bool plc_gap){
        if (!s.motion_valid || !s.driving || s.paused){
            ResetMotion();
            return;
        }

        // 恢复首帧可能已经在运动，清除旧状态后仍需按进入阈值判断。
        if (plc_gap){
            ResetMotion();
        }

        const double linear = std::hypot(s.vx_m_s, s.vy_m_s);
        if (linear >= config_.linear_enter){
            translating_ = true;
        }
        else if (linear <= config_.linear_exit){
            translating_ = false;
        }

        // 只识别纯横移，纵向和横向都有明显速度时使用运行提示。
        const double vx = std::abs(s.vx_m_s);
        const double vy = std::abs(s.vy_m_s);
        if (vy >= config_.linear_enter && vx <= config_.linear_exit){
            sideways_ = true;
        }
        else if (vy <= config_.linear_exit || vx >= config_.linear_enter){
            sideways_ = false;
        }

        if (s.omega_rad_s >= config_.angular_enter){
            turn_ = 1;
        }
        else if (s.omega_rad_s <= -config_.angular_enter){
            turn_ = -1;
        }
        else if (turn_ * s.omega_rad_s <= config_.angular_exit){
            // 只有同方向且仍高于退出阈值时才能沿用原转向，反向时立即清除。
            turn_ = 0;
        }
    }

    void VoicePolicy::OnPlaybackCompleted(const SceneKey& scene){
        if ((scene.scene == Scene::ManualMode || scene.scene == Scene::AutomaticMode) &&
            scene.event_id == mode_event_){
            mode_pending_ = false;
        }
    }

    VoiceDecision VoicePolicy::Evaluate(const AudioState& s, TimePoint now){
        // 调度器传入单调时钟时间，所有截止时间都按绝对时间计算。
        deadline_ = TimePoint::max();
        // 只有 PLC 帧能延长运动、充电和低电确认的有效期。
        const auto expiry = s.plc_received_at + config_.input_timeout;
        const bool stale = now >= expiry;

        if (!stale){
            deadline_ = expiry;
        }

        ObserveMode(s.mode, s.driving);

        // 未收到新的有效电量不能被当作确认；已确认低电不凭超时自动解除
        if (!stale && s.battery_valid){
            if (s.battery_percent >= config_.low_battery_recover){
                battery_low_ = false;
                battery_pending_ = false;
            }
            else if (!battery_low_ && s.battery_percent <= config_.low_battery_trigger){
                if (!battery_pending_){
                    battery_pending_ = true;
                    battery_since_ = now;
                }
                if (now >= battery_since_ + config_.low_battery_confirm){
                    battery_low_ = true;
                    battery_pending_ = false;
                }
                else{
                    deadline_ = std::min(deadline_, battery_since_ + config_.low_battery_confirm);
                }
            }
            else{
                battery_pending_ = false;
            }
        }
        else{
            battery_pending_ = false;
        }

        const Scene mode = mode_pending_ && s.mode != OperatingMode::Unknown
                               ? (mode_ == OperatingMode::Manual ? Scene::ManualMode : Scene::AutomaticMode)
                               : Scene::None;
        // 运动历史只取决于车辆状态，高优先级播报不影响其更新。
        Scene motion = Scene::None;
        if (stale){
            ResetMotion();
        }
        else{
            ObserveMotion(s);
            if (!translating_ && turn_ != 0){
                motion = Scene::Rotating;
            }
            else if (translating_){
                motion = turn_ > 0   ? Scene::LeftTurn
                         : turn_ < 0 ? Scene::RightTurn
                         : sideways_ ? Scene::Sideways
                                     : Scene::Running;
            }
        }

        Scene obstacle = Scene::None;
        if (s.obstacle_disabled){
            obstacle = Scene::ObstacleDisabled;
        }
        else if (s.obstacle && s.mode == OperatingMode::Automatic){
            obstacle = Scene::Obstacle;
        }

        const Scene candidates[] = {motion,
                                    mode,
                                    battery_low_ ? Scene::LowBattery : Scene::None,
                                    obstacle,
                                    !stale && s.charging ? Scene::Charging : Scene::None,
                                    !s.faults.empty() ? Scene::Fault : Scene::None,
                                    s.emergency_stop ? Scene::EmergencyStop : Scene::None};

        const SceneRule* selected = nullptr;
        for (const auto scene : candidates){
            if (scene == Scene::None){
                continue;
            }
            const auto& rule = RuleFor(scene);
            if (!selected || rule.priority < selected->priority){
                selected = &rule;
            }
        }

        if (!selected){
            return VoiceDecision();
        }

        // 直接使用已选中的规则，模式提示在下方改为单次播报。
        VoiceDecision decision;
        decision.key.scene = selected->scene;
        decision.active = true;
        decision.repeat = true;
        decision.repeat_gap = config_.repeat_interval;
        decision.default_text = selected->text;
        // 静音只控制出声，保留状态评估和未完成模式事件；调度器按 audible 变化取消当前任务。
        decision.audible = !s.voice_disabled;

        if (selected->scene == Scene::Fault){
            decision.key.detail = s.faults.front().stable_key;
            decision.default_text = s.faults.front().fallback_text;
        }
        else if (selected->scene == Scene::ManualMode || selected->scene == Scene::AutomaticMode){
            decision.repeat = false;
            decision.key.event_id = mode_event_;
        }
        return decision;
    }

    VoiceResource VoiceCatalog::Resolve(const VoiceDecision& d) const{
        VoiceResource r;
        auto it = resources_.end();
        if (d.key.scene == Scene::Fault && !d.key.detail.empty()){
            it = resources_.find("fault:" + d.key.detail);
        }
        // 精确设备故障码 > 设备通用录音 > 通用故障。通配只作用于资源，
        if (it == resources_.end() && d.key.scene == Scene::Fault &&
            d.key.detail.compare(0, 7, "device/") == 0){

            const auto slash = d.key.detail.find('/', 7);

            if (slash != std::string::npos){
                it = resources_.find("fault:" + d.key.detail.substr(0, slash) + "/*");
            }
        }

        if (it == resources_.end()){
            it = resources_.find(SceneName(d.key.scene));
        }

        if (it != resources_.end()){
            r = it->second;
        }

        if (r.fallback_text.empty()){
            r.fallback_text = d.default_text;
        }

        return r;
    }

} // namespace audioplay_detail
