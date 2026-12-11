#pragma once

#include <memory>

#include "AudioState.h"

/*
    AGV语音播报库。后台选择场景并播放录音或 Ekho 合成语音。
    对外只提供实例获取与状态提交，音源选择是库内部行为。
*/

class AudioPlay final{
public:
    // 播报结果
    enum class Result{
        Accepted,       // 输入已接收，不代表已出声或播放成功
        Disabled,       // 配置关闭
        NotReady,       // 初始化失败或播放服务不可用
        Invalid,        // 无效state
        ShuttingDown    // 对象正在退出
    };

    // 进程内唯一实例，首次调用自动读取 config/audioplay.json 并初始化。
    static AudioPlay& GetInstance();

    Result Play(const AudioState& state);

    AudioPlay(const AudioPlay&) = delete;
    AudioPlay& operator=(const AudioPlay&) = delete;
    AudioPlay(AudioPlay&&) = delete;
    AudioPlay& operator=(AudioPlay&&) = delete;

private:
    AudioPlay();
    ~AudioPlay(); 

    class Impl;        
    std::unique_ptr<Impl> impl_;  // 语音播报实现，隐藏内部依赖和线程管理
};

