#include "AudioPlay.h"

/*
    语音播报节点的程序入口。初始化 ROS 和 AudioPlay，启动失败时返回错误码。
    通过 ros::spin() 串行处理话题和定时器回调，播放工作由调度器的线程执行。
*/

int main(int argc, char** argv){
    
    ros::init(argc, argv, "audioplay_node");
    

    try{
        audioplay_detail::AudioPlay node;
        if (!node.Init()){
            return 1;
        }

        // 进入 ROS 消息循环，持续处理以下回调：
        // 1. PLC 车辆状态回调
        // 2. NAV 功能屏蔽及故障回调
        // 3. State 任务状态回调
        // 4. 话题超时检测定时器回调
        // 播报决策和音频播放由独立工作线程负责。
        ros::spin();
    }
    catch (const std::exception& error){
        ROS_FATAL_STREAM("AudioPlay node failed: " << error.what());
        return 1;
    }

    return 0;
}
