#pragma once

#include "VoiceTypes.h"

/*
    定义车辆状态快照 AudioState 和原始故障数据 RawFaultData。
    保留原始故障位和设备码，方便屏蔽条件变化时重新计算可播报的故障。
*/

namespace audioplay_detail{
    // ROS 主线程维护当前状态，控制线程只使用提交时的副本。
    struct AudioState{
        TimePoint plc_received_at{};                 // 仅由 PLC 回调更新，其他话题不能延长有效期
        bool emergency_stop = false;                 // 急停状态
        std::vector<Fault> faults;                   // 故障列表
        bool charging = false;                       // 充电状态
        bool obstacle = false;                       // 是否检测到障碍物
        bool obstacle_disabled = false;              // 是否屏蔽障碍播报
        bool touch_disabled = false;                 // 屏蔽触边
        bool cart_alarm_disabled = false;            // 屏蔽料车连接异常
        bool voice_disabled = false;                 // 屏蔽音频播报
        bool battery_valid = false;                  // 电量数值是否有效（决定是否播报低电量）
        double battery_percent = 0.0;                // 电量百分比，0..100
        OperatingMode mode = OperatingMode::Unknown; // 手自动模式
        bool driving = false;                        // 车辆行驶状态
        bool paused = false;                         // 车辆是否处于暂停状态
        bool motion_valid = false;                   // 运动状态是否有效（决定能否使用速度判断运动场景）
        double vx_m_s = 0.0;                         // 车辆前向速度，单位 m/s
        double vy_m_s = 0.0;                         // 车辆侧向速度，单位 m/s
        double omega_rad_s = 0.0;                    // 车辆角速度，单位 rad/s
    };

    // 保存未经屏蔽的故障原值，取消屏蔽时可以立即恢复仍然存在的故障
    struct RawFaultData{
        std::uint16_t common = 0;      // PLC 公共故障位图
        std::uint8_t device_id = 0;    // 0 表示没有故障设备
        std::uint16_t device_code = 0; // 原始设备码，不能按位拆分
        std::uint16_t ipc = 0;         // 上位机故障位图
        std::vector<std::string> epc;  // 系统诊断故障名称
        bool rosnode = false;          // 心跳异常可能仅通过 id_voice 上报
        bool rcs_task = false;         // /state 中的 ERROR_RCS_TASK
    };

} // namespace audioplay_detail
