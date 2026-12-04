#pragma once

#include <audio_engine/PlaybackTypes.h>

/*
    定义音频数据应该如何打开输出通道、写入TTS 合成的 PCM 数据、等待播放完成、取消输出以及释放资源的抽象接口
*/

namespace audio_engine {

    using SpeakResult = PlaybackOutcome; 

    class AudioOutput {
    public:
        virtual ~AudioOutput() = default;

        // 设置音频输出的音量
        virtual void SetVolume(double volume) = 0;
        // 检查当前输出流是否存在，以及采样率和声道数是否一致
        virtual bool MatchesFormat(int rate, int channels) const = 0;
        // 建立符合采样率、声道数要求的音频播放通道
        virtual bool Open(int rate, int channels, const CancelToken&, std::string& error) = 0;
        // 写入 PCM 音频数据
        virtual SpeakResult Write(const short* samples, std::size_t count, const CancelToken&, std::string& error) = 0;
        // 等待音频播放完成
        virtual SpeakResult Drain(const CancelToken&, std::string& error) = 0;
        // 清空待播放数据
        virtual bool Flush(std::string& error) = 0;
        // 释放音频输出相关资源
        virtual void Close() = 0;
    };

    // 工厂函数声明：创建音频输出对象
    std::unique_ptr<AudioOutput> MakeAudioOutput();

} // namespace audio_engine
