#pragma once
#include "../devices.h"

namespace hecate {
// On a wireless reconnect, HECATE Connect logged 100% followed by 80%, 92% or
// 96% within two seconds. Hold just that first 100% out of the UI and history.
class Dual8kReconnect {
    bool reconnecting = false;
    uint64_t confirmAt = 0;

public:
    void Check(DeviceStatus& s, bool cable, uint64_t nowMs) {
        if (cable || s.asleep || !s.connected) {
            reconnecting = true;
            confirmAt = 0;
            return;
        }
        if (reconnecting && s.percent == 100) {
            if (!confirmAt) confirmAt = nowMs + 2000;
            if (nowMs < confirmAt) {
                s.percent = -1;
                s.retryAfterMs = static_cast<unsigned>(confirmAt - nowMs);
                return;
            }
        }
        reconnecting = false;
        confirmAt = 0;
    }
};
}  // namespace hecate
