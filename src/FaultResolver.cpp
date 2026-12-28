#include "FaultResolver.h"
#include "AnnouncementTable.h"

#include <algorithm>
#include <tuple>

/*
    解析 PLC 公共故障位、设备故障码、IPC 位图、EPC 诊断和 RCS 任务异常。
    单独标记急停，按设置过滤触边和料车故障，再将其余故障按优先级排序并去重。
*/

namespace audioplay_detail{
    namespace{
        // 同一故障可能同时来自诊断列表和语音编号，统一使用资源键去重。
        void AddRule(AudioState& state, const ErrorRule& rule){
            if (rule.emergency){
                state.emergency_stop = true;
                return;
            }

            if (rule.kind == FaultKind::Touch && state.touch_disabled){
                return;
            }

            Fault fault;
            fault.kind = rule.kind;
            fault.order = rule.order;
            fault.stable_key = rule.key;
            fault.fallback_text = rule.text;
            state.faults.push_back(std::move(fault));
        }

        // 设备编号和故障码已经在 PLC 回调中恢复成无符号原值。
        void AddDevice(AudioState& state, unsigned id, unsigned code){
            if (id == 0){
                return;
            }

            Fault fault;
            fault.kind = FaultKind::Device;
            fault.device_id = id;
            fault.code = code;
            fault.stable_key = "device/" + std::to_string(id) + "/" + std::to_string(code);

            const char* name = DeviceName(id);
            const char* text = DeviceErrorText(id, code);
            if (name){
                fault.fallback_text = name;
                fault.fallback_text += text ? text : "故障，故障码" + std::to_string(code) + "。";
            }
            else{
                fault.fallback_text =
                    "车体设备故障，设备编号" + std::to_string(id) + "，故障码" + std::to_string(code) + "。";
            }
            state.faults.push_back(std::move(fault));
        }

        // PLC 未定义的故障位仍需给出通用提示。料车屏蔽只影响 bit4。
        void AddCommon(AudioState& state, unsigned bit){
            if (bit == 4 && state.cart_alarm_disabled){
                return;
            }

            if (const auto* rule = FindBitError("COMMON_ERROR", bit)){
                AddRule(state, *rule);
                return;
            }

            Fault fault;
            fault.order = 100 + bit;
            fault.stable_key = "common/" + std::to_string(bit);
            fault.fallback_text = "车辆通用故障，请检查。";
            state.faults.push_back(std::move(fault));
        }

        // 诊断名称只在 EPC 表内查找，避免其他来源的名称绕过屏蔽规则。
        void AddEpc(AudioState& state, const std::string& name){
            if (name == "ERROR_SYSTEM" || name == "ERROR_CPU_USAGE" || name.empty()){
                return;
            }

            if (const auto* rule = FindEpcError(name)){
                AddRule(state, *rule);
                return;
            }

            Fault fault;
            fault.order = 300;
            fault.stable_key = "epc/" + name;
            fault.fallback_text = "车辆故障，请检查。";
            state.faults.push_back(std::move(fault));
        }
    } // namespace

    void ResolveFaults(const RawFaultData& raw, AudioState& state){
        state.emergency_stop = false;
        state.faults.clear();

        // 公共故障和 IPC 故障均按 16 位位图解析。
        for (unsigned bit = 0; bit < 16; ++bit){
            const unsigned mask = 1u << bit;
            if (raw.common & mask){
                AddCommon(state, bit);
            }
            if (raw.ipc & mask){
                if (const auto* rule = FindBitError("IPC", bit)){
                    AddRule(state, *rule);
                }
            }
        }

        AddDevice(state, raw.device_id, raw.device_code);
        for (const auto& name : raw.epc){
            AddEpc(state, name);
        }
        if (raw.rosnode){
            AddEpc(state, "ERROR_ROSNODE");
        }
        if (raw.rcs_task){
            AddRule(state, RcsTaskRule());
        }

        // 排序与输入顺序无关，避免同一组故障反复打断当前播放。
        auto& faults = state.faults;
        std::sort(
            faults.begin(), faults.end(),
            [](const Fault& a, const Fault& b){
                return std::make_tuple(FaultPriority(a.kind), a.order, a.device_id, a.code, a.stable_key) <
                       std::make_tuple(FaultPriority(b.kind), b.order, b.device_id, b.code, b.stable_key);
            });

        const auto duplicate = std::unique(faults.begin(), faults.end(),
                                           [](const Fault& a, const Fault& b){
                                               return a.stable_key == b.stable_key;
                                           });
        faults.erase(duplicate, faults.end());
    }
} // namespace audioplay_detail
