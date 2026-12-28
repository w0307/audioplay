#pragma once

#include "AudioState.h"
#include "PlaybackScheduler.h"

#include <common_msgs/nav_data.h>
#include <common_msgs/plc_res_nav_data.h>
#include <ros/ros.h>
#include <vda5050_msgs/State.h>

/*
    声明 ROS 节点类 AudioPlay，集中管理三路订阅、超时定时器和播放调度器。
    每个话题独立记录接收时间，回调共同维护车辆状态和未经屏蔽的原始故障。
*/

namespace audioplay_detail{
    // 所有回调由 ros::spin 串行执行。控制线程只接触调度器自己的快照。
    class AudioPlay final{
    public:
        // 加载配置，确认播放引擎可用后开始订阅。
        bool Init();

    private:
        // 每个来源独立计时，时钟不受 ROS 仿真时间或系统校时影响。
        struct TopicStatus{
            const char* name;
            TimePoint last_received = Clock::now();
            bool received = false;
            bool timed_out = false;
        };
        // 接收 PLC 实时车辆状态
        void PlcDataCallback(const common_msgs::plc_res_nav_data::ConstPtr& msg);
        // 接收功能屏蔽状态和上位机故障
        void NavDataCallback(const common_msgs::nav_data::ConstPtr& msg);
        // 接收任务暂停状态和 RCS 故障
        void StateCallback(const vda5050_msgs::State::ConstPtr& msg);

        // 首帧和超时恢复时，即便字段未变也要提交状态。
        bool MarkReceived(TopicStatus& topic);
        // 检查各个话题的数据是否超时
        void CheckTopicTimeout(const ros::SteadyTimerEvent& event);
        // 更新故障信息并提交最新车辆状态
        void UpdateAudioState(bool faults_changed);

        ros::NodeHandle nh_;
        // 节点私有参数，避免不同节点的配置路径互相覆盖。
        ros::NodeHandle private_nh_{"~"};

        // ROS 回调只需要话题超时时间，完整配置由调度器持有。
        Milliseconds input_timeout_{0};
        // 当前车辆状态
        AudioState audio_state_;
        // 原始故障数据
        RawFaultData raw_faults_;
        // 各话题接收状态
        TopicStatus plc_status_{"/plc_res_nav_data"};
        TopicStatus nav_status_{"/nav_data"};
        TopicStatus state_status_{"/state"};

        // 析构顺序保证先停止定时器和订阅，最后让调度器取消任务、回收线程。
        std::unique_ptr<PlaybackScheduler> scheduler_;
        // ROS 话题订阅
        ros::Subscriber plc_data_sub_;
        ros::Subscriber nav_data_sub_;
        ros::Subscriber state_sub_;
        // 数据超时检测定时器
        ros::SteadyTimer timeout_timer_;
    };
} // namespace audioplay_detail
