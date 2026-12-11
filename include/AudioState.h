#pragma once

#include <limits>
#include <string>
#include <vector>

/*
    描述当前车辆状态及相关信息，在调用方在主线程中构造并传入 AudioPlay::Play()
*/ 

struct AudioError{
    std::string type;         // COMMON_ERROR、DEVICE_ERROR、IPC 错误类型
    std::string description;  // 原始位图/设备码/描述；DEVICE_ERROR 为 ID -> code，保留有符号原值
    std::string level;        // FATAL、WARNING 
};

struct AudioState{
    std::string e_stop;             // 急停状态
    bool field_violation = false;   // 已上报的障碍物触发
    bool charging = false;          // 充电状态
    bool driving = false;           // 车辆行驶状态
    bool paused = false;            // 车辆是否处于暂停状态

    // 单位 %，合法范围 0..100。NaN 默认值表示调用方没有提供。
    // 电池电量低于 low_battery_trigger 时触发低电量播报，恢复到 low_battery_recover 以上时解除。
    double battery_percent = std::numeric_limits<double>::quiet_NaN();

    std::string operating_mode;     // 手自动模式，主要使用 AUTOMATIC、MANUAL

    double vx_m_s = 0.0;            // 车辆前向速度，单位 m/s
    double vy_m_s = 0.0;            // 车辆侧向速度，单位 m/s 
    double omega_rad_s = 0.0;       // 车辆角速度，单位 rad/s   

    std::vector<AudioError> errors; // 车辆当前错误列表，按优先级排序；每个错误包含 type、description、level 字段

    // 屏蔽状态
    bool obstacle_disabled = false; // 屏蔽障碍物
    bool voice_disabled = false;    // 音频屏蔽
    bool touch_disabled = false;    // 屏蔽触边故障播报
    bool cart_alarm_disabled = false; // 屏蔽料车连接异常播报
};

