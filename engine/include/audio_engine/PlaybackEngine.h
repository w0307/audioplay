#pragma once

#include "PlaybackTypes.h"

/*
    音频引擎的抽象接口
    规定底层音频播放引擎必须提供哪些功能，以及上层业务模块如何调用这些功能
*/

namespace audio_engine {

    class IPlaybackEngine {
    public:
        virtual ~IPlaybackEngine() = default;

        // 初始化引擎，设置音量、语速和语音类型。返回是否成功，失败时 error 描述原因
        virtual bool Initialize(const EngineOptions&, std::string& error) = 0;

        // 同步执行一次音频播放任务：可用文件优先，文件源失败时尝试一次 TTS
        virtual PlaybackResult Play( const PlaybackRequest&, const CancelToken& ) = 0;
    };

    // 返回 WAV/MP3 + Ekho 8.9 的默认的音频播放引擎
    std::unique_ptr<IPlaybackEngine> CreatePlaybackEngine();

} // namespace audio_engine
