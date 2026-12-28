#pragma once

#include "VoiceTypes.h"

#include <map>

/*
    定义运行配置 RuntimeConfig，集中保存音频参数、播报阈值、超时时间和语音资源表。
    声明 JSON 配置读取、场景名称查询和日志输出接口。
*/

namespace audioplay_detail{

    struct RuntimeConfig{               // 语音节点运行时配置，启动时从 JSON 文件读取
        bool enabled = true;            // 是否启用语音节点
        double volume = 0.8;            // 播放音量，0.0..1.0
        std::string voice = "Mandarin"; // 语音类型，Mandarin 或 pinyin
        int speed = 0;                  // 播报语速，-50..100，0 为默认语速

        Milliseconds repeat_interval{1000}; // 持续场景正常播完后，等待多久再播下一遍
        Milliseconds retry_interval{1000};  // 播放失败后，等待多久再尝试
        bool mode_prompt_enabled = true;
        Milliseconds low_battery_confirm{3000}; // 低电状态的持续确认时间
        Milliseconds input_timeout{3000};       // 各来源独立使用的接收超时时间

        double low_battery_trigger = 20.0; // 低电量播报触发阈值
        double low_battery_recover = 25.0; // 低电量播报解除阈值

        double linear_enter = 0.02; // 车辆前向速度阈值
        double linear_exit = 0.01;
        double angular_enter = 0.10; // 车辆角速度阈值
        double angular_exit = 0.07;

        // voices 以场景名或故障键查找录音路径和备用文案。
        std::map<std::string, VoiceResource> voices;
    };

    // 读取节点指定的 JSON 文件，配置校验通过后才更新运行参数。
    bool LoadJsonConfig(const std::string& path, RuntimeConfig& out, std::string& error);

    // 获取场景名称，方便查询对应的录音和文案
    std::string SceneName(Scene scene);
    // 去除字符串首尾空白字符
    std::string Trim(const std::string& value);

    void Log(const std::string& message);

    void InitializeLogging();

    // 防止同一类日志反复，每 5 秒只输出一次
    void LogThrottled(const std::string& category, const std::string& message);

} // namespace audioplay_detail
