#pragma once
#include "VoiceTypes.h"

#include <map>

/*
    AudioPlay 业务模块使用的运行配置和公共工具接口
*/

namespace audioplay_detail {

    struct RuntimeConfig {                      // 语音播报库运行时配置，启动时从 JSON 文件读取
        bool enabled = true;                    // 是否启用语音播报库
        double volume = 0.8;                    // 播放音量，0.0..1.0
        std::string voice = "Mandarin";         // 语音类型，Mandarin 或 pinyin
        int speed = 0;                          // 播报语速，-50..100，0 为默认语速

        Milliseconds repeat_interval{1000};     // 持续场景正常播完后，等待多久再播下一遍
        Milliseconds retry_interval{1000};      // 播放失败后，等待多久再尝试
        bool mode_prompt_enabled = true;         
        Milliseconds obstacle_limit{30000};     
        Milliseconds low_battery_confirm{3000}; // 低电状态的持续确认时间
        Milliseconds input_timeout{3000};       // 车辆状态输入的接收超时时间

        double low_battery_trigger = 20.0;      // 低电量播报触发阈值
        double low_battery_recover = 25.0;      // 低电量播报解除阈值

        double linear_enter = 0.02;             // 车辆前向速度阈值
        double linear_exit = 0.01;              
        double angular_enter = 0.10;            // 车辆角速度阈值
        double angular_exit = 0.07;

        std::map<std::string, VoiceResource> voices;   // 语音资源表，key 为 JSON 配置的 voice 字段，value 为对应的录音路径和文案
    };

    bool LoadJsonConfig(const std::string& path, RuntimeConfig& out, std::string& error);

    // 获取配置文件完整路径
    std::string ResolveConfigPath();
    // 获取场景名称，方便查询对应的录音和文案
    std::string SceneName( Scene scene );
    // 去除字符串首尾空白字符
    std::string Trim(const std::string& value);
    
    void Log(const std::string& message);
    
    void InitializeLogging();
    
    // 防止同一类日志反复，每 5 秒只输出一次 
    void LogThrottled(const std::string& category, const std::string& message);

}
