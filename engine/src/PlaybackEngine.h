#pragma once

#include <audio_engine/PlaybackEngine.h>

#include "SpeechSynthesizer.h"

/*
    实现 IPlaybackEngine 接口，负责把一次播放请求完整执行：
    读取并解码录音、必要时使用 TTS、调用音频输出模块，并返回播放结果
*/

namespace audio_engine {

    class PlaybackEngine final : public IPlaybackEngine {
    public:
        PlaybackEngine( std::unique_ptr<AudioOutput>, std::unique_ptr<SpeechSynthesizer>);

        bool Initialize(const EngineOptions&, std::string& error) override;
        // 对外执行一次播放
        PlaybackResult Play(const PlaybackRequest&, const CancelToken&) override;

    private:

        PlaybackResult RunOnce(const PlaybackRequest&, const CancelToken&);

        // 打开文件、检查是否为普通文件、读取文件头并选择解码方式(WAV/MP3)
        PlaybackResult DecodeAndPlayFile(const std::string&, const CancelToken&);
        // 负责 WAV 音频文件解码和播放的
        PlaybackResult DecodeAndPlayWav(int fd, const std::string&, const CancelToken&);
        // 负责 MP3 音频文件解码和播放的
        PlaybackResult DecodeAndPlayMp3(int fd, const std::string&, const CancelToken&);

        std::unique_ptr<AudioOutput> output_;          // 比 speech_ 后析构
        std::unique_ptr<SpeechSynthesizer> speech_;    // 语音合成器

        bool initialized_ = false;   
    };

} // namespace audio_engine
