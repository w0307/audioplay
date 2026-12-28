#pragma once

#include "VoiceTypes.h"

/*
    定义场景规则 SceneRule 和故障规则 ErrorRule，声明对应的查询接口。
    故障解析和播报策略通过这些接口获取优先级、资源键、设备名称和默认文案。
*/

namespace audioplay_detail{

    struct SceneRule{      // 场景规则
        Scene scene;       // 场景枚举值
        const char* key;   // 播放场景在资源表中对应的键
        unsigned priority; // 越小越优先；None 不参与选择
        const char* text;  // 默认文案；可为空，表示不播报
    };

    const SceneRule& RuleFor(Scene scene);

    struct ErrorRule{
        const char* type;
        int bit; // -1：名称匹配；0..31：位图匹配
        FaultKind kind;
        unsigned order;
        const char* key;
        const char* text;
        bool emergency;
    };

    const ErrorRule* FindEpcError(const std::string& name);
    const ErrorRule& RcsTaskRule();
    const ErrorRule* FindBitError(const std::string& type, unsigned bit);
    unsigned FaultPriority(FaultKind kind);

    // 故障设备 ID 与机构设备 ID 是不同字段。这里只维护 DEVICE_ERROR 的设备
    const char* DeviceName(std::uint32_t id);
    // 返回接在设备名称后面的故障文案；未定义的码返回 nullptr
    const char* DeviceErrorText(std::uint32_t id, std::uint32_t code);

} // namespace audioplay_detail
