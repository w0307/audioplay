# AudioPlay 部署

AudioPlay 是集成在 ROS 车控 `task_manager` 中的语音播报库。它接收车辆状态，在后台根据行驶、模式切换、障碍物、急停和故障等场景播放提示。播报按优先级调度，支持打断和按场景重复。

播报资源在 [`config/audioplay.json`](config/audioplay.json) 中配置。模块优先播放 MP3 或 WAV 录音，录音不可用时可用 Ekho 合成提示语，音频通过 PulseAudio 输出。

以下命令以 Ubuntu 20.04、ROS Noetic 为例，在构建机上执行。部署时传入执行 `catkin_make_isolated` 的工作区目录。脚本会在工作区的 `src/` 及其直接子目录中查找 `task_manager`。

### 0. 安装构建依赖

首次部署时，在编译 Ekho 前安装构建工具和音频开发库。

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build git python3 autoconf automake libtool pkg-config \
  libpulse-dev libsndfile1-dev libmpg123-dev libespeak-ng-dev espeak-ng-data
```

车控和 ROS Noetic 的构建依赖可在第 2 步用 `INSTALL_DEPS=1` 安装。只运行已编译产物的目标机，按第 4 步安装音频运行包。

### 1. 准备 Ekho 8.9

Ekho 的版本是 8.9，源码目录是 `third_party/ekho-8.9/`。这份源码已包含 AudioPlay 的 v2 补丁。首次部署时，将编译得到的 `libekho.a`、开发文件和语音数据安装到默认路径 `/opt/ekho-8.9/`。

<details>
<summary>首次编译与安装命令</summary>

命令直接使用项目中已有的 Ekho 8.9 源码，在临时副本中清理旧的编译产物后重新构建。若项目在其他位置，把下面的 `ekho_src` 改成实际路径。复制时只复制代码框内从 `(` 到 `)` 的内容。

```bash
(
  set -e -o pipefail
  ekho_src="$HOME/audioplay/third_party/ekho-8.9"
  prefix=${EKHO_PREFIX:-/opt/ekho-8.9}
  if [[ ! -f "$ekho_src/configure.ac" ]]; then
    printf '请检查 Ekho 源码目录，本次使用的是 %s\n' "$ekho_src" >&2
    exit 1
  fi
  work=$(mktemp -d)
  trap 'rm -rf -- "$work"' EXIT
  cp -a "$ekho_src/." "$work/"
  cd "$work"
  autoreconf -fi
  ./configure CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC"
  make clean
  make -j2 libekho.a

  sudo install -d "$prefix"/{source/src,source/sonic,source/utfcpp,lib,share}
  sudo install -m 0644 src/*.h src/libekho_impl.cpp "$prefix/source/src/"
  sudo install -m 0644 sonic/sonic.h "$prefix/source/sonic/"
  sudo cp -a utfcpp/source "$prefix/source/utfcpp/"
  sudo install -m 0644 config.h libekho.a "$prefix/lib/"
  sudo cp -a ekho-data "$prefix/share/"
  sudo install -m 0644 COPYING "$prefix/share/COPYING"
)
```

</details>

### 2. 部署 AudioPlay

从完整的 AudioPlay 项目目录运行脚本。下面以 `~/audioplay` 为 AudioPlay 项目目录，`~/ws_2d_amr` 为车控工作区。

```bash
bash "$HOME/audioplay/scripts/deploy.sh" "$HOME/ws_2d_amr"
```

脚本将 AudioPlay 源码同步到 `task_manager/third_party/audioplay/`，并准备录音和配置。同步后，确认车控项目的 `task_manager/third_party/audioplay/CMakeLists.txt` 存在，再按下文手动接入。部署所需的 AudioPlay 源码可以省略 `tests/`。

新机器配置 ROS Noetic 软件源后，可以让脚本同时安装车控构建依赖（含 Ninja）。车端和构建机分离时，使用与车端系统和架构一致的构建环境。

```bash
INSTALL_DEPS=1 bash scripts/deploy.sh /home/hx/ws_2d_amr
```

脚本默认把仓库的 `audio/` 复制到当前机器的 `/home/hx/audio/`，保留目标目录已有的同名录音。录音另行准备时，可以直接放到 `/home/hx/audio/`，或指定来源。

```bash
RECORDINGS_SRC=/path/to/recordings bash scripts/deploy.sh /home/hx/ws_2d_amr
```

可用 `AUDIO_DIR` 指定车端录音目录。若脚本找到多个车控源码目录，用 `CAR_SRC` 指定包含 `task_manager/` 的目录。部署以仓库的 `config/audioplay.json` 为模板，并写入实际录音目录。需要保留的配置修改应同步到这份模板。[默认配置](config/audioplay.json)

#### 手动接入车控

1. 在 `task_manager/CMakeLists.txt` 中，创建 `task_manager_node` 目标之后加入 CMake 片段。它会引入 AudioPlay、链接 `task_manager`，并把 `config/audioplay.json` 安装到节点可执行文件旁。[CMake 接入片段](integration/ros/CMakeLists.snippet.cmake)
2. 在 `task_manager/src/task_manager.cpp` 中包含 `AudioPlay.h` 和 `ToAudioState.h`。如果这两行已经有了，直接在构造函数的 `LoadConfigParam();` 后加入 `(void)AudioPlay::GetInstance();`。
3. 在 `PublishState()` 中，填完 `state` 后提交语音状态。对于在节流块内构造 `state` 的车控版本，将下面这段加在 `state_pub_.publish(state);` 前，语音状态会随现有发布周期更新。完整补丁可供对照各处改动。[接入补丁参考](integration/ros/task_manager_audio.patch)

```cpp
const auto audio_result = AudioPlay::GetInstance().Play(
    agv_audio_integration::ToAudioState(
        state,
        static_cast<std::uint8_t>(enable_mcu_sensor_),
        static_cast<std::int8_t>(g_status_auto_manual_)));
if (audio_result != AudioPlay::Result::Accepted &&
    audio_result != AudioPlay::Result::Disabled) {
    ROS_WARN_THROTTLE(5.0, "AudioPlay rejected state: %d", static_cast<int>(audio_result));
}
```

`ToAudioState()` 把车控状态转换为 `AudioState`。其中 `enable_mcu_sensor_` 的 `0x01` 位对应障碍物屏蔽提示，`0x04` 位对应全局语音屏蔽。`g_status_auto_manual_` 提供 PLC 原始模式值，`1` 为自动，`2` 为手动。语音由 AudioPlay 的后台调度线程播放。[状态转换代码](integration/ros/ToAudioState.h)

### 3. 编译车控

Ekho 安装在其他位置时，在运行部署脚本和车控编译命令的终端中先 `export EKHO_PREFIX=/path/to/ekho`。安装输出位于车控工作区的 `install_isolated/`。

```bash
source /opt/ros/noetic/setup.bash
cd /home/hx/ws_2d_amr
catkin_make_isolated --install --use-ninja -j1
```

### 4. 启动

复制脚本最后输出的环境设置命令到节点启动终端或整车启动脚本，再按现场流程启动车辆。单独启动节点时运行以下命令。

```bash
roslaunch task_manager task_manager_start.launch
```

在独立构建机上完成编译时，把 `install_isolated/` 和 Ekho 的 `share/ekho-data/` 一并交付到车端，保留动态库软链接。车端将录音放在配置指定目录，安装 ROS Noetic、整车运行依赖和音频运行包。

```bash
sudo apt install libpulse0 libsndfile1 libmpg123-0 libespeak-ng1 espeak-ng-data pulseaudio pulseaudio-utils
```

### 开机配置 RK809 播放通道

在车端将声卡 0 的 `Playback Path` 设为 `SPK_HP`，将播放音量设为左右各 40%，并取消耳机和扬声器静音。此步骤使用 `alsa-utils` 提供的 `amixer`。从 AudioPlay 项目根目录执行安装命令。

```bash
sudo install -m 0755 scripts/setup-alsa-playback.sh /usr/local/sbin/audioplay-alsa-setup
sudo install -m 0644 scripts/audioplay-alsa.service /etc/systemd/system/audioplay-alsa.service
sudo systemctl daemon-reload
sudo systemctl enable --now audioplay-alsa.service
```

用 `alsamixer -c 0` 确认设置。服务执行日志可以用 `journalctl -b -u audioplay-alsa.service` 查看。

#### SBC3562 开机音量

对已有 `rk809-playback-restore.service` 的 SBC3562，将项目中的 RK809 脚本安装到该服务使用的路径。以 `~/audioplay` 为项目目录。脚本会在 PulseAudio 的 RK809 输出就绪后设置 `SPK_HP`，再将 PulseAudio 输出设为 40%，最后将 ALSA `Playback` 左右声道设为 `40%,40%`。

如果设备还启用了旧的 `adjust_volume.service`，先执行 `sudo systemctl disable --now adjust_volume.service`，避免它在开机后再次把 PulseAudio 输出设为 70%。

```bash
sudo install -m 0755 "$HOME/audioplay/scripts/rk809-set-playback-path.sh" \
  /usr/local/sbin/rk809-set-playback-path.sh &&
sudo systemctl restart rk809-playback-restore.service &&
amixer -c 0 -M sget Playback
```

左右声道应显示 `190 [40%] [-24.70dB]`。用 `systemctl is-enabled rk809-playback-restore.service` 检查开机状态。如果显示 `disabled`，执行 `sudo systemctl enable rk809-playback-restore.service`。

关机再开机后，在手动调音或重启服务前，用下面的命令核对本次开机日志和声卡当前值。

```bash
sudo journalctl -b -u rk809-playback-restore.service --no-pager -n 25
amixer -c 0 -M sget Playback
```
