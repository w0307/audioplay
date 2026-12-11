#pragma once

#include "AudioOutput.h"

#include <pulse/pulseaudio.h>

/*
    定义如何通过 PulseAudio 将 TTS 合成的 PCM 数据输出到扬声器

    使用到 PulseAudio（常简称 PA）是 Linux 及类 Unix 系统上的声音服务器
*/

namespace audio_engine {
    
    class PulseOutput final : public AudioOutput {
    public:
        ~PulseOutput() override;
      
        void SetVolume(double volume) override { volume_ = volume; }
        
        bool MatchesFormat(int rate, int channels) const override {  return stream_ && rate == rate_ && channels == channels_;  }

        bool Open(int sample_rate, int channels, const CancelToken&, std::string& error) override;

        void Close() override;

        SpeakResult Write(const short*, std::size_t samples, const CancelToken&, std::string& error) override;

        SpeakResult Drain(const CancelToken&, std::string& error) override;

        bool Flush(std::string& error) override;

    private:
        struct Completion { bool done = false; bool success = false; };

        static void Completed(pa_stream*, int success, void* data);

        bool Pump(std::string& error);
        bool Healthy(std::string& error) const;

        SpeakResult Wait(pa_operation*, Completion&, const CancelToken&, int timeout_ms, std::string& error);
        
        // PulseAudio 异步 API  
        pa_mainloop* loop_ = nullptr;      // 事件循环，负责处理异步连接和播放操作
        pa_context* context_ = nullptr;    // 客户端与 PulseAudio 服务之间的连接上下文
        pa_stream* stream_ = nullptr;      // 实际接收 PCM 数据的播放流

        int rate_ = 0;        // 采样频率
        int channels_ = 1;    // 通道数
        double volume_ = 0.8;
    };

} // namespace audio_engine
