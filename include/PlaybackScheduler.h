#pragma once
#include "VoicePolicy.h"

#include <audio_engine/PlaybackEngine.h>
#include <condition_variable>
#include <mutex>
#include <thread>

/*
    声明播放调度器 PlaybackScheduler，提供状态提交、PLC 时间刷新和停止接口。
    调度器持有运行配置，通过互斥锁和条件变量在控制线程与播放线程之间传递任务和结果。
*/

namespace audioplay_detail{

    class PlaybackScheduler final{
    public:
        PlaybackScheduler(RuntimeConfig config, std::unique_ptr<audio_engine::IPlaybackEngine> backend);
        ~PlaybackScheduler();

        // 提交状态副本，在接收锁内记录模式切换，防止新帧覆盖切换事件。
        SubmitResult UpdateState(AudioState snapshot);
        // 内容未变的 PLC 数据只延长有效期，不触发故障解析或重新调度。
        void RefreshPlc(TimePoint received_at);
        // 引擎和两条工作线程均启动后才能接收状态。
        bool IsReady();
        void Shutdown();

    private:
        void ControlLoop();
        void PlaybackLoop();

        // 策略和资源表只读引用此配置，必须在它们之前构造、之后析构。
        const RuntimeConfig config_;
        VoicePolicy policy_;                                     // 播报策略，决定何时播报、播报什么
        VoiceCatalog catalog_;                                   // 播报资源表，决定播报文案和录音文件
        std::unique_ptr<audio_engine::IPlaybackEngine> backend_; // 播放引擎，负责实际播放录音或 TTS

        std::mutex mutex_, shutdown_mutex_;
        std::condition_variable changed_;
        std::thread control_, playback_;

        bool ready_ = false;     // 调度器初始化是否完成
        bool stopping_ = false;  // 调度器正在关闭
        bool has_state_ = false; // 是否收到车辆状态

        bool busy_ = false;           // 当前是否有未完成的播放任务
        bool pending_ = false;        // 是否有任务等待播放线程消费
        bool has_completion_ = false; // 是否有播放结果等待控制线程处理

        std::uint64_t sequence_ = 0;
        std::uint64_t revision_ = 0;
        std::uint64_t next_task_ = 0;

        AudioState latest_;      // 最新车辆状态
        VoiceDecision decision_; // 当前播报决策
        VoiceResource resource_; // 当前录音路径和备用文案
        PlaybackJob job_;        // 当前播放任务
        CancelToken cancel_;     // 当前任务取消令牌

        PlaybackCompletion completion_;

        TimePoint due_ = TimePoint::max();
    };
} // namespace audioplay_detail
