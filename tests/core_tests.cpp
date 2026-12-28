#include "TestSupport.h"
#include "FaultResolver.h"
#include "AnnouncementTable.h"
#include "PlaybackScheduler.h"
#include <fstream>
#include <algorithm>
#include <limits>
#include <thread>

/*
    验证配置解析、故障屏蔽、资源映射、运动判断和场景优先级。
    使用可控制播放结果的模拟引擎，检查并发提交、抢占、重试和线程退出。
*/

using namespace audioplay_detail;
using audio_engine::EngineOptions;
using audio_engine::IPlaybackEngine;
using audio_engine::PlaybackRequest;
using audio_engine::PlaybackResult;
namespace{
    struct Probe{
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<PlaybackRequest> starts;
        std::vector<PlaybackOutcome> outcomes;
        EngineOptions options;
        std::size_t active = 0, peak = 0, cancelled = 0;
        std::uint64_t finish_through = 0;
        bool fail = false, hold_cancel = false, init_ok = true;
        bool Wait(std::size_t count){
            std::unique_lock<std::mutex> lock(mutex);
            return changed.wait_for(lock, std::chrono::seconds(2),
                                    [this, count]{
                                        return starts.size() >= count;
                                    });
        }
        bool WaitFinished(std::size_t count){
            std::unique_lock<std::mutex> lock(mutex);
            return changed.wait_for(lock, std::chrono::seconds(2),
                                    [this, count]{
                                        return outcomes.size() >= count;
                                    });
        }
        void Finish(std::size_t count){
            std::lock_guard<std::mutex> lock(mutex);
            finish_through = count;
            changed.notify_all();
        }
        std::size_t Count(){
            std::lock_guard<std::mutex> lock(mutex);
            return starts.size();
        }
        std::string Last(){
            std::lock_guard<std::mutex> lock(mutex);
            return starts.back().text;
        }
    };
    class FakeBackend final : public IPlaybackEngine{
    public:
        explicit FakeBackend(std::shared_ptr<Probe> p) : p_(p){
        }
        bool Initialize(const EngineOptions& options, std::string& error) override{
            p_->options = options;
            error = "test init failure";
            return p_->init_ok;
        }
        PlaybackResult Play(const PlaybackRequest& job, const CancelToken& token) override{
            std::unique_lock<std::mutex> lock(p_->mutex);
            p_->starts.push_back(job);
            ++p_->active;
            p_->peak = std::max(p_->peak, p_->active);
            p_->changed.notify_all();
            const auto call_number = p_->starts.size();
            while (!p_->fail && call_number > p_->finish_through && (!token->load() || p_->hold_cancel)){
                p_->changed.wait_for(lock, Milliseconds(2));
            }
            PlaybackResult result;
            result.outcome = token->load() ? PlaybackOutcome::Cancelled
                             : p_->fail    ? PlaybackOutcome::Failed
                                           : PlaybackOutcome::Completed;
            if (result.outcome == PlaybackOutcome::Cancelled){
                ++p_->cancelled;
            }
            p_->outcomes.push_back(result.outcome);
            --p_->active;
            p_->changed.notify_all();
            return result;
        }

    private:
        std::shared_ptr<Probe> p_;
    };
    std::unique_ptr<IPlaybackEngine> Backend(const std::shared_ptr<Probe>& p){
        return std::unique_ptr<IPlaybackEngine>(new FakeBackend(p));
    }
    AudioState Running(){
        AudioState s;
        s.plc_received_at = Clock::now();
        s.driving = true;
        s.motion_valid = true;
        s.vx_m_s = 0.3;
        return s;
    }
    VoiceDecision At(VoicePolicy& p, AudioState s, int ms, bool fresh = true){
        const auto now = TimePoint() + Milliseconds(ms);
        if (fresh){
            s.plc_received_at = now;
        }
        return p.Evaluate(s, now);
    }
    void ConfigTests(){
        TempDirectory temp;
        const auto path = temp.path + "/audioplay.json";
        const auto load = [&](const std::string& json, RuntimeConfig& c){
            std::ofstream f(path.c_str());
            f << json;
            f.close();
            std::string error;
            return LoadJsonConfig(path, c, error);
        };
        RuntimeConfig c;
        CHECK(load(
            R"({"audio":{},"policy":{},"voices":{"running":{"file":"../audio/run.wav","text":"运行"}}})", c));
        CHECK(c.voices.at("running").file_path == temp.path + "/../audio/run.wav");
        CHECK(c.input_timeout == Milliseconds(3000));
        CHECK(c.mode_prompt_enabled);
        CHECK(load(R"({"audio":{},"policy":{"mode_prompt_ms":0},"voices":{}})", c));
        CHECK(!c.mode_prompt_enabled);
        CHECK(load(R"({"audio":{},"policy":{"mode_prompt_ms":1},"voices":{}})", c));
        CHECK(c.mode_prompt_enabled);
        CHECK(
            load(R"({"audio":{},"policy":{"mode_prompt_ms":0,"mode_prompt_enabled":true},"voices":{}})", c));
        CHECK(c.mode_prompt_enabled);
        CHECK(load(R"({"audio":{},"policy":{"mode_prompt_enabled":false},"voices":{}})", c));
        CHECK(!c.mode_prompt_enabled);
        CHECK(load(R"({"audio":{},"policy":{"obstacle_limit_ms":0},"voices":{}})", c));
        CHECK(c.repeat_interval == Milliseconds(1000));
        CHECK(c.retry_interval == Milliseconds(1000));
        CHECK(c.low_battery_confirm == Milliseconds(3000));
        for (
            const char* bad : {
                "{}",
                "{",
                R"({"audio":{"enabled":"true"},"policy":{},"voices":{}})",
                R"({"audio":{"enabled":1},"policy":{},"voices":{}})",
                R"({"audio":{"volume":true},"policy":{},"voices":{}})",
                R"({"audio":{"speed":1.0},"policy":{},"voices":{}})",
                R"({"audio":{},"policy":{},"voices":{}} extra)",
                R"({"audio":{"volume":2},"policy":{},"voices":{}})",
                R"({"audio":{"speed":1.5},"policy":{},"voices":{}})",
                R"({"audio":{},"policy":{"input_timeout_ms":0},"voices":{}})",
                R"({"audio":{},"policy":{"obstacle_limit_ms":-1},"voices":{}})",
                R"({"audio":{},"policy":{"repeat_interval_ms":-1},"voices":{}})",
                R"({"audio":{},"policy":{"mode_prompt_enabled":"true"},"voices":{}})",
                R"({"audio":{},"policy":{"low_battery_trigger_percent":30,"low_battery_recover_percent":20},"voices":{}})",
                R"({"audio":{},"policy":{},"voices":{"running":{"file":3}}})",
            }){
            CHECK(!load(bad, c));
        }
        CHECK(load(
            R"({"audio":{},"policy":{},"voices":{"running":{"text":"  "},"fault:device/2/3":{"text":"设备二故障"}}})",
            c));
        VoiceCatalog catalog(c);
        VoiceDecision d;
        d.key.scene = Scene::Running;
        d.default_text = "内置";
        CHECK(catalog.Resolve(d).fallback_text == "内置");
        d.key.scene = Scene::Fault;
        d.key.detail = "device/2/3";
        CHECK(catalog.Resolve(d).fallback_text == "设备二故障");
        CHECK(load(
            R"({"audio":{},"policy":{},"voices":{"running":{"text":"first","text":"last"}},"comment":"ignored"})",
            c));
        CHECK(c.voices.at("running").fallback_text == "last");
        ::unlink(path.c_str());
        ::rmdir(temp.path.c_str());
    }
    // 混合故障按原值保存。屏蔽和解除屏蔽均不要求 PLC 再次上报。
    void FaultTests(){
        RawFaultData raw;
        AudioState state;
        raw.ipc = 1u << 9;
        raw.epc = {"ERROR_SYSTEM", "ERROR_CPU_USAGE"};
        ResolveFaults(raw, state);
        CHECK(state.faults.empty());
        CHECK(!state.emergency_stop);

        raw.common = 0x1b;
        raw.device_id = 9;
        raw.device_code = static_cast<std::uint16_t>(-1);
        raw.ipc = 0x8000;
        raw.rcs_task = true;
        ResolveFaults(raw, state);
        CHECK(state.emergency_stop);
        CHECK(state.faults.size() == 6);
        CHECK(state.faults[0].stable_key == "common/1");
        CHECK(state.faults[1].stable_key == "common/3");
        CHECK(state.faults[2].stable_key == "common/4");
        CHECK(state.faults[3].stable_key == "device/9/65535");
        CHECK(state.faults[3].fallback_text.find("掉线") != std::string::npos);
        CHECK(state.faults[4].stable_key == "ipc/ERROR_NAVI_ARRIVE_NOT_FINISH");
        CHECK(state.faults[5].stable_key == "task/rcs");

        state.touch_disabled = true;
        state.cart_alarm_disabled = true;
        ResolveFaults(raw, state);
        CHECK(state.emergency_stop);
        CHECK(state.faults.size() == 4);
        CHECK(state.faults.front().stable_key == "common/3");
        CHECK(raw.common == 0x1b);
        state.touch_disabled = false;
        state.cart_alarm_disabled = false;
        ResolveFaults(raw, state);
        CHECK(state.faults.size() == 6);

        raw = RawFaultData();
        raw.rosnode = true;
        ResolveFaults(raw, state);
        CHECK(!state.emergency_stop);
        CHECK(state.faults.size() == 1);
        CHECK(state.faults.front().stable_key == "epc/ERROR_ROSNODE");
        raw.epc = {"ERROR_ROSNODE",
                   "ERROR_SYSTEM",
                   "ERROR_CPU_USAGE",
                   "ERROR_LASER",
                   "ERROR_LASER",
                   "ERROR_CAMERA",
                   "ERROR_IMU",
                   "ERROR_LOCALIZATION",
                   "ERROR_MEMORY_USAGE",
                   "ERROR_ROSMASTER_NODE",
                   "ERROR_PLC_RES_NAV_DATA_HZ",
                   "ERROR_PLC_RES_ACTION_DATA_HZ",
                   "ERROR_TRACKED_POSE",
                   "ERROR_QR_DATA",
                   "ERROR_PING_ABNORMAL",
                   "ERROR_RCS_SEND_ERROR"};
        ResolveFaults(raw, state);
        CHECK(state.faults.size() == 13);
        CHECK(state.faults.front().stable_key == "epc/ERROR_LASER");
        CHECK(state.faults.back().stable_key == "epc/ERROR_RCS_SEND_ERROR");
        for (const auto& fault : state.faults){
            CHECK(fault.order < 300);
            CHECK(!fault.fallback_text.empty());
        }
        std::reverse(raw.epc.begin(), raw.epc.end());
        ResolveFaults(raw, state);
        CHECK(state.faults.front().stable_key == "epc/ERROR_LASER");

        raw = RawFaultData();
        raw.common = 0x8000;
        ResolveFaults(raw, state);
        CHECK(state.faults.front().stable_key == "common/15");
        raw.common = 0;
        raw.device_id = 255;
        raw.device_code = 32768;
        ResolveFaults(raw, state);
        CHECK(state.faults.front().stable_key == "device/255/32768");
    }

    // 其他两个来源持续刷新时，不能让已过期的 PLC 速度、充电或低电确认继续生效。
    void SourceTimeoutTests(){
        RuntimeConfig config;
        config.input_timeout = Milliseconds(3000);
        VoicePolicy policy(config);
        AudioState state = Running();
        state.plc_received_at = TimePoint{};
        state.charging = true;
        state.battery_percent = 10;
        state.battery_valid = true;
        CHECK(At(policy, state, 0, false).key.scene == Scene::Charging);
        state.voice_disabled = true;
        CHECK(!At(policy, state, 2999, false).audible);
        state.voice_disabled = false;
        CHECK(!At(policy, state, 3000, false).active);
        state.charging = false;
        CHECK(!At(policy, state, 3100, false).active);
        CHECK(At(policy, state, 3200).key.scene == Scene::Running);
        CHECK(At(policy, state, 6200).key.scene == Scene::LowBattery);
        state.plc_received_at = TimePoint{} + Milliseconds(6200);
        CHECK(At(policy, state, 10000, false).key.scene == Scene::LowBattery);
        state.emergency_stop = true;
        CHECK(At(policy, state, 11000, false).key.scene == Scene::EmergencyStop);
    }

    void RecordingMappingTests(){
        RuntimeConfig c;
        std::string error;
        CHECK(LoadJsonConfig(AUDIOPLAY_RECORDINGS_CONFIG, c, error));
        c.mode_prompt_enabled = false;
        VoiceCatalog catalog(c);
        AudioState masked_state;
        masked_state.obstacle_disabled = true;
        VoicePolicy mask_policy(c);
        const auto masked_resource = catalog.Resolve(At(mask_policy, masked_state, 0));
        CHECK(masked_resource.file_path == "/home/hx/audio/010.mp3");
        CHECK(masked_resource.fallback_text == "障碍物屏蔽中，请注意避让。");

        const auto resolve = [&](const RawFaultData& raw){
            AudioState state;
            ResolveFaults(raw, state);
            VoicePolicy policy(c);
            return catalog.Resolve(At(policy, state, 0));
        };

        // 下标与 PLC / IPC 的原始位号对应，空文件走文本兜底。
        const std::vector<std::string> common = {"043.mp3", "044.mp3", "050.mp3", "041.mp3",
                                                 "041.mp3", "100.mp3", ""};
        const std::vector<std::string> ipc = {
            "103.mp3", "104.mp3", "055.mp3", "106.mp3", "", "108.mp3", "109.mp3", "",
            "111.mp3", "",        "113.mp3", "",        "", "",        "",        ""};
        for (unsigned bit = 0; bit < ipc.size(); ++bit){
            RawFaultData raw;
            if (bit < common.size()){
                raw.common = 1u << bit;
                const auto resource = resolve(raw);
                CHECK(resource.file_path.substr(resource.file_path.find_last_of('/') + 1) == common[bit]);
                CHECK(!resource.fallback_text.empty());
            }

            raw.common = 0;
            raw.ipc = 1u << bit;
            const auto resource = resolve(raw);
            CHECK(resource.file_path.substr(resource.file_path.find_last_of('/') + 1) == ipc[bit]);
            CHECK(resource.fallback_text.empty() == (bit == 9));
        }

        RawFaultData raw;
        raw.device_code = 65535;
        for (int id = 1; id <= 16; ++id){
            raw.device_id = id;
            const auto resource = resolve(raw);
            if (id == 6 || id == 15 || id == 16){
                CHECK(resource.file_path.empty());
            }
            else{
                CHECK(resource.file_path.find("/0" + std::to_string(id + 60) + ".mp3") != std::string::npos);
            }
            if (id >= 9){
                CHECK(resource.fallback_text.find("掉线") != std::string::npos);
            }
        }
        raw.device_code = 80;
        raw.device_id = 42;
        CHECK(resolve(raw).file_path.empty());
        raw.device_id = 1;
        CHECK(resolve(raw).file_path.find("061.mp3") != std::string::npos);

        VoiceDecision d;
        d.key.scene = Scene::Fault;
        d.key.detail = "device/9/65535";
        d.default_text = "精确故障文案";
        CHECK(catalog.Resolve(d).file_path.find("069.mp3") != std::string::npos);
        CHECK(catalog.Resolve(d).fallback_text == d.default_text);
        c.voices["fault:device/9/65535"].file_path = "/specific/offline.mp3";
        CHECK(VoiceCatalog(c).Resolve(d).file_path == "/specific/offline.mp3");
        c.voices["fault:device/9/65535"].file_path.clear(); // 空精确项表示该码直接TTS。
        CHECK(VoiceCatalog(c).Resolve(d).file_path.empty());
        d.key.detail = "device/9/7";
        CHECK(VoiceCatalog(c).Resolve(d).file_path.find("069.mp3") != std::string::npos);
        d.key.detail = "device/90/7";
        CHECK(VoiceCatalog(c).Resolve(d).file_path.empty()); // 不按字符串前缀误匹配设备9。

        VoicePolicy sideways(c);
        auto s = Running();
        s.vx_m_s = 0;
        s.vy_m_s = 0.2;
        auto motion = At(sideways, s, 0);
        CHECK(motion.key.scene == Scene::Sideways);
        CHECK(RuleFor(motion.key.scene).priority == 7);
        CHECK(catalog.Resolve(motion).file_path.find("009.mp3") != std::string::npos);
        CHECK(catalog.Resolve(motion).fallback_text == "车辆横移中，请注意安全。");
        s.vx_m_s = 0.015;
        s.vy_m_s = 0.015;
        CHECK(At(sideways, s, 1).key.scene == Scene::Sideways);
        s.vx_m_s = 0.03;
        CHECK(At(sideways, s, 2).key.scene == Scene::Running);
        s.vx_m_s = 0;
        s.vy_m_s = -0.2;
        CHECK(At(sideways, s, 3).key.scene == Scene::Sideways);
        s.omega_rad_s = 0.2;
        CHECK(At(sideways, s, 4).key.scene == Scene::LeftTurn);
        s.omega_rad_s = 0;
        s.paused = true;
        CHECK(!At(sideways, s, 5).active);
        s.paused = false;
        s.emergency_stop = true;
        CHECK(At(sideways, s, 6).key.scene == Scene::EmergencyStop);
    }
    void MotionHistoryTests(){
        RuntimeConfig config;
        VoicePolicy policy(config);
        auto s = Running();
        s.mode = OperatingMode::Automatic;
        s.omega_rad_s = 0.2;
        CHECK(At(policy, s, 0).key.scene == Scene::LeftTurn);

        // 障碍物抢占时停车。重新起步未达到转向进入阈值，不继承之前的左转。
        s.obstacle = true;
        s.driving = false;
        s.vx_m_s = 0;
        s.omega_rad_s = 0;
        CHECK(At(policy, s, 1).key.scene == Scene::Obstacle);
        s.obstacle = false;
        s.driving = true;
        s.vx_m_s = 0.3;
        s.omega_rad_s = 0.08;
        CHECK(At(policy, s, 2).key.scene == Scene::Running);

        // 同方向保留滞回。直接反向时先退出旧方向，达到进入阈值才切换。
        for (int sign : {1, -1}){
            VoicePolicy turning(config);
            const auto direction = sign > 0 ? Scene::LeftTurn : Scene::RightTurn;
            const auto opposite = sign > 0 ? Scene::RightTurn : Scene::LeftTurn;
            s.omega_rad_s = sign * config.angular_enter;
            CHECK(At(turning, s, 0).key.scene == direction);
            s.omega_rad_s = sign * 0.08;
            CHECK(At(turning, s, 1).key.scene == direction);
            s.omega_rad_s = -sign * 0.08;
            CHECK(At(turning, s, 2).key.scene == Scene::Running);
            s.omega_rad_s = -sign * config.angular_enter;
            CHECK(At(turning, s, 3).key.scene == opposite);
        }

        // 两次评估之间即使停车帧被覆盖，也不能带回上一次的转向。
        s.omega_rad_s = 0.2;
        CHECK(At(policy, s, 3).key.scene == Scene::LeftTurn);
        AudioState stopped;
        stopped.motion_valid = true;
        policy.ObserveMotion(stopped);
        s.omega_rad_s = 0.08;
        CHECK(At(policy, s, 4).key.scene == Scene::Running);

        // 断流恢复帧先于超时检查到达时，清除旧方向，并允许新方向立即生效。
        s.omega_rad_s = 0.2;
        CHECK(At(policy, s, 5).key.scene == Scene::LeftTurn);
        s.omega_rad_s = 0.08;
        policy.ObserveMotion(s, true);
        CHECK(At(policy, s, 3005).key.scene == Scene::Running);
        s.omega_rad_s = -0.2;
        policy.ObserveMotion(s, true);
        s.omega_rad_s = -0.08;
        CHECK(At(policy, s, 6010).key.scene == Scene::RightTurn);

        // 急停播报期间，暂停、无效速度和 PLC 超时均需清空平移、横移和转向历史。
        const auto check_reset = [&](AudioState interrupted, bool timeout){
            VoicePolicy motion(config);
            auto moving = Running();
            moving.vx_m_s = 0;
            moving.vy_m_s = 0.3;
            moving.omega_rad_s = -0.2;
            CHECK(At(motion, moving, 0).key.scene == Scene::RightTurn);
            interrupted.emergency_stop = true;
            interrupted.plc_received_at = TimePoint{};
            CHECK(At(motion, interrupted, 3000, !timeout).key.scene == Scene::EmergencyStop);

            moving.vy_m_s = 0.015;
            moving.omega_rad_s = -0.08;
            CHECK(!At(motion, moving, 3001).active);
            moving.vx_m_s = 0.015;
            CHECK(At(motion, moving, 3002).key.scene == Scene::Running);
        };
        s.paused = true;
        check_reset(s, false);
        s.paused = false;
        s.motion_valid = false;
        check_reset(s, false);
        check_reset(Running(), true);
    }

    void PolicyTests(){
        RuntimeConfig c;
        c.mode_prompt_enabled = false;
        c.input_timeout = Milliseconds(100000);
        VoicePolicy p(c);
        auto s = Running();
        s.mode = OperatingMode::Automatic;
        s.emergency_stop = true;
        s.obstacle = true;
        s.charging = true;
        CHECK(At(p, s, 0).key.scene == Scene::EmergencyStop);
        s.emergency_stop = false;
        Fault f;
        f.stable_key = "a";
        f.fallback_text = "故障";
        s.faults.push_back(f);
        CHECK(At(p, s, 1).key.scene == Scene::Fault);
        s.faults.clear();
        CHECK(At(p, s, 2).key.scene == Scene::Charging);
        s.charging = false;
        CHECK(At(p, s, 3).key.scene == Scene::Obstacle);
        s.obstacle = false;
        CHECK(At(p, s, 4).key.scene == Scene::Running);
        s.omega_rad_s = 0.11;
        CHECK(At(p, s, 5).key.scene == Scene::LeftTurn);
        s.omega_rad_s = 0.08;
        CHECK(At(p, s, 6).key.scene == Scene::LeftTurn);
        s.omega_rad_s = 0.06;
        CHECK(At(p, s, 7).key.scene == Scene::Running);
        s.omega_rad_s = -0.11;
        CHECK(At(p, s, 8).key.scene == Scene::RightTurn);
        s.vx_m_s = 0;
        CHECK(At(p, s, 9).key.scene == Scene::Rotating);
        s.paused = true;
        CHECK(!At(p, s, 10).active);

        c.mode_prompt_enabled = false;
        c.input_timeout = Milliseconds(3000);
        c.low_battery_confirm = Milliseconds(2000);
        VoicePolicy battery(c);
        s = Running();
        s.battery_valid = true;
        s.battery_percent = 19;
        CHECK(At(battery, s, 0).key.scene == Scene::Running);
        CHECK(At(battery, s, 1000).key.scene == Scene::Running);
        CHECK(At(battery, s, 2000).key.scene == Scene::LowBattery);
        s.battery_percent = 24;
        CHECK(At(battery, s, 2100).key.scene == Scene::LowBattery);
        s.battery_percent = 25;
        CHECK(At(battery, s, 2200).key.scene == Scene::Running);
        VoicePolicy stale(c);
        s = Running();
        s.plc_received_at = TimePoint{};
        CHECK(At(stale, s, 0).active);
        CHECK(!At(stale, s, 3000, false).active);
        s.emergency_stop = true;
        CHECK(At(stale, s, 4000, false).key.scene == Scene::EmergencyStop);
        c.low_battery_confirm = Milliseconds(4000);
        VoicePolicy no_confirm(c);
        s = Running();
        s.plc_received_at = TimePoint{};
        s.battery_valid = true;
        s.battery_percent = 0;
        CHECK(At(no_confirm, s, 0).key.scene == Scene::Running);
        CHECK(!At(no_confirm, s, 4000, false).active);
    }
    void ObstaclePolicyTests(){
        RuntimeConfig c;
        c.mode_prompt_enabled = false;
        for (const auto mode : {OperatingMode::Automatic, OperatingMode::Manual, OperatingMode::Unknown}){
            for (const bool driving : {false, true}){
                for (const bool obstacle : {false, true}){
                    VoicePolicy policy(c);
                    auto s = Running();
                    s.mode = mode;
                    s.driving = driving;
                    s.obstacle = obstacle;
                    const auto expected = obstacle && mode == OperatingMode::Automatic ? Scene::Obstacle
                                          : driving                                    ? Scene::Running
                                                                                       : Scene::None;
                    auto d = At(policy, s, 0);
                    CHECK(d.key.scene == expected);
                    if (expected == Scene::Obstacle){
                        CHECK(d.active && d.audible && d.repeat);
                        s.paused = true;
                        s.plc_received_at = TimePoint{};
                        d = At(policy, s, 60000, false); // 旧窗口及输入超时均不截断自动模式障碍。
                        CHECK(d.key.scene == Scene::Obstacle && d.active && d.audible && d.repeat);
                        CHECK(policy.NextDeadline() == TimePoint::max());
                    }
                }
            }
        }
        VoicePolicy preempted(c);
        AudioState s;
        s.mode = OperatingMode::Automatic;
        s.obstacle = true;
        CHECK(At(preempted, s, 0).key.scene == Scene::Obstacle);
        s.emergency_stop = true;
        CHECK(At(preempted, s, 10000).key.scene == Scene::EmergencyStop);
        s.emergency_stop = false;
        CHECK(At(preempted, s, 60000).key.scene == Scene::Obstacle);
        s.obstacle = false;
        CHECK(!At(preempted, s, 60001).active);
        s.obstacle = true;
        CHECK(At(preempted, s, 60002).key.scene == Scene::Obstacle);
        s.mode = OperatingMode::Unknown;
        CHECK(!At(preempted, s, 60003).active);

        RuntimeConfig prompts_config;
        VoicePolicy prompts(prompts_config);
        s = AudioState();
        s.mode = OperatingMode::Automatic;
        s.obstacle = true;
        CHECK(At(prompts, s, 0).key.scene == Scene::Obstacle); // 首次仅记录模式，但障碍照常播报。
        s.mode = OperatingMode::Manual;
        const auto manual = At(prompts, s, 1);
        CHECK(manual.key.scene == Scene::ManualMode && !manual.repeat);
        prompts.OnPlaybackCompleted(manual.key);
        CHECK(!At(prompts, s, 2).active);
        s.mode = OperatingMode::Automatic;
        CHECK(At(prompts, s, 3).key.scene == Scene::Obstacle);
        s.obstacle = false;
        const auto automatic = At(prompts, s, 4);
        CHECK(automatic.key.scene == Scene::AutomaticMode && !automatic.repeat);
        prompts.OnPlaybackCompleted(automatic.key);
        CHECK(!At(prompts, s, 5).active);
    }
    void MaskPolicyTests(){
        AudioState state;
        CHECK(!state.obstacle_disabled && !state.voice_disabled);
        state.emergency_stop = false;
        state.mode = OperatingMode::Automatic;
        state.obstacle = true;
        state.vx_m_s = 0.3;
        RuntimeConfig c;
        c.mode_prompt_enabled = false;
        for (const bool obstacle_disabled : {false, true}){
            for (const bool voice_disabled : {false, true}){
                for (const bool driving : {false, true}){
                    state.obstacle_disabled = obstacle_disabled;
                    state.voice_disabled = voice_disabled;
                    state.driving = driving;
                    const auto snapshot = state;
                    CHECK(snapshot.obstacle && snapshot.obstacle_disabled == obstacle_disabled &&
                          snapshot.voice_disabled == voice_disabled);
                    VoicePolicy policy(c);
                    const auto decision = At(policy, snapshot, 0);
                    const auto expected = obstacle_disabled ? Scene::ObstacleDisabled : Scene::Obstacle;
                    CHECK(decision.key.scene == expected);
                    CHECK(decision.active && decision.repeat && decision.audible == !voice_disabled);
                    CHECK(RuleFor(decision.key.scene).priority == RuleFor(Scene::Obstacle).priority);
                }
            }
        }
        const auto check_muted = [&](AudioState snapshot, Scene expected){
            VoicePolicy policy(c);
            snapshot.voice_disabled = true;
            const auto muted = At(policy, snapshot, 0);
            CHECK(muted.key.scene == expected && muted.active && !muted.audible);
            snapshot.voice_disabled = false;
            const auto unmuted = At(policy, snapshot, 1);
            CHECK(unmuted.key.scene == expected && unmuted.audible);
        };
        auto s = Running();
        check_muted(s, Scene::Running);
        s.obstacle_disabled = true;
        check_muted(s, Scene::ObstacleDisabled);
        s.emergency_stop = true;
        check_muted(s, Scene::EmergencyStop);
        s = Running();
        Fault fault;
        fault.stable_key = "test";
        fault.fallback_text = "故障";
        s.obstacle_disabled = true;
        s.faults.push_back(fault);
        check_muted(s, Scene::Fault);
        s = Running();
        s.obstacle_disabled = true;
        s.charging = true;
        check_muted(s, Scene::Charging);

        c.low_battery_confirm = Milliseconds(2000);
        VoicePolicy battery(c);
        s = Running();
        s.voice_disabled = true;
        s.battery_valid = true;
        s.battery_percent = 19;
        CHECK(At(battery, s, 0).key.scene == Scene::Running);
        auto low = At(battery, s, 2000);
        CHECK(low.key.scene == Scene::LowBattery && !low.audible);
        s.voice_disabled = false;
        low = At(battery, s, 2001);
        CHECK(low.key.scene == Scene::LowBattery && low.audible);

        RuntimeConfig mode_config;
        VoicePolicy modes(mode_config);
        s = AudioState();
        s.voice_disabled = true;
        s.mode = OperatingMode::Manual;
        CHECK(!At(modes, s, 0).active);
        s.mode = OperatingMode::Automatic;
        const auto old = At(modes, s, 1);
        CHECK(old.key.scene == Scene::AutomaticMode && !old.audible && !old.repeat);
        s.mode = OperatingMode::Manual;
        const auto latest = At(modes, s, 2);
        CHECK(latest.key.scene == Scene::ManualMode && !latest.audible &&
              latest.key.event_id != old.key.event_id);
        modes.OnPlaybackCompleted(old.key);
        s.voice_disabled = false;
        const auto resumed = At(modes, s, 3);
        CHECK(resumed.key.scene == Scene::ManualMode && resumed.audible &&
              resumed.key.event_id == latest.key.event_id);
        modes.OnPlaybackCompleted(resumed.key);
        CHECK(!At(modes, s, 4).active);
    }
    void MaskSchedulerTests(){
        RuntimeConfig c;
        {
            const std::string mask_prompt = "障碍物屏蔽中，请注意避让。";
            AudioState state;
            state.emergency_stop = false;
            state.mode = OperatingMode::Automatic;
            state.obstacle = true;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() == "前方有障碍物，请注意避让。");
            state.obstacle_disabled = true;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == mask_prompt);

            state.mode = OperatingMode::Manual;
            state.obstacle = false;
            scheduler.UpdateState(state);
            probe->Finish(2);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == mask_prompt);

            state.emergency_stop = true;
            RawFaultData raw;
            raw.common = 3;
            ResolveFaults(raw, state);
            scheduler.UpdateState(state);
            CHECK(probe->Wait(4));
            CHECK(probe->Last() == "急停已触发，请检查并复位。");
            state.emergency_stop = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(5));
            CHECK(probe->Last() == "触碰保护已触发，请检查。");
            ResolveFaults(RawFaultData(), state);
            scheduler.UpdateState(state);
            CHECK(probe->Wait(6));
            CHECK(probe->Last() == mask_prompt);

            state.voice_disabled = true;
            scheduler.UpdateState(state);
            CHECK(probe->WaitFinished(6));
            state.mode = OperatingMode::Automatic;
            state.obstacle = true;
            scheduler.UpdateState(state);
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 6;
                                               }));
            }
            state.voice_disabled = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(7));
            CHECK(probe->Last() == mask_prompt);
            state.obstacle_disabled = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(8));
            CHECK(probe->Last() == "前方有障碍物，请注意避让。");
            state.obstacle = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(9));
            CHECK(probe->Last() == "自动模式已开启。");
            probe->Finish(9);
            CHECK(probe->WaitFinished(9));
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 7);
        }
        {
            AudioState state;
            state.mode = OperatingMode::Manual;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            state.voice_disabled = true;
            scheduler.UpdateState(state);
            CHECK(probe->WaitFinished(1));
            state.mode = OperatingMode::Manual;
            scheduler.UpdateState(state);
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 1;
                                               }));
            }
            state.voice_disabled = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "手动模式已开启。");
            probe->Finish(2);
            CHECK(probe->WaitFinished(2));
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 2;
                                               }));
            }
            state.voice_disabled = true;
            scheduler.UpdateState(state);
            state.voice_disabled = false;
            scheduler.UpdateState(state);
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 2;
                                               }));
            }
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 1);
        }
    }
    void ModePolicyTests(){
        for (const auto initial : {OperatingMode::Manual, OperatingMode::Automatic}){
            RuntimeConfig config;
            VoicePolicy fresh(config);
            AudioState state;
            CHECK(!At(fresh, state, 0).active);
            state.mode = initial;
            CHECK(!At(fresh, state, 1).active); // 首次有效模式仅记录。
            CHECK(!At(fresh, state, 2).active);
            state.mode = OperatingMode::Unknown;
            CHECK(!At(fresh, state, 3).active);
            state.mode = initial;
            CHECK(!At(fresh, state, 4).active); // 未知后恢复相同模式也不触发。
            state.mode = initial == OperatingMode::Manual ? OperatingMode::Automatic : OperatingMode::Manual;
            const auto changed = At(fresh, state, 5);
            CHECK(changed.key.scene ==
                  (initial == OperatingMode::Manual ? Scene::AutomaticMode : Scene::ManualMode));
            CHECK(!changed.repeat);
            fresh.OnPlaybackCompleted(changed.key);
            CHECK(!At(fresh, state, 6).active);
        }
        RuntimeConfig c;
        VoicePolicy policy(c);
        auto s = Running();
        s.driving = false;
        s.mode = OperatingMode::Automatic;
        CHECK(!At(policy, s, 0).active);
        s.mode = OperatingMode::Manual;
        const auto first = At(policy, s, 1);
        CHECK(first.key.scene == Scene::ManualMode && !first.repeat);
        // 超过原3秒窗口且不再收到State，句子仍等待播放完成。
        CHECK(At(policy, s, 4000, false).key.scene == Scene::ManualMode);
        policy.OnPlaybackCompleted(first.key);
        s.driving = true;
        CHECK(At(policy, s, 5000).key.scene == Scene::Running);
        s.mode = OperatingMode::Unknown;
        CHECK(At(policy, s, 5100).key.scene == Scene::Running);
        s.mode = OperatingMode::Manual;
        CHECK(At(policy, s, 5200).key.scene == Scene::Running);

        // 接收层观察到往返切换，即使选中场景同为手动，也必须是新的待播事件。
        policy.ObserveMode(OperatingMode::Automatic, false);
        policy.ObserveMode(OperatingMode::Manual, false);
        policy.OnPlaybackCompleted(first.key);
        const auto latest = At(policy, s, 6000);
        CHECK(latest.key.scene == Scene::ManualMode && latest.key.event_id != first.key.event_id);
        s.emergency_stop = true;
        CHECK(At(policy, s, 6100).key.scene == Scene::EmergencyStop);
        s.emergency_stop = false;
        CHECK(At(policy, s, 6200).key.event_id == latest.key.event_id);
        policy.OnPlaybackCompleted(latest.key);
        CHECK(At(policy, s, 6300).key.scene == Scene::Running);
        s.driving = false;
        s.mode = OperatingMode::Automatic;
        const auto automatic = At(policy, s, 6400);
        CHECK(automatic.key.scene == Scene::AutomaticMode && !automatic.repeat);
        policy.OnPlaybackCompleted(automatic.key);
        s.driving = true;
        CHECK(At(policy, s, 6500).key.scene == Scene::Running);

        VoicePolicy moving(c);
        auto driving = Running();
        driving.mode = OperatingMode::Automatic;
        CHECK(At(moving, driving, 0).key.scene == Scene::Running); // 首次在行驶中上报也不提示。
        driving.driving = false;
        CHECK(!At(moving, driving, 1).active);
        driving.mode = OperatingMode::Manual;
        const auto stopped = At(moving, driving, 2);
        CHECK(stopped.key.scene == Scene::ManualMode && !stopped.repeat);
        driving.driving = true;
        CHECK(At(moving, driving, 3).key.event_id == stopped.key.event_id); // 起步不截断停车时的提示。
        moving.OnPlaybackCompleted(stopped.key);
        CHECK(At(moving, driving, 4).key.scene == Scene::Running);
        driving.mode = OperatingMode::Automatic;
        CHECK(At(moving, driving, 5).key.scene == Scene::Running);
        driving.driving = false;
        CHECK(!At(moving, driving, 6).active); // 行驶切换后停车不补播。
        driving.driving = true;
        driving.mode = OperatingMode::Manual;
        CHECK(At(moving, driving, 7).key.scene == Scene::Running);
        driving.driving = false;
        CHECK(!At(moving, driving, 8).active);
        driving.mode = OperatingMode::Automatic;
        const auto pending = At(moving, driving, 9);
        CHECK(pending.key.scene == Scene::AutomaticMode);
        driving.driving = true;
        driving.mode = OperatingMode::Manual;
        CHECK(At(moving, driving, 10).key.scene == Scene::Running); // 行驶中的新切换清除旧待播事件。
        driving.driving = false;
        CHECK(!At(moving, driving, 11).active);
        driving.mode = OperatingMode::Automatic;
        const auto next = At(moving, driving, 12);
        CHECK(next.key.scene == Scene::AutomaticMode && next.key.event_id > pending.key.event_id);
        moving.OnPlaybackCompleted(pending.key);
        CHECK(At(moving, driving, 13).key.event_id == next.key.event_id);
        moving.OnPlaybackCompleted(next.key);
        CHECK(!At(moving, driving, 14).active);
        c.mode_prompt_enabled = false;
        VoicePolicy disabled(c);
        s.driving = false;
        CHECK(!At(disabled, s, 0).active);
        s.mode = OperatingMode::Manual;
        CHECK(!At(disabled, s, 1).active);
        s.driving = true;
        CHECK(At(disabled, s, 2).key.scene == Scene::Running);
    }
    void ModeSchedulerTests(){
        RuntimeConfig c;
        c.repeat_interval = Milliseconds(20);
        c.voices["manual_mode"].file_path = "/recordings/manual_mode.wav";
        c.voices["automatic_mode"].file_path = "/recordings/automatic_mode.wav";
        for (const auto initial : {OperatingMode::Manual, OperatingMode::Automatic}){
            AudioState state;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            state.mode = initial;
            for (int i = 0; i < 100; ++i){
                scheduler.UpdateState(state);
            }
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return !probe->starts.empty();
                                               }));
            }
            state.mode = initial == OperatingMode::Manual ? OperatingMode::Automatic : OperatingMode::Manual;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() ==
                  (state.mode == OperatingMode::Manual ? "手动模式已开启。" : "自动模式已开启。"));
            probe->Finish(1);
            CHECK(probe->WaitFinished(1));
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 0);
        }
        {
            AudioState state;
            state.mode = OperatingMode::Manual;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() == "自动模式已开启。");
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->starts.back().file_path == "/recordings/automatic_mode.wav");
            }
            probe->Finish(1);
            CHECK(probe->WaitFinished(1));
            for (int i = 0; i < 100; ++i){
                scheduler.UpdateState(state);
            }
            std::this_thread::sleep_for(Milliseconds(60));
            CHECK(probe->Count() == 1);
            state.mode = OperatingMode::Manual;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "手动模式已开启。");
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->starts.back().file_path == "/recordings/manual_mode.wav");
            }
            // 录音/TTS长于3秒时，原提示窗口及输入超时都不能截断本次句子。
            std::this_thread::sleep_for(Milliseconds(3200));
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->active == 1 && probe->cancelled == 0);
            }
            for (int i = 0; i < 100; ++i){
                scheduler.UpdateState(state);
            }
            probe->Finish(2);
            CHECK(probe->WaitFinished(2));
            std::this_thread::sleep_for(Milliseconds(60));
            CHECK(probe->Count() == 2);
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "自动模式已开启。");
            probe->Finish(3);
            CHECK(probe->WaitFinished(3));
            std::this_thread::sleep_for(Milliseconds(60));
            CHECK(probe->Count() == 3);
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 0);
        }
        {
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            auto s = Running();
            s.driving = false;
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            s.mode = OperatingMode::Manual;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(1));
            s.emergency_stop = true;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "急停已触发，请检查并复位。");
            s.emergency_stop = false;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "手动模式已开启。");
            s.driving = true;
            scheduler.UpdateState(s);
            probe->Finish(3);
            CHECK(probe->Wait(4));
            CHECK(probe->Last() == "车辆正在运行，请注意安全。");
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->outcomes[2] == PlaybackOutcome::Completed);
            }
            // 播完释放模式优先级；之后的急停解除不能再次播报已完成的模式。
            s.emergency_stop = true;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(5));
            s.emergency_stop = false;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(6));
            CHECK(probe->Last() == "车辆正在运行，请注意安全。");
            scheduler.Shutdown();
            CHECK(probe->peak == 1);
        }
        {
            auto probe = std::make_shared<Probe>();
            probe->hold_cancel = true;
            PlaybackScheduler scheduler(c, Backend(probe));
            AudioState s;
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            s.mode = OperatingMode::Manual;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(1));
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            s.mode = OperatingMode::Manual;
            scheduler.UpdateState(s);
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            std::this_thread::sleep_for(Milliseconds(40));
            CHECK(probe->Count() == 1);
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                probe->hold_cancel = false;
                probe->changed.notify_all();
            }
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "自动模式已开启。");
            probe->Finish(2);
            CHECK(probe->WaitFinished(2));
            scheduler.UpdateState(s);
            std::this_thread::sleep_for(Milliseconds(60));
            CHECK(probe->Count() == 2);
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 1);
        }
        {
            auto probe = std::make_shared<Probe>();
            probe->fail = true;
            c.retry_interval = Milliseconds(100);
            PlaybackScheduler scheduler(c, Backend(probe));
            AudioState s;
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            s.mode = OperatingMode::Manual;
            scheduler.UpdateState(s);
            CHECK(probe->WaitFinished(1));
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                probe->fail = false;
            }
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "手动模式已开启。");
            probe->Finish(2);
            CHECK(probe->WaitFinished(2));
            scheduler.UpdateState(s);
            std::this_thread::sleep_for(Milliseconds(150));
            CHECK(probe->Count() == 2);
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 0);
        }
        {
            AudioState state;
            state.mode = OperatingMode::Manual;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() == "自动模式已开启。");
            // 不完成当前句子，直接上报高优先级障碍，必须取消模式提示并切换。
            state.obstacle = true;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "前方有障碍物，请注意避让。");
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->outcomes[0] == PlaybackOutcome::Cancelled);
            }
            state.obstacle = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "自动模式已开启。");
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->outcomes[1] == PlaybackOutcome::Cancelled);
            }
            probe->Finish(3);
            CHECK(probe->WaitFinished(3));
            scheduler.UpdateState(state);
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 3;
                                               }));
            }
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 2);
        }
        {
            AudioState state;
            state.mode = OperatingMode::Automatic;
            state.obstacle = true;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() == "前方有障碍物，请注意避让。");
            state.mode = OperatingMode::Manual;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "手动模式已开启。");
            probe->Finish(2);
            CHECK(probe->WaitFinished(2));
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 2;
                                               }));
            }
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "前方有障碍物，请注意避让。");
            state.obstacle = false;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(4));
            CHECK(probe->Last() == "自动模式已开启。");
            probe->Finish(4);
            CHECK(probe->WaitFinished(4));
            scheduler.Shutdown();
            CHECK(probe->peak == 1);
        }
        {
            AudioState state;
            state.motion_valid = true;
            state.plc_received_at = Clock::now();
            state.driving = true;
            state.vx_m_s = 0.3;
            state.mode = OperatingMode::Manual;
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(state);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() == "车辆正在运行，请注意安全。");
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            state.mode = OperatingMode::Manual;
            scheduler.UpdateState(state);
            state.driving = false;
            state.vx_m_s = 0;
            scheduler.UpdateState(state);
            CHECK(probe->WaitFinished(1));
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 1;
                                               }));
            }
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "自动模式已开启。");
            probe->Finish(2);
            CHECK(probe->WaitFinished(2));
            state.motion_valid = true;
            state.plc_received_at = Clock::now();
            state.driving = true;
            state.vx_m_s = 0.3;
            state.mode = OperatingMode::Manual;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "车辆正在运行，请注意安全。");
            state.driving = false;
            state.vx_m_s = 0;
            scheduler.UpdateState(state);
            CHECK(probe->WaitFinished(3));
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 3;
                                               }));
            }
            state.mode = OperatingMode::Automatic;
            scheduler.UpdateState(state);
            CHECK(probe->Wait(4));
            CHECK(probe->Last() == "自动模式已开启。");
            probe->Finish(4);
            CHECK(probe->WaitFinished(4));
            scheduler.Shutdown();
            CHECK(probe->peak == 1 && probe->cancelled == 2);
        }
    }
    void SchedulerTests(){
        RuntimeConfig c;
        c.mode_prompt_enabled = false;
        c.input_timeout = Milliseconds(10000);
        c.repeat_interval = Milliseconds(70);
        c.volume = 0.4;
        c.speed = 17;
        c.voice = "pinyin";
        c.voices["running"].file_path = "/recordings/running.wav";
        c.voices["running"].fallback_text = "test-running";
        c.voices["emergency_stop"].fallback_text = "test-emergency";
        c.voices["obstacle"].fallback_text = "test-obstacle";
        {
            auto probe = std::make_shared<Probe>();
            // 调度器持有自己的配置。调用方更改原配置不应影响策略或资源匹配。
            RuntimeConfig source = c;
            PlaybackScheduler scheduler(source, Backend(probe));
            source.voices.clear();
            source.linear_enter = 1.0;
            auto s = Running();
            s.mode = OperatingMode::Automatic;
            CHECK(scheduler.UpdateState(s) == SubmitResult::Accepted);
            CHECK(probe->Wait(1));
            CHECK(probe->options.volume == 0.4 && probe->options.speed == 17 &&
                  probe->options.voice == "pinyin");
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                CHECK(probe->starts.back().file_path == "/recordings/running.wav");
            }
            std::vector<std::thread> senders;
            for (int i = 0; i < 4; ++i){
                senders.emplace_back(
                    [&]{
                        for (int k = 0; k < 250; ++k){
                            CHECK(scheduler.UpdateState(s) == SubmitResult::Accepted);
                        }
                    });
            }
            for (auto& t : senders){
                t.join();
            }
            std::this_thread::sleep_for(Milliseconds(25));
            CHECK(probe->Count() == 1);
            s.emergency_stop = true;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "test-emergency");
            s.obstacle = true;
            scheduler.UpdateState(s);
            std::this_thread::sleep_for(Milliseconds(25));
            CHECK(probe->Count() == 2);
            s.emergency_stop = false;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "test-obstacle");
            s.obstacle = false;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(4));
            CHECK(probe->Last() == "test-running");
            scheduler.Shutdown();
            CHECK(probe->peak == 1);
            CHECK(probe->cancelled == 4);
            CHECK(scheduler.UpdateState(s) == SubmitResult::ShuttingDown);
        }
        {
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            auto s = Running();
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(1));
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                probe->hold_cancel = true;
            }
            s.emergency_stop = true;
            scheduler.UpdateState(s);
            std::this_thread::sleep_for(Milliseconds(20));
            s.emergency_stop = false;
            s.charging = true;
            scheduler.UpdateState(s);
            s.charging = false;
            s.obstacle = true;
            scheduler.UpdateState(s);
            std::this_thread::sleep_for(Milliseconds(20));
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                probe->hold_cancel = false;
                probe->changed.notify_all();
            }
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "test-obstacle");
            CHECK(probe->Count() == 2);
        }
        {
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(Running());
            CHECK(probe->Wait(1));
            {
                std::lock_guard<std::mutex> lock(probe->mutex);
                probe->finish_through = 1;
                probe->changed.notify_all();
            }
            std::this_thread::sleep_for(Milliseconds(25));
            CHECK(probe->Count() == 1);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "test-running");
        }
        {
            auto probe = std::make_shared<Probe>();
            probe->fail = true;
            c.retry_interval = Milliseconds(100);
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(Running());
            CHECK(probe->Wait(1));
            std::this_thread::sleep_for(Milliseconds(25));
            CHECK(probe->Count() == 1);
            CHECK(probe->Wait(2));
        }
        {
            auto probe = std::make_shared<Probe>();
            PlaybackScheduler scheduler(c, Backend(probe));
            auto s = Running();
            s.mode = OperatingMode::Automatic;
            s.driving = false;
            s.obstacle = true;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(1));
            CHECK(probe->Last() == "test-obstacle");
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->cancelled != 0;
                                               }));
            }
            probe->Finish(1);
            CHECK(probe->Wait(2));
            CHECK(probe->Last() == "test-obstacle");
            s.emergency_stop = true;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(3));
            CHECK(probe->Last() == "test-emergency");
            s.emergency_stop = false;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(4));
            CHECK(probe->Last() == "test-obstacle");
            s.mode = OperatingMode::Manual;
            scheduler.UpdateState(s);
            CHECK(probe->WaitFinished(4));
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->starts.size() > 4;
                                               }));
            }
            s.mode = OperatingMode::Automatic;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(5));
            CHECK(probe->Last() == "test-obstacle");
            s.driving = true;
            scheduler.UpdateState(s);
            {
                std::unique_lock<std::mutex> lock(probe->mutex);
                CHECK(!probe->changed.wait_for(lock, Milliseconds(100),
                                               [&]{
                                                   return probe->cancelled > 3;
                                               }));
            }
            s.obstacle = false;
            scheduler.UpdateState(s);
            CHECK(probe->Wait(6));
            CHECK(probe->Last() == "test-running");
            scheduler.Shutdown();
            CHECK(probe->peak == 1);
        }
        {
            auto probe = std::make_shared<Probe>();
            c.input_timeout = Milliseconds(100);
            PlaybackScheduler scheduler(c, Backend(probe));
            scheduler.UpdateState(Running());
            CHECK(probe->Wait(1));
            std::unique_lock<std::mutex> lock(probe->mutex);
            CHECK(probe->changed.wait_for(lock, Milliseconds(1000),
                                          [&]{
                                              return probe->cancelled == 1;
                                          }));
        }
        {
            auto probe = std::make_shared<Probe>();
            probe->init_ok = false;
            PlaybackScheduler scheduler(c, Backend(probe));
            CHECK(scheduler.UpdateState(Running()) == SubmitResult::NotReady);
        }
        {
            auto probe = std::make_shared<Probe>();
            c.enabled = false;
            PlaybackScheduler scheduler(c, Backend(probe));
            CHECK(scheduler.UpdateState(Running()) == SubmitResult::Disabled);
            CHECK(probe->Count() == 0);
        }
    }
} // namespace
int main(){
    try{
        ConfigTests();
        FaultTests();
        SourceTimeoutTests();
        std::cout << "JSON, PLC/IPC/EPC/RCS faults, filtering and independent timeout cases passed\n";
        RecordingMappingTests();
        std::cout << "Shipped MP3 bindings/device wildcard/exact override/unbound codes/sideways passed\n";
        PolicyTests();
        MotionHistoryTests();
        std::cout << "Priority/timing/hysteresis/staleness cases passed\n";
        ObstaclePolicyTests();
        std::cout << "Automatic-only obstacle/continuous repeat/manual-mode release cases passed\n";
        MaskPolicyTests();
        std::cout << "Mask defaults/propagation/priority/mode retention cases passed\n";
        MaskSchedulerTests();
        std::cout << "Obstacle mask/global mute/cancellation/latest mode recovery passed\n";
        ModePolicyTests();
        std::cout << "Mode events/completion/identity/disabled cases passed\n";
        ModeSchedulerTests();
        std::cout << "Mode once/whole sentence/preemption/latest event/retry cases passed\n";
        SchedulerTests();
        std::cout << "Preemption/dedup/repeat/concurrency/shutdown cases passed\n";
        return 0;
    }
    catch (const std::exception& e){
        std::cerr << e.what() << '\n';
        return 1;
    }
}
