#pragma once

#include "AudioState.h"

/*
    声明故障解析入口 ResolveFaults。输入为原始故障和车辆当前的屏蔽设置，
    解析结果写入 AudioState 的急停标志和故障列表。
*/

namespace audioplay_detail{
    // 仅在原始故障或过滤条件发生变化时，重建可播报的故障列表。
    void ResolveFaults(const RawFaultData& raw, AudioState& state);
} // namespace audioplay_detail
