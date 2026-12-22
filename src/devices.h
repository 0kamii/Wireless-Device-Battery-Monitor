#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <utility>
#include <map>
#include <set>

enum class DeviceKind { Other, Mouse, Headset, Keyboard, Gamepad, Phone, Microphone, Speaker, Touchpad };

// A device's own severity band is independent of the configured alert threshold.
enum class BatteryBand { Unreported, Normal, Low, Critical };

// A query outcome is independent of both battery level and power source.
enum class BatteryOutcome {
    Unspecified, Reported, Cached, SleepReported, NoResponse, Unavailable,
    QueryFailed, InvalidResponse, NotYetRead, Disconnected
};

// One battery of a device with several, e.g. the left earbud, the right one and the case (PR #3946).
struct BatteryComponent {
    std::wstring name;      // L"Left", L"Right", L"Case", ...
    int percent = -1;       // 0..100, or -1 when unknown
    bool charging = false;
    bool full = false;
};

// One battery-powered device, as seen during a single poll.
struct DeviceStatus {
    std::wstring key;          // stable identity across polls (used for the tray icon id)
    std::wstring name;         // human readable name
    std::wstring via;          // "2.4 GHz receiver", "Bluetooth", "USB cable", ...
    DeviceKind kind = DeviceKind::Other;
    int  percent    = -1;      // 0..100, or -1 when unknown right now
    std::wstring detail;       // extra breakdown for the tooltip, e.g. "L 80%, R 75%, case 40%"
    std::wstring levelText;    // set when the device only reports coarse levels ("Low", "Full"...)
    std::wstring note;         // advice shown while there is no level (an English phrase, translated by the UI)
    bool charging   = false;
    bool full       = false;   // on power and fully charged (charging may also be set)
    bool asleep     = false;   // receiver answered but the device is sleeping (keep last value)
    bool connected  = true;    // false: receiver present, device switched off (hidden)
    int  millivolts = 0;       // battery voltage when reported (0 = unknown)
    bool percentFromVoltage = false;  // percent worked out from millivolts by a discharge curve
    unsigned char chargeCurve = 0;    // voltage_charge::Curve to use while charging (0 = none)
    int  graceSec   = 0;       // keep showing the last value this long if the device stops answering
    unsigned short vid = 0;    // USB / Bluetooth HID vendor id when known (picks the brand color)
    bool unsupported = false;  // seen but no driver reads its battery: listed in the menu only (PR #2463)
    std::vector<BatteryComponent> batteries;  // each battery, when the device reports several (PR #3946)
    bool hasCapacity = false;               // capacities below are reported by the hardware (PR #3946)
    uint32_t designCapacityMwh = 0;
    uint32_t fullChargeCapacityMwh = 0;
    // Windows device container id ("{...}") of a Bluetooth device, used to join readings from
    // vendor drivers and Windows' Bluetooth battery service; also used to disconnect idle controllers.
    std::wstring btContainer;
    bool showLastBatteryOffline = false;  // show the last reading, dimmed, when the receiver reports no link
    unsigned retryAfterMs = 0;  // nonzero: withhold this provisional reading and poll again after this delay
    BatteryBand batteryBand = BatteryBand::Unreported;
    bool chargeKnown = false;  // explicit power information, including a confirmed on-battery state

    unsigned short pid = 0;
    bool rawReportPolicy = false;  // retain only confirmed reports on the same physical receiver
    BatteryOutcome outcome = BatteryOutcome::Unspecified;
    std::wstring cacheIdentity;
    std::wstring transportId;
    int transportSlot = -1;
    std::wstring logicalIdentity;  // positive unit identity when available
    std::wstring joinedFrom;       // original source when settings explicitly join two connections
    std::uint64_t reportTick = 0;
    std::string reportUtc;
    std::int64_t reportSeconds = 0;

    bool FullyCharged() const {
        return full || (!chargeKnown && charging && percent >= 100);
    }

    bool PowerPending() const {
        return batteryBand != BatteryBand::Unreported && !chargeKnown;
    }

    bool OnExternalPower() const { return charging || full; }

    // History has one bit to delimit discharge segments. A completed charge on
    // external power still breaks the segment, even though the bolt is off.
    bool HistoryOnPower() const { return charging || (chargeKnown && full); }

    const wchar_t* BatteryWarning() const {
        if (!connected || asleep || percent < 0 || !chargeKnown || OnExternalPower()) return nullptr;
        if (batteryBand == BatteryBand::Critical) return L"Battery critically low";
        if (batteryBand == BatteryBand::Low) return L"Low battery";
        return nullptr;
    }

    // Keep the last band only as provenance for a cached level. With no live percent
    // it must not be emitted as telemetry or used to assert a current warning.
    void MissedPowerReport() {
        if (batteryBand == BatteryBand::Unreported) return;
        percent = -1;
        charging = full = chargeKnown = false;
    }
};

// Drops repeats of the same device. Two nodes can describe one physical device (a mouse behind its
// receiver answers on the receiver's node and on its own), and every driver names a device by its
// identity, so entries that share a key are one device and only the first is kept.
inline std::vector<DeviceStatus> DedupeByKey(std::vector<DeviceStatus> list) {
    std::vector<DeviceStatus> out;
    out.reserve(list.size());
    for (auto& s : list) {
        bool seen = false;
        for (const auto& k : out) seen = seen || k.key == s.key;
        if (!seen) out.push_back(std::move(s));
    }
    return out;
}

// Queries every supported device. Blocking (can take a second or two); call from a worker thread.
std::vector<DeviceStatus> PollAllDevices();

// The resident app needs evidence of receiver presence even on a silent poll.
struct DevicePollSnapshot {
    std::vector<DeviceStatus> devices;
    std::map<std::wstring, DeviceStatus> priorReports;  // confirmed results before a retry, by binding
    std::set<std::wstring> presentTransports;
    std::set<std::pair<unsigned short, unsigned short>> ignoredProducts;
    std::map<std::wstring, BatteryOutcome> transportOutcomes;
    std::map<std::pair<std::wstring, int>, BatteryOutcome> slotOutcomes;
    bool inventoryComplete = false;
};
#ifdef _WIN32
DevicePollSnapshot PollDevicesSnapshot();
#endif

// Prints every HID collection (for adding support for new devices).
std::wstring DumpHidCollections();

// Releases background driver sessions (e.g. AAP channels) cleanly before exit.
void ShutdownDevices();
