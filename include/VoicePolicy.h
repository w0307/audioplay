#pragma once

#include "AudioState.h"
#include "Config.h"

/*
    声明播报策略 VoicePolicy 和语音资源查询类 VoiceCatalog。
    前者维护模式事件、运动滞回和低电确认状态，后者按播报决策查找录音与备用文案。
*/

namespace audioplay_detail{

    // 负责分析车辆状态，判断当前应该播报什么场景
    class VoicePolicy final{
    public:
        explicit VoicePolicy(const RuntimeConfig& config) : config_(config){
        }
        // 不接受临时配置，避免构造后留下悬空引用。
        VoicePolicy(const RuntimeConfig&&) = delete;

        // 观察车辆模式变化(专门处理车辆自动模式和手动模式的变化)
        void ObserveMode(OperatingMode mode, bool driving);
        // 每帧更新运动滞回，避免短暂停车或反向被后续快照覆盖。
        void ObserveMotion(const AudioState& state, bool plc_gap = false);
        // 某次模式切换提示正常播放完成后，清除对应的待播标志
        void OnPlaybackCompleted(const SceneKey& scene);

        // 根据当前车辆的状态，决定应该播报的场景
        VoiceDecision Evaluate(const AudioState& state, TimePoint now);

        TimePoint NextDeadline() const{
            return deadline_;
        }

    private:
        void ResetMotion();

        const RuntimeConfig& config_;
        TimePoint deadline_ = TimePoint::max();       // 下一次策略时间截止点
        OperatingMode mode_ = OperatingMode::Unknown; // 保存上一次有效运行模式
        bool mode_pending_ = false;                   // 是否存在待播模式提示
        std::uint64_t mode_event_ = 0;                // 模式切换事件编号
        bool battery_low_ = false;                    // 是否已经确认低电
        bool battery_pending_ = false;
        TimePoint battery_since_{}; // 低电确认开始时间
        bool translating_ = false;  // 是否处于平移状态
        bool sideways_ = false;     // 是否处于横移状态
        int turn_ = 0;              // 1 左转，-1 右转，0 无转向
    };

    // 负责根据播报场景，查找对应的录音文件和备用文案
    class VoiceCatalog final{
    public:
        explicit VoiceCatalog(const RuntimeConfig& config) : resources_(config.voices){
        }
        VoiceCatalog(const RuntimeConfig&&) = delete;

        // 根据播报决策查找对应资源
        VoiceResource Resolve(const VoiceDecision& decision) const;

    private:
        const std::map<std::string, VoiceResource>& resources_;
    };

} // namespace audioplay_detail
