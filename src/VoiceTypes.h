#pragma once

#include <audio_engine/PlaybackTypes.h>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace audioplay_detail {

    using Clock = std::chrono::steady_clock;                 // 定时器
    using TimePoint = Clock::time_point;      
    using Milliseconds = std::chrono::milliseconds;          // 以毫秒为单位的时间间隔

    enum class OperatingMode { Unknown, Automatic, Manual }; // 手自动模式，空值不触发模式提示

    enum class FaultKind{        // 故障类型
        Touch,                   // 触碰
        LimitOrCoupling,         // 限位
        Device,                  // 设备故障
        Parameter,               // 参数故障（工控机参数匹配异常）
        Navigation,              // 导航故障(偏离路径、超过目标点)
        Communication,           // 通信故障
        NavigationCommunication, // 导航通信端口掉线
        UpperCommunication,      // 上装通信端口掉线    
        Ipc,                     // IPC故障
        Other                    // 其他故障
    };

    struct Fault{                           // 车辆故障信息
        FaultKind kind = FaultKind::Other;  // 故障类型
        std::uint32_t device_id = 0;        // 故障设备编号，0 表示未知   
        std::uint32_t code = 0;             // 故障码，0 表示未知
        std::uint32_t order = 0;            // 故障优先级，数值越小优先级越高
        std::string stable_key;             // 同类故障的设备
        std::string fallback_text;          // 语音对应的中文
    };

    struct VoiceSnapshot{                   // 一次解析state之后车辆状态表
        std::uint64_t sequence = 0;         // 标记这次接收的顺序
        TimePoint received_at{};            // 接受的时间辍
        bool emergency_stop = false;        // 急停状态
        std::vector<Fault> faults;          // 故障列表
        bool charging = false;              // 充电状态
        bool obstacle = false;              // 是否检测到障碍物
        bool obstacle_disabled = false;     // 是否屏蔽障碍播报
        bool voice_disabled = false;        // 屏蔽音频播报
        bool battery_valid = false;         // 电量数值是否有效（决定是否播报低电量）
        double battery_percent = 0.0;       // 电量百分比，0..100
        OperatingMode mode = OperatingMode::Unknown;   // 手自动模式
        bool driving = false;               // 车辆行驶状态
        bool paused = false;                // 车辆是否处于暂停状态
        bool motion_valid = false;          // 运动状态是否有效（决定能否使用速度判断运动场景）
        double vx_m_s = 0.0;                // 车辆前向速度，单位 m/s 
        double vy_m_s = 0.0;                // 车辆侧向速度，单位 m/s
        double omega_rad_s = 0.0;           // 车辆角速度，单位 rad/s  
    };

    enum class Scene{        // 语音播报场景                           
        None,                // 当前没有选中的有效播报场景
        EmergencyStop,       // 急停提示
        Fault,               // 故障提示，具体内容由选中的故障决定
        Charging,            // 充电提示                 
        Obstacle,            // 障碍物提示    
        LowBattery,          // 低电量提示
        ManualMode,          // 切换到手动模式的提示
        AutomaticMode,       // 切换到自动模式的提示
        Running,             // 车辆行驶中提示 
        LeftTurn,            // 左转提示
        RightTurn,           // 右转提示
        Rotating,            // 车辆旋转提示
        Sideways,            // 车辆横向移动提示
        ObstacleDisabled     // 障碍物屏蔽提示
    };

    struct SceneKey{                 // 具体播报场景的标识
        Scene scene = Scene::None;
        std::string detail;          // 具体故障，用于区分不同的故障播报场景
        std::uint64_t event_id = 0;  // 模式切换事件
    };

    struct VoiceDecision{             // 播报决策结果
        SceneKey key;
        std::uint32_t rank = 0;       // 优先级
        bool active = false;          // 当前是否有有效场景
        bool audible = false;         // 此刻是否允许该场景出声(全局语音屏蔽时为 false)
        bool repeat = false;          // 正常播完后是否需要重复   
        Milliseconds repeat_gap{1000};// 本句正常播完后的间隔，可配置
        std::string default_text;     // 内置默认文案
    };

    struct VoiceResource{        // 播放所需的资源：录音文件路径，以及用于文本合成的文案
        std::string file_path;      
        std::string fallback_text;   
    };

    using audio_engine::CancelToken;      
    using audio_engine::PlaybackOutcome;
    using audio_engine::ErrorStage;

    struct PlaybackJob{                   // 一次具体的播放任务,
        std::uint64_t task_id = 0;        // 任务唯一标识，调用方可在另一线程使用 CancelToken 取消
        std::uint64_t scene_revision = 0; // 记录创建任务时的播报决策版本
        SceneKey scene;
        VoiceResource resource;
    };

    struct PlaybackCompletion{               // 语音播放完成的结果
        std::uint64_t task_id = 0;
        std::uint64_t scene_revision = 0;
        audio_engine::PlaybackResult result; // 播放引擎返回的播放结果
    };

} // namespace audioplay_detail

