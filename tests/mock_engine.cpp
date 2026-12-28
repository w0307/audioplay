#include <audio_engine/PlaybackEngine.h>

#include <chrono>
#include <iostream>
#include <thread>

/*
    为 ROS 话题测试提供模拟播放引擎，用标准输出报告 PLAY 和 CANCEL 事件。
    每次模拟播放持续到调度器请求取消，便于检查场景切换和静音是否生效。
*/

namespace audio_engine{
    // 用测试进程的标准输出观察播报请求，不打开扬声器或访问实际音频设备。
    class MockEngine final : public IPlaybackEngine{
    public:
        bool Initialize(const EngineOptions&, std::string&) override{
            return true;
        }

        PlaybackResult Play(const PlaybackRequest& request, const CancelToken& cancel) override{
            std::cout << "PLAY " << request.text << std::endl;
            while (!cancel->load()){
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            std::cout << "CANCEL" << std::endl;
            PlaybackResult result;
            result.outcome = PlaybackOutcome::Cancelled;
            return result;
        }
    };

    std::unique_ptr<IPlaybackEngine> CreatePlaybackEngine(){
        return std::make_unique<MockEngine>();
    }
} // namespace audio_engine
