#pragma once

#include <atomic>
#include <memory>
#include <string>

/*
    业务调度层与音频播放引擎之间的公共数据类型定义
*/

namespace audio_engine {

    struct EngineOptions {              // 通用引擎参数
        double volume = 0.8;            // 声音大小
        int speed = 0;                  // 语速
        std::string voice = "Mandarin"; // 语音合成使用的语音类型 Mandarin / pinyin
    };

    struct PlaybackRequest {            // 播放请求，包含音源和文案   
        std::string file_path;          // 录音文件路径，空值表示使用 TTS
        std::string text;               // 文件不可用时，用于 TTS 合成的文字
    };

    enum class PlaybackOutcome {        // 一次音频播放任务结果
        Completed,                      // 播放完成                    
        Cancelled,                      // 播放被取消
        Failed                          // 播放失败
    };

    enum class ErrorStage {             // 音频播放过程中错误            
        None,                           
        FileSource,                     // 录音文件源错误
        TtsSource,                      // TTS 合成源错误
        Output,                         // 音频输出错误
        Request                         // 播放请求错误
    };

    struct PlaybackResult {                                 // 记录最终播放结果
        PlaybackOutcome outcome = PlaybackOutcome::Failed;  // 播放结果
        ErrorStage error_stage = ErrorStage::None;          // 播放失败阶段 
        bool used_tts_fallback = false;                     // 播放失败时是否使用了 TTS 作为后备方案
        std::string message;                                // 播放失败时的错误信息
    };

    // 取消后不复位或复用，Play 返回代表该任务的引擎清理已完成
    using CancelToken = std::shared_ptr<std::atomic<bool>>;  // 用来实现音频播放任务的跨线程取消控制

} // namespace audio_engine
