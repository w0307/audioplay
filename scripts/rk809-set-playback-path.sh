#!/bin/bash
# 等待 PulseAudio 的 RK809 输出就绪，设置并回读播放通路。
# 确认通路为 SPK_HP 后，将 PulseAudio 输出音量和 ALSA 播放音量设为 40%。
# Target: SPK_HP
# Card: 0
# Control: numid=37
# ==================================================

AMIXER="/usr/bin/amixer"
PACTL="/usr/bin/pactl"

# PulseAudio 使用的 Socket
export PULSE_SERVER="unix:/tmp/pulse-socket"

# RK809 HiFi Sink
PA_SINK="alsa_output.platform-rk809-sound.HiFi__hw_rockchiprk809__sink"

echo "[RK809] Waiting for PulseAudio initialization..."

PA_READY=0

# 最多等待60秒
for i in {1..60}; do
    if "$PACTL" info >/dev/null 2>&1; then

       if "$PACTL" list short sinks 2>/dev/null | grep -Fq "$PA_SINK"; then
          PA_READY=1
          break
       fi

    fi

    sleep 1
done

if [ "$PA_READY" -ne 1 ]; then
   echo "[RK809] ERROR: PulseAudio initialization timeout"
   exit 1
fi

echo "[RK809] PulseAudio HiFi Sink ready"

# 等待音频 Profile 完成初始化
sleep 2

# 设置 Playback Path 为 SPK_HP
for i in {1..5}; do

   "$AMIXER" -c 0 cset numid=37 6 >/dev/null 2>&1

   CURRENT=$("$AMIXER" -c 0 cget numid=37 2>/dev/null)

   if echo "$CURRENT" | grep -q 'values=6'; then

      echo "[RK809] Playback Path successfully set to SPK_HP"
      "$PACTL" set-sink-volume "$PA_SINK" 40% || exit 1
      echo "[RK809] PulseAudio sink volume set to 40%"
      "$AMIXER" -c 0 -M sset Playback 40%,40% || exit 1
      exit 0

   fi

   echo "[RK809] Retry setting Playback Path: $i"
   sleep 1
done

echo "[RK809] ERROR: Failed to set SPK_HP"
exit 1
