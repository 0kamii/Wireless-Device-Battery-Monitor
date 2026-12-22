#pragma once
// Resident presentation policy. No HID access, UI, clocks or persistence here.
#include "devices.h"
#include "reading_freshness.h"

namespace battery_state {

enum class State { Current, LastKnown, Unknown, Disconnected };
enum class Reason {
    None, SleepReported, NoResponse, Unavailable, QueryFailed, InvalidResponse,
    NotYetRead, ReadingAged, Disconnected
};

struct Reading {
    int percent = -1;
    std::uint64_t tick = 0;
    std::string utc;
    std::wstring identity;
    std::wstring transport;
    int slot = -1;
    std::wstring logicalIdentity;
    std::wstring sourceKey;
};

struct Observation {
    bool resetTracking = false;  // A different device, not a joined connection handover.
    bool sample = false;
};

inline bool Confirmed(const DeviceStatus& s) {
    return reading_freshness::Confirmed(s.percent, s.connected, s.asleep) &&
           (s.outcome == BatteryOutcome::Unspecified || s.outcome == BatteryOutcome::Reported) &&
           (!s.rawReportPolicy || (s.outcome == BatteryOutcome::Reported && s.reportTick != 0));
}

inline bool ChangedSource(const DeviceStatus& s, const Reading& r) {
    const auto& source = s.joinedFrom.empty() ? s.key : s.joinedFrom;
    return !r.sourceKey.empty() && source != r.sourceKey;
}

// Only drivers that opted in are bound to a receiver. All others keep one reading per device key.
inline bool Unbound(const DeviceStatus& s, const Reading& r) {
    return !s.rawReportPolicy && r.identity.empty();
}

// The device's own unit ID proves that it only moved, e.g. from its receiver to Bluetooth.
inline bool SameUnit(const DeviceStatus& s, const Reading& r) {
    return !s.logicalIdentity.empty() && s.logicalIdentity == r.logicalIdentity;
}

inline bool SameBinding(const DeviceStatus& s, const Reading& r) {
    if (ChangedSource(s, r)) return false;
    if (!s.rawReportPolicy) return r.identity.empty();
    return !s.cacheIdentity.empty() && !s.transportId.empty() &&
           s.cacheIdentity == r.identity && s.transportId == r.transport;
}

inline bool CanApply(const DeviceStatus& s, const Reading& r) {
    if (s.rawReportPolicy && (s.cacheIdentity.empty() || s.transportId.empty())) return false;
    if (Unbound(s, r)) return true;
    // Allow a verified reading from a joined connection, but never downgrade
    // a known receiver because its own model or unit lookup failed.
    if (ChangedSource(s, r)) return Confirmed(s) || r.percent < 0;
    return s.rawReportPolicy || r.identity.empty();
}

inline Observation Observe(Reading& r, const DeviceStatus& s, std::uint64_t now) {
    Observation result;
    if (!CanApply(s, r)) return result;
    // Entries are keyed by the joined device. A handover replaces just the
    // source's reading. The device keeps its alert latches and charge session.
    if (Unbound(s, r)) {
        // Nothing to rebind.
    } else if (ChangedSource(s, r)) {
        r = Reading{};
    } else if (s.rawReportPolicy && (!r.identity.empty() || r.percent >= 0) && !SameBinding(s, r) && !SameUnit(s, r)) {
        // A legacy estimate cannot seed a receiver binding. An empty cache on
        // normal startup is not evidence that the hardware was replaced.
        r = Reading{};
        result.resetTracking = true;
    }
    r.sourceKey = s.joinedFrom.empty() ? s.key : s.joinedFrom;
    if (s.rawReportPolicy) {
        r.identity = s.cacheIdentity;
        r.transport = s.transportId;
        r.slot = s.transportSlot;
        r.logicalIdentity = s.logicalIdentity;
    }
    if (Confirmed(s)) {
        r.percent = s.percent;
        r.tick = s.reportTick ? s.reportTick : now;
        r.utc = s.reportUtc;
        result.sample = true;
    }
    return result;
}

inline bool Removed(const Reading& r, const DevicePollSnapshot& poll) {
    return !r.transport.empty() && poll.inventoryComplete && !poll.presentTransports.count(r.transport);
}

inline BatteryOutcome MissingOutcome(const Reading& r, const DevicePollSnapshot& poll) {
    auto slot = poll.slotOutcomes.find({r.transport, r.slot});
    if (slot != poll.slotOutcomes.end()) return slot->second;
    auto found = poll.transportOutcomes.find(r.transport);
    return found == poll.transportOutcomes.end() ? BatteryOutcome::QueryFailed : found->second;
}

enum class MissingAction { KeepBound, KeepGrace, Remove, Invalidate };

inline bool SameSlot(const Reading& r, const DeviceStatus& s) {
    return r.slot >= 0 && r.slot == s.transportSlot && !r.transport.empty() && r.transport == s.transportId;
}

inline bool Superseded(const Reading& r, const DevicePollSnapshot& poll) {
    for (const auto& replacement : poll.devices)
        if (SameSlot(r, replacement) &&
            !replacement.logicalIdentity.empty() && replacement.logicalIdentity != r.logicalIdentity)
            return true;
    return false;
}

inline bool AmbiguousSlot(const DeviceStatus& s, const Reading& reading) {
    return s.logicalIdentity.empty() && SameSlot(reading, s) && !reading.logicalIdentity.empty();
}

// Only inventory evidence or an explicit exclusion invalidates an established binding.
// Legacy, unbound devices keep their existing short grace period.
inline MissingAction Missing(const DeviceStatus& s, const Reading& r, const DevicePollSnapshot& poll,
                             std::uint64_t lastSeen, std::uint64_t now, std::uint64_t pollMs,
                             bool sameNameLive) {
    if (poll.ignoredProducts.count({s.vid, s.pid}) || Superseded(r, poll)) return MissingAction::Invalidate;
    if (s.rawReportPolicy && !r.transport.empty())
        return Removed(r, poll) ? MissingAction::Invalidate : MissingAction::KeepBound;
    if (s.graceSec > 0 && s.connected && !sameNameLive &&
        reading_freshness::AgeMs(lastSeen, now) <
            std::max<std::uint64_t>(static_cast<std::uint64_t>(s.graceSec) * 1000, 2 * pollMs))
        return MissingAction::KeepGrace;
    return MissingAction::Remove;
}

// Keep the legacy charging workaround local to unopted devices. Opted-in reports
// are immutable even if an older report with the same display name was higher.
class ChargeSmoother {
    struct Idle { int percent; std::uint64_t tick; };
    std::map<std::wstring, Idle> idle_;
public:
    void Apply(DeviceStatus& s, std::uint64_t now) {
        if (s.rawReportPolicy || s.batteryBand != BatteryBand::Unreported || s.percent < 0 || s.name.empty() ||
            s.name.find(L"wireless device") != std::wstring::npos) return;
        if (!s.charging) { idle_[s.name] = {s.percent, now}; return; }
        auto it = idle_.find(s.name);
        if (it == idle_.end() || reading_freshness::AgeMs(it->second.tick, now) > 12ull * 60 * 60 * 1000) return;
        if (s.percent < it->second.percent) {
            s.percent = it->second.percent;
            s.levelText.clear();
        } else idle_.erase(it);
    }
};

inline Reason OutcomeReason(const DeviceStatus& s) {
    switch (s.outcome) {
        case BatteryOutcome::SleepReported: return Reason::SleepReported;
        case BatteryOutcome::NoResponse: return Reason::NoResponse;
        case BatteryOutcome::Unavailable: return Reason::Unavailable;
        case BatteryOutcome::QueryFailed: return Reason::QueryFailed;
        case BatteryOutcome::InvalidResponse: return Reason::InvalidResponse;
        case BatteryOutcome::NotYetRead: return Reason::NotYetRead;
        case BatteryOutcome::Disconnected: return Reason::Disconnected;
        case BatteryOutcome::Cached: return Reason::ReadingAged;
        default: break;
    }
    if (s.asleep && s.outcome == BatteryOutcome::Unspecified) return Reason::SleepReported;
    if (s.percent > 100) return Reason::InvalidResponse;
    // An unbound device is only listed without a level when it answered without one.
    if (s.percent < 0) return s.rawReportPolicy ? Reason::NoResponse : Reason::Unavailable;
    return Reason::None;
}

struct View {
    State state = State::Unknown;
    Reason reason = Reason::NotYetRead;
    int percent = -1;
    bool live = false;
    bool dim = true;
    bool charging = false;
    bool full = false;
    bool asleep = false;
    std::uint64_t readingTick = 0;
    std::string readingUtc;
};

inline View Resolve(const DeviceStatus& s, const Reading& r, std::uint64_t now,
                    std::uint64_t pollMs, bool dimHistorical) {
    View v;
    const bool bound = SameBinding(s, r);
    if (bound && r.percent >= 0) {
        v.percent = r.percent;
        v.readingTick = r.tick;
        v.readingUtc = r.utc;
    }
    const bool confirmed = Confirmed(s) && bound;
    if (confirmed) {
        v.percent = s.percent;
        v.readingTick = s.reportTick ? s.reportTick : r.tick;
        v.readingUtc = !s.reportUtc.empty() ? s.reportUtc : r.utc;
    } else if (!s.rawReportPolicy && s.percent >= 0 && s.percent <= 100) {
        // A driver may supply a cached percentage without its original receipt time.
        v.percent = s.percent;
    }
    if (!s.connected || s.outcome == BatteryOutcome::Disconnected) {
        v.state = State::Disconnected;
        v.reason = Reason::Disconnected;
        if (!s.showLastBatteryOffline) v.percent = -1;
        return v;
    }
    const auto age = reading_freshness::Classify(v.readingTick, now, pollMs);
    v.live = confirmed && (s.rawReportPolicy ? age == reading_freshness::State::Fresh
                                             : age != reading_freshness::State::Stale);
    v.reason = OutcomeReason(s);
    if (v.live) {
        v.state = State::Current;
        v.reason = Reason::None;
        v.dim = false;
        v.charging = s.charging;
        v.full = s.FullyCharged();
    } else if (v.percent >= 0) {
        v.state = State::LastKnown;
        v.dim = dimHistorical;
        if (v.reason == Reason::None) v.reason = Reason::ReadingAged;
    } else {
        v.state = State::Unknown;
    }
    v.asleep = v.reason == Reason::SleepReported;
    // Some devices report no level while they charge (GameSir pads, HECATE G5M PRO).
    if (!s.rawReportPolicy && !s.asleep && s.percent < 0 && s.charging) v.charging = true;
    return v;
}

// Silence cannot establish sleep or any current power state.
inline void MarkMissing(DeviceStatus& s, BatteryOutcome reason) {
    s.percent = -1;
    s.charging = s.full = s.chargeKnown = false;
    s.asleep = reason == BatteryOutcome::SleepReported;
    s.outcome = reason;
    s.reportTick = 0;
    s.reportSeconds = 0;
    s.reportUtc.clear();
    s.detail.clear();
    s.levelText.clear();
    s.millivolts = 0;
}

// Keep the large display number separate from the sample passed to estimators.
inline DeviceStatus ForDashboard(const DeviceStatus& s, const View& view) {
    auto result = s;
    if (!view.live) {
        MarkMissing(result, s.outcome);
        result.asleep = view.asleep;
        result.charging = view.charging;
        result.batteries.clear();
        result.batteryBand = BatteryBand::Unreported;
    }
    return result;
}

// A retry for a different device can race an unplug or a missed reply. Keep the
// first confirmed report as history only, never as evidence of current power.
inline void MergeRetry(DevicePollSnapshot& second, const DevicePollSnapshot& first) {
    std::set<std::wstring> keys;
    for (const auto& s : second.devices) keys.insert(s.key);
    for (const auto& s : first.devices) {
        if (!s.rawReportPolicy) {
            if (keys.insert(s.key).second) second.devices.push_back(s);
            continue;
        }
        Reading r;
        if (!Observe(r, s, s.reportTick).sample || Removed(r, second) || Superseded(r, second) ||
            second.ignoredProducts.count({s.vid, s.pid})) continue;
        second.priorReports.emplace(s.cacheIdentity, s);
        if (!keys.insert(s.key).second) continue;
        auto missing = s;
        MarkMissing(missing, MissingOutcome(r, second));
        second.devices.push_back(std::move(missing));
    }
}

inline bool CanMeasure(const DeviceStatus& s, const Reading& r, const Observation& observation,
                       std::uint64_t now, std::uint64_t pollMs) {
    return observation.sample && Resolve(s, r, now, pollMs, false).live;
}

inline bool Hidden(const View& view, DeviceKind kind, bool hasReading, bool explicitlyHidden,
                   bool showDisconnected, bool hideLastKnown, bool keepMouse) {
    if (explicitlyHidden) return true;
    if (showDisconnected && view.state == State::Disconnected) return false;
    if (hideLastKnown && keepMouse && kind == DeviceKind::Mouse && hasReading) return false;
    // A reading that only aged, e.g. while polling is paused, is not a device that stopped answering.
    return hideLastKnown && (view.asleep || (view.state == State::LastKnown && view.reason != Reason::ReadingAged));
}

inline const char* StateId(State state) {
    switch (state) {
        case State::Current: return "current";
        case State::LastKnown: return "last_known";
        case State::Disconnected: return "disconnected";
        default: return "unknown";
    }
}

inline const char* ReasonId(Reason reason) {
    switch (reason) {
        case Reason::None: return "none";
        case Reason::SleepReported: return "sleep_reported";
        case Reason::NoResponse: return "no_response";
        case Reason::Unavailable: return "unavailable";
        case Reason::QueryFailed: return "query_failed";
        case Reason::InvalidResponse: return "invalid_response";
        case Reason::ReadingAged: return "reading_aged";
        case Reason::Disconnected: return "disconnected";
        default: return "not_yet_read";
    }
}

}  // namespace battery_state
