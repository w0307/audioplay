# AudioPlay 语音播报节点

`audioplay_node` 是 ROS 1 Noetic 的独立 catkin 节点，采用 C++14。将本包和车控工程的 `common_msgs`、`vda5050_msgs` 放入同一工作空间，或先加载这两个消息包的安装环境。消息定义必须与车辆运行版本一致。车控端无需链接 AudioPlay。

### 主要模块与数据链路

| 订阅话题 | 消息类型 | 使用的字段 |
| --- | --- | --- |
| `/plc_res_nav_data` | `common_msgs/plc_res_nav_data` | `v_x`、`v_y`、`w`、`status_auto_manual`、`status_charge`、`capacity_remain`、`status_avoid`、`error_normal`、`id_error_device`、`error_code_device` |
| `/nav_data` | `common_msgs/nav_data` | `flag_enable_func`、`error_code`、`error_list_epc`、`id_voice` |
| `/state` | `vda5050_msgs/State` | `paused`、`errors[].errorType` 中的 `ERROR_RCS_TASK` |

1. [AudioPlay](src/AudioPlay.cpp) 在单线程 ROS 回调中更新一份 [AudioState](include/AudioState.h)。三个来源分别计时，收到首帧后即可处理对应的字段。模式值 1 为自动、2 为手动。首次有效模式只记录，行驶时切换不会在停车后补播。
2. [FaultResolver](src/FaultResolver.cpp) 在故障或屏蔽条件改变时按原始位图和设备码重建故障列表。[AnnouncementTable](src/AnnouncementTable.cpp) 定义故障键、优先级和默认文本。PLC 的 `warn_info` 按主工程的 WARNING 级别处理，不参与播报。IPC bit9 为当前主工程保留位。
3. [PlaybackScheduler](src/PlaybackScheduler.cpp) 接收独立快照，控制线程通过 [VoicePolicy 和 VoiceCatalog](src/VoicePolicy.cpp) 选择场景和资源。优先级依次为急停、故障、充电、障碍物或障碍物屏蔽、低电量、模式切换、运动。只保留最新状态和一个播放任务，场景切换时先取消正在播放的任务，等待清理后再播放。
4. 播放线程调用 [AudioEngine](engine/)，优先使用 WAV 或 MP3，录音缺失或解码失败时按引擎原有规则使用 Ekho 文本合成，经 PulseAudio 输出。播放结果回到控制线程，决定重播、重试或结束单次提示。

节点启动时加载一次配置，调度器持有完整配置，策略和资源表只读访问。`voices` 中的 `file` 指定录音，`text` 指定 TTS 备用文案。例如，充电录音 `017.mp3` 缺失或解码失败时，节点使用 Ekho 合成 `charging.text` 中的“车辆正在充电。” 如果 `text` 缺失或留空，节点使用内置文案。

### 屏蔽、诊断和超时

- `flag_enable_func` 的 bit0 对应障碍物屏蔽提示 `010.mp3`，bit1 屏蔽触边，bit2 全局静音（含急停和故障），bit3 只过滤料车连接异常 `common/4`。首次收到 NAV 前默认未屏蔽。现场需核实 HMI 是否发送 bit3。
- 诊断列表排除 `ERROR_SYSTEM`（57）和 `ERROR_CPU_USAGE`（58）。`id_voice == 56` 补充监控心跳异常，与 `ERROR_ROSNODE` 去重。其他编号不直接映射录音。EPC 默认使用内置文本，确认录音后可在 [配置](config/audioplay.json) 的 `voices` 中添加对应键，例如 `fault:epc/ERROR_LASER`。
- 三个话题独立计时，超时阈值为 `policy.input_timeout_ms`（默认 3000 毫秒）。即使 NAV 和 State 从未到达，节点也能根据 PLC 数据播报。每次断流只记录一次超时，恢复首帧会重新提交状态。
- PLC 超时停止运动和充电播报，取消未完成的低电确认，保留已有急停、故障、障碍物和已确认低电量。
- NAV 超时清除语音节点缓存的 IPC、EPC 和 56 号故障，保留最后收到的四项屏蔽设置。若断流前已全局静音，断流期间急停也保持静音。
- State 超时清除语音节点缓存的任务暂停和 RCS 任务异常。上述清理只影响播报，不改变车控状态。

### 0. 放入车控工作空间并安装构建依赖

将当前项目的整个 `audioplay` 目录直接放到 `/home/hx/ws_2d_amr/src/` 下，与 `common_msgs`、`vda5050_msgs` 同级。放好后，包描述文件应位于 `/home/hx/ws_2d_amr/src/audioplay/package.xml`。

首次部署时，在编译 Ekho 前安装构建工具和音频开发库。

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build git python3 autoconf automake libtool pkg-config \
  libjsoncpp-dev libpulse-dev libsndfile1-dev libmpg123-dev libespeak-ng-dev espeak-ng-data
```

构建机需已有 ROS Noetic 和 catkin。只运行已编译产物的目标机，按第 4 步安装音频运行包。

### 1. 准备 Ekho 8.9

Ekho 的版本是 8.9，源码目录是 `third_party/ekho-8.9/`。这份源码已包含 AudioPlay 的 v2 补丁。首次部署时，将编译得到的 `libekho.a`、开发文件和语音数据安装到默认路径 `/opt/ekho-8.9/`。

<details>
<summary>首次编译与安装命令</summary>

命令直接使用项目中已有的 Ekho 8.9 源码，在临时副本中清理旧的编译产物后重新构建。若项目在其他位置，把下面的 `ekho_src` 改成实际路径。复制时只复制代码框内从 `(` 到 `)` 的内容。

```bash
(
  set -e -o pipefail
  ekho_src="/home/hx/2d_amr_ws/src/audioplay/third_party/ekho-8.9"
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
  ./configure CFLAGS="-O0 -fPIC" CXXFLAGS="-O0 -fPIC"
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

### 2. 部署语音资源

录音由车端独立管理。默认录音目录为 `/home/hx/audio`，与车控工作空间同级。catkin 不安装录音。首次部署可从源码目录复制录音，保留已有文件。

```bash
mkdir -p /home/hx/audio
cp -n /home/hx/ws_2d_amr/src/audioplay/audio/*.mp3 /home/hx/audio/
```

### 3. 编译和测试

在干净的 ROS 1 终端中执行。若 Ekho 安装到其他目录，编译前设置 `EKHO_PREFIX`。已经使用 Ninja 的工作空间请沿用原有的 `--use-ninja` 参数。

```bash
source /opt/ros/noetic/setup.bash
cd /home/hx/ws_2d_amr
catkin_make_isolated --install --only-pkg-with-deps audioplay -j2
source install_isolated/setup.bash
```

安装后的可执行文件为 `install_isolated/lib/audioplay/audioplay_node`，默认配置为 `install_isolated/share/audioplay/config/audioplay.json`。使用开发环境时，默认配置位于源码包的 `config/audioplay.json`。

### 4. 启动

```bash
source /opt/ros/noetic/setup.bash
source /home/hx/ws_2d_amr/install_isolated/setup.bash
export EKHO_DATA_PATH=/opt/ekho-8.9/share/ekho-data
roslaunch audioplay audioplay.launch
```

启动文件通过私有参数 `~config_file` 传入配置路径，默认值为 `$(find audioplay)/config/audioplay.json`。车端有独立配置时，可以通过绝对路径指定已有的 JSON 文件，避免重新安装时覆盖现场参数。

```bash
roslaunch audioplay audioplay.launch config_file:=/home/hx/config/audioplay.json
```

直接执行 `rosrun audioplay audioplay_node` 时，若未设置 `~config_file`，节点会查找当前 ROS 环境中的包内默认配置。也可以在命令后加 `_config_file:=/home/hx/config/audioplay.json` 指定文件。

节点只在启动时读取一次配置，修改后需要重启。指定文件无法读取或校验失败时，节点会记录错误并退出。录音目录仍由 JSON 中的 `audio.resource_dir` 指定，默认使用 `/home/hx/audio`。

整车启动时可在总 launch 中加入 `<include file="$(find audioplay)/launch/audioplay.launch"/>`。确认车端的 PulseAudio 服务和输出设备可用。

在独立构建机上完成编译时，把 `install_isolated/` 和 Ekho 的 `share/ekho-data/` 一并交付到车端，保留动态库软链接。车端将录音放在配置指定目录，安装 ROS Noetic、整车运行依赖和音频运行包。

```bash
sudo apt install libjsoncpp1 libpulse0 libsndfile1 libmpg123-0 libespeak-ng1 espeak-ng-data pulseaudio pulseaudio-utils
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

对已有 `rk809-playback-restore.service` 的 SBC3562，将项目中的 RK809 脚本安装到该服务使用的路径。脚本会在 PulseAudio 的 RK809 输出就绪后设置 `SPK_HP`，再将 PulseAudio 输出设为 40%，最后将 ALSA `Playback` 左右声道设为 `40%,40%`。

如果设备还启用了旧的 `adjust_volume.service`，先执行 `sudo systemctl disable --now adjust_volume.service`，避免它在开机后再次把 PulseAudio 输出设为 70%。

```bash
sudo install -m 0755 /home/hx/ws_2d_amr/src/audioplay/scripts/rk809-set-playback-path.sh \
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
