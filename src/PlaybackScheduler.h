#pragma once
#include "AudioPlay.h"
#include "VoicePolicy.h"

#include <audio_engine/PlaybackEngine.h>
#include <condition_variable>
#include <mutex>
#include <thread>

/*
    播放调度器，负责：
    1. 维护解析后的车辆状态快照，按策略选择播报文案和录音文件
    2. 调用音频引擎播放录音或 TTS
    3. 处理播放失败时的重试、轮询和后备方案
*/

namespace audioplay_detail {

    class PlaybackScheduler final { 
    public:
        PlaybackScheduler( const RuntimeConfig& c, std::unique_ptr<audio_engine::IPlaybackEngine> backend );
        ~PlaybackScheduler();

        AudioPlay::Result UpdateState(VoiceSnapshot snapshot);
        void Shutdown();
        
    private:
        void ControlLoop();
        void PlaybackLoop();
        
        RuntimeConfig config_;
        VoicePolicy policy_;                                       // 播报策略，决定何时播报、播报什么
        VoiceCatalog catalog_;                                     // 播报资源表，决定播报文案和录音文件
        std::unique_ptr<audio_engine::IPlaybackEngine> backend_;   // 播放引擎，负责实际播放录音或 TTS
        
        std::mutex mutex_, shutdown_mutex_;                        
        std::condition_variable changed_;
        std::thread control_, playback_;
       
        bool ready_ = false;     // 调度器初始化是否完成
        bool stopping_ = false;  // 调度器正在关闭
        bool has_state_ = false; // 是否搜到车辆状态

        bool busy_ = false;            // 当前是否有未完成的播放任务
        bool pending_ = false;         // 是否有任务等待播放线程消费
        bool has_completion_ = false;  // 是否有播放结果等待控制线程处理

        std::uint64_t sequence_ = 0;
        std::uint64_t revision_ = 0;
        std::uint64_t next_task_ = 0;
        
        VoiceSnapshot latest_;        // 最新车辆状态
        VoiceDecision decision_;      // 当前播报决策
        VoiceResource resource_;      // 当前录音路径和备用文案
        PlaybackJob job_;             // 当前播放任务
        CancelToken cancel_;          // 当前任务取消令牌
        
        PlaybackCompletion completion_;

        TimePoint due_ = TimePoint::max();
    };
}
