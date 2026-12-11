#include "AudioPlay.h"
#include "PlaybackScheduler.h"
#include "StateParser.h"

#include <exception>

class AudioPlay::Impl {
public:
    // 读取配置文件并初始化播放调度器
    Impl() {
        audioplay_detail::RuntimeConfig config;
        std::string error;
        // 获取配置文件路径
        const auto path = audioplay_detail::ResolveConfigPath();
        // 读取配置文件
        if ( path.empty() || !audioplay_detail::LoadJsonConfig( path, config, error )) {
            audioplay_detail::Log("Read configfile  failed: " + error + " [" + path + "]"); return;
        }
        disabled = !config.enabled;
        if (!disabled) {
            scheduler = std::make_unique<audioplay_detail::PlaybackScheduler>(config, audio_engine::CreatePlaybackEngine());
        }
    }

    bool disabled = false;                // 是否打开播报
    audioplay_detail::StateParser parser; // 车辆状态解析器
    std::unique_ptr<audioplay_detail::PlaybackScheduler> scheduler;   // 播放调度器
};

AudioPlay& AudioPlay::GetInstance() {
    // 初始化日志系统
    audioplay_detail::InitializeLogging();
    static AudioPlay instance;
    return instance;
}

AudioPlay::AudioPlay() {
    try {
        impl_ = std::make_unique<Impl>();
    } catch (const std::exception& e) {
        audioplay_detail::Log(std::string("Initialization failed: ") + e.what());
    }
}

AudioPlay::~AudioPlay() = default;

AudioPlay::Result AudioPlay::Play(const AudioState& state) {
    if (!impl_) return Result::NotReady;
    if (impl_->disabled) return Result::Disabled;
    if (!impl_->scheduler) return Result::NotReady;
    return impl_->scheduler->UpdateState(impl_->parser.Parse(state));
}
