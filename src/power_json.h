#pragma once
#include "devices.h"

#include <string>

namespace power_json {
template <typename Status>
bool Fresh(const Status& s) {
    return s.batteryBand != BatteryBand::Unreported && s.connected && !s.asleep &&
           s.percent >= 0 && s.percent <= 100;
}

template <typename Status>
bool Charging(const Status& s) {
    return s.charging && (s.batteryBand == BatteryBand::Unreported || (Fresh(s) && s.chargeKnown));
}

// Optional fields use the same spelling in the snapshot and the single-poll CLI output.
template <typename Status>
std::string Fields(const Status& s, const char* space = "") {
    if (!Fresh(s)) return {};
    const char* band = s.batteryBand == BatteryBand::Critical ? "critical" :
                       s.batteryBand == BatteryBand::Low ? "low" : "normal";
    const char* state = !s.chargeKnown ? "unknown" : s.full ? "complete" :
                        s.charging ? "charging" : "on_battery";
    return std::string(",") + space + "\"batteryBand\":" + space + "\"" + band + "\"," + space +
           "\"chargeState\":" + space + "\"" + state + "\"";
}
}  // namespace power_json
