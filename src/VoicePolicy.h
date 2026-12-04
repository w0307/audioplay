#pragma once

#include "Config.h"

/*
    语音播报决策模块
*/

namespace audioplay_detail {
    
    // 负责分析车辆状态，判断当前应该播报什么场景
    class VoicePolicy final {
    public:
        explicit VoicePolicy(const RuntimeConfig& config) : config_(config) {}

        // 观察车辆模式变化(专门处理车辆自动模式和手动模式的变化)
        void ObserveMode(OperatingMode mode, bool driving);
        // 某次模式切换提示正常播放完成后，清除对应的待播标志
        void OnPlaybackCompleted(const SceneKey& scene);

        // 根据当前车辆的状态，决定应该播报的场景
        VoiceDecision Evaluate(const VoiceSnapshot& state, TimePoint now);
        
        TimePoint NextDeadline() const { return deadline_; }

    private:
        // 生成一个播报决策
        VoiceDecision Make(Scene scene) const;

        RuntimeConfig config_;
        bool started_ = false;                              // 标记策略时间是否初始化
        TimePoint last_{};                                  // 保存上一次策略评估时间
        TimePoint deadline_ = TimePoint::max();             // 下一次策略时间截止点
        OperatingMode mode_ = OperatingMode::Unknown;       // 保存上一次有效运行模式
        bool mode_pending_ = false;                         // 是否存在待播模式提示                    
        std::uint64_t mode_event_ = 0;                      // 模式切换事件编号
        bool battery_low_ = false;                          // 是否已经确认低电
        bool battery_pending_ = false;                      
        TimePoint battery_since_{};                         // 低电确认开始时间
        bool translating_ = false;                          // 是否处于平移状态
        bool sideways_ = false;                             // 是否处于横移状态
        int turn_ = 0;                                      // 转向状态
    };

    // 负责根据播报场景，查找对应的录音文件和备用文案
    class VoiceCatalog final {
    public:
        explicit VoiceCatalog(const RuntimeConfig& config) : resources_(config.voices) { }

        // 根据播报决策查找对应资源
        VoiceResource Resolve(const VoiceDecision& decision) const;

    private:
        std::map<std::string, VoiceResource> resources_;
    };

}  // audioplay_detail
