#!/usr/bin/env bash
# 等待指定声卡的 ALSA 控件就绪，选择 SPK_HP 通路并设置初始音量。
# 解除可用的耳机和扬声器静音开关，默认使用声卡 0。
set -euo pipefail

card=${1:-0}

if ! command -v amixer >/dev/null; then
    printf '%s\n' 'amixer is missing. Install alsa-utils.' >&2
    exit 1
fi

for attempt in {1..15}; do
    if amixer -c "$card" cget "name='Playback Path'" >/dev/null 2>&1; then
        break
    fi
    if (( attempt == 15 )); then
        printf 'ALSA card %s: Playback Path is un  available.\n' "$card" >&2
        exit 1
    fi
    sleep 1
done

amixer -c "$card" cset "name='Playback Path'" SPK_HP
amixer -c "$card" -M sset Playback 40%,40%

for output in Headphone Speaker; do
    if amixer -c "$card" sget "$output" >/dev/null 2>&1; then
        amixer -c "$card" sset "$output" unmute
    else
        printf 'ALSA card %s: mixer switch %s is unavailable.\n' "$card" "$output" >&2
    fi
done
