#pragma once

#include "AudioState.h"

#include <vda5050_msgs/State.h>
#include <cstdint>
#include <utility>

namespace agv_audio_integration {

    // disabled_functions 来自 enable_mcu_sensor_：bit0 避障，bit1 触边，bit2 全部语音，bit3 料车报警
    // plc_mode 来自 PLC 的 status_auto_manual，1 自动，2 手动，其余为未知模式
    inline AudioState ToAudioState(const vda5050_msgs::State& source, std::uint8_t disabled_functions,
                                   std::int8_t plc_mode) {
        AudioState target;
        target.obstacle_disabled = (disabled_functions & 0x01u) != 0;
        target.touch_disabled = (disabled_functions & 0x02u) != 0;
        target.voice_disabled = (disabled_functions & 0x04u) != 0;
        target.cart_alarm_disabled = (disabled_functions & 0x08u) != 0;

        target.e_stop = source.safetyState.eStop;
        target.field_violation = source.safetyState.fieldViolation;
        target.charging = source.batteryState.charging;
        target.battery_percent = source.batteryState.batteryCharge;
        if (plc_mode == 1) {
            target.operating_mode = "AUTOMATIC";
        } else if (plc_mode == 2) {
            target.operating_mode = "MANUAL";
        }
        target.driving = source.driving;
        target.paused = source.paused;
        target.vx_m_s = source.velocity.vx;
        target.vy_m_s = source.velocity.vy;
        target.omega_rad_s = source.velocity.omega;

        target.errors.reserve(source.errors.size());
        for (const auto& item : source.errors){
            AudioError error;
            error.type = item.errorType;
            error.description = item.errorDescription;
            error.level = item.errorLevel;
            target.errors.push_back(std::move(error));
        }

        return target;
    }

} // namespace agv_audio_integration

