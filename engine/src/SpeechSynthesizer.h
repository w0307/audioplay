#pragma once

#include "AudioOutput.h"

#include <audio_engine/PlaybackTypes.h>

/*
    Text-to-Speech，文本转语音模块的抽象接口文件
*/

namespace audio_engine {

    class SpeechSynthesizer {
    public:
        virtual ~SpeechSynthesizer() = default;

        virtual bool Initialize(const EngineOptions&, std::string& error) = 0;
        // 
        virtual PlaybackResult Speak(const std::string&, const CancelToken&) = 0;
    };

    // 工厂模式：创建具体 TTS 实现
    std::unique_ptr<SpeechSynthesizer> MakeSpeechSynthesizer(AudioOutput&);

} // audio_engine
