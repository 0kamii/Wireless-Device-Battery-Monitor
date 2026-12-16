#pragma once
#include "../devices.h"

namespace hecate {
inline constexpr wchar_t kDual8kKey[] = L"hecate:g5mpro:dual8k";

// On a wireless reconnect, HECATE Connect logged 100% followed by 80%, 92% or
// 96% within two seconds. Hold just that first 100% out of the UI and history.
// The Windows tray retains the previous entry during the driver's grace period.
class Dual8kReconnect {
    bool reconnecting = false;
    uint64_t confirmAt = 0;

public:
    // Returns the delay until the next check, or zero for normal polling.
    unsigned Filter(std::vector<DeviceStatus>& readings, uint64_t nowMs) {
        for (auto it = readings.begin(); it != readings.end(); ++it) {
            if (it->key != kDual8kKey) continue;
            if (it->asleep || !it->connected || it->via == L"USB cable") {
                reconnecting = true;
                confirmAt = 0;
                return 0;
            }
            if (reconnecting && it->percent == 100) {
                if (!confirmAt) confirmAt = nowMs + 2000;
                if (nowMs < confirmAt) {
                    readings.erase(it);
                    return static_cast<unsigned>(confirmAt - nowMs);
                }
            }
            reconnecting = false;
            confirmAt = 0;
            break;
        }
        return 0;
    }
};
}  // namespace hecate
