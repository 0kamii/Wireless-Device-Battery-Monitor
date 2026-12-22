// Production resident-state policy with deterministic clocks; no HID or persistence.
#include "../src/battery_state.h"
#include "../src/alert_rules.h"
#include "../src/charge_estimate.h"

#include <cassert>
#include <cstdio>

using namespace battery_state;

DeviceStatus Report(int percent, std::uint64_t tick = 1000) {
    DeviceStatus s;
    s.key = L"sonix:388D:0002";
    s.name = L"Lofree Flow 2";
    s.kind = DeviceKind::Keyboard;
    s.vid = 0x388d;
    s.pid = 2;
    s.graceSec = 90;
    s.rawReportPolicy = true;
    s.outcome = BatteryOutcome::Reported;
    s.cacheIdentity = L"flow2|container:receiver-a";
    s.transportId = L"container:receiver-a";
    s.percent = percent;
    s.reportTick = tick;
    s.reportUtc = "2026-11-22T09:00:00Z";
    s.reportSeconds = 1795338000;
    return s;
}

View Apply(Reading& reading, const DeviceStatus& s, std::uint64_t now, bool dim = true) {
    Observe(reading, s, now);
    return Resolve(s, reading, now, 30000, dim);
}

int main() {
    // A first query pending, silence, explicit sleep and unavailable are distinct.
    for (const auto outcome : {BatteryOutcome::NotYetRead, BatteryOutcome::NoResponse,
                               BatteryOutcome::SleepReported, BatteryOutcome::Unavailable,
                               BatteryOutcome::QueryFailed, BatteryOutcome::InvalidResponse}) {
        Reading r;
        auto s = Report(-1);
        s.outcome = outcome;
        auto v = Apply(r, s, 2000);
        assert(v.state == State::Unknown && v.percent == -1 && !v.live && !v.charging);
        assert(v.reason == OutcomeReason(s));
        assert(v.asleep == (outcome == BatteryOutcome::SleepReported));
        assert(r.tick == 0 && r.utc.empty());
    }

    // Every historical reason keeps its original valid report, including 0 and 100.
    for (int percent : {0, 73, 100}) {
        Reading r;
        auto s = Report(percent);
        assert(Apply(r, s, 1500).state == State::Current);
        assert(r.tick == 1000 && r.percent == percent);
        for (const auto outcome : {BatteryOutcome::NoResponse, BatteryOutcome::SleepReported,
                                   BatteryOutcome::Unavailable, BatteryOutcome::QueryFailed,
                                   BatteryOutcome::InvalidResponse, BatteryOutcome::Cached}) {
            auto missing = s;
            missing.percent = -1;
            missing.outcome = outcome;
            missing.charging = missing.full = true;  // unsupported flags cannot leak
            auto v = Apply(r, missing, 950000);
            assert(v.state == State::LastKnown && v.percent == percent && !v.live && v.dim);
            assert(!v.charging && !v.full && r.tick == 1000 && r.utc == s.reportUtc);
            assert(!Resolve(missing, r, 950000, 30000, false).dim);
        }
        s.reportTick = 1000000;
        s.reportUtc = "2026-11-22T09:16:39Z";
        assert(Apply(r, s, 1000500).live && r.tick == 1000000 && r.percent == percent);
    }

    // Age-only transitions are presentation, not invented failed query evidence.
    Reading r;
    auto s = Report(73);
    Apply(r, s, 2000);
    auto aged = Resolve(s, r, 181000, 30000, true);
    assert(aged.state == State::LastKnown && aged.reason == Reason::ReadingAged);
    assert(s.outcome == BatteryOutcome::Reported && r.tick == 1000);
    assert(Resolve(s, r, 86401000, 30000, true).percent == 73);
    // Longer polling intervals keep the existing age thresholds.
    assert(Resolve(s, r, 181000, 600000, true).live);
    // Receipt timestamps survive other slow driver polls and late UI delivery.
    assert(!Apply(r, s, 900000).live && r.tick == 1000);
    assert(!CanMeasure(s, r, Observe(r, s, 900000), 900000, 30000));
    const auto ageBefore = reading_freshness::AgeMs(r.tick, 900000);
    s.reportUtc = "2020-01-01T00:00:00Z";  // changed wall clock does not change elapsed age
    assert(reading_freshness::AgeMs(r.tick, 900000) == ageBefore);
    assert(Resolve(s, r, 900000, 30000, true).reason == Reason::ReadingAged);

    // Missing status beyond grace retains a bound cache, even with another name match.
    DevicePollSnapshot poll;
    poll.inventoryComplete = true;
    poll.presentTransports.insert(s.transportId);
    poll.transportOutcomes[s.transportId] = BatteryOutcome::NoResponse;
    assert(Missing(s, r, poll, 1000, 86401000, 30000, true) == MissingAction::KeepBound);
    assert(MissingOutcome(r, poll) == BatteryOutcome::NoResponse);
    // Slot-specific failure evidence takes precedence without leaking across slots.
    r.slot = 1;
    poll.slotOutcomes[{r.transport, 1}] = BatteryOutcome::QueryFailed;
    poll.slotOutcomes[{r.transport, 2}] = BatteryOutcome::NoResponse;
    assert(MissingOutcome(r, poll) == BatteryOutcome::QueryFailed);
    r.slot = 2;
    assert(MissingOutcome(r, poll) == BatteryOutcome::NoResponse);
    r.slot = 3;
    assert(MissingOutcome(r, poll) == BatteryOutcome::NoResponse);  // transport fallback
    r.slot = -1;
    poll.slotOutcomes.clear();
    poll.presentTransports.clear();
    poll.inventoryComplete = false;
    assert(Missing(s, r, poll, 1000, 86401000, 30000, false) == MissingAction::KeepBound);
    poll.transportOutcomes.clear();
    assert(MissingOutcome(r, poll) == BatteryOutcome::QueryFailed);
    poll.inventoryComplete = true;
    assert(Missing(s, r, poll, 1000, 86401000, 30000, false) == MissingAction::Invalidate);
    r = Reading{};  // production invalidates the record on that action
    auto reconnect = Report(-1);
    reconnect.outcome = BatteryOutcome::NoResponse;
    assert(Apply(r, reconnect, 90000000).state == State::Unknown);
    poll.inventoryComplete = false;
    poll.ignoredProducts.insert({s.vid, s.pid});
    assert(Missing(s, r, poll, 1000, 2000, 30000, false) == MissingAction::Invalidate);

    // Partial identity cannot attach a new result to a trusted receiver record.
    r = Reading{};
    s = Report(73);
    Apply(r, s, 1500);
    auto unidentified = s;
    unidentified.cacheIdentity.clear();
    unidentified.transportId.clear();
    unidentified.percent = 45;
    assert(!CanApply(unidentified, r));
    assert(!Observe(r, unidentified, 2500).sample && r.percent == 73);
    unidentified.outcome = BatteryOutcome::NoResponse;
    unidentified.percent = -1;
    assert(Resolve(unidentified, r, 2500, 30000, true).percent == -1);
    auto modelLookupFailed = s;
    modelLookupFailed.rawReportPolicy = false;
    modelLookupFailed.cacheIdentity.clear();
    modelLookupFailed.percent = 45;
    assert(!CanApply(modelLookupFailed, r));  // same key may not silently lose its opt-in binding

    // Joined Bluetooth and receiver connections share a display key. A real sample
    // can take over, but an unanswered query cannot inherit the other transport's value.
    auto joined = modelLookupFailed;
    joined.joinedFrom = L"bluetooth:paired";
    joined.outcome = BatteryOutcome::Unspecified;
    joined.reportTick = 0;
    joined.reportUtc.clear();
    joined.percent = -1;
    auto switched = r;
    assert(!CanApply(joined, switched));
    joined.percent = 44;
    assert(CanApply(joined, switched) && Observe(switched, joined, 3000).sample);
    assert(switched.percent == 44 && switched.identity.empty() && switched.tick == 3000);
    assert(Observe(switched, s, 4000).sample && switched.percent == 73);
    assert(switched.transport == s.transportId && switched.sourceKey == s.key);

    // The cache belongs to one source, but alerts and charge tracking belong
    // to the shared device. Exercise both directions of a joined handover.
    {
        Reading shared;
        alerts::LowLatch latch;
        charge::Tracker session;
        auto receive = [&](const DeviceStatus& report, std::uint64_t now) {
            const auto update = Observe(shared, report, now);
            assert(CanMeasure(report, shared, update, now, 30000));
            if (update.resetTracking) {
                latch = {};
                session = {};
            }
            charge::Observe(session, report.charging, report.percent, now / 1000);
            return alerts::EvaluateLow(report, 20, latch);
        };
        auto radio = Report(15);
        auto bluetooth = joined;
        bluetooth.percent = 15;
        assert(receive(radio, 1000) == alerts::LowAlert::Low);
        assert(receive(bluetooth, 2000) == alerts::LowAlert::None);
        radio.reportTick = 3000;
        assert(receive(radio, 3000) == alerts::LowAlert::None && latch.low);
        radio.charging = bluetooth.charging = true;
        radio.reportTick = 4000;
        assert(receive(radio, 4000) == alerts::LowAlert::None && !latch.low);
        bluetooth.percent = 16;
        assert(receive(bluetooth, 5000) == alerts::LowAlert::None);
        radio.percent = 17;
        radio.reportTick = 6000;
        assert(receive(radio, 6000) == alerts::LowAlert::None);
        assert(session.startTime == 4 && session.startPercent == 15 && session.lastPercent == 17);
    }

    // First raw binding must discard an unbound legacy estimate, but normal
    // startup must not reset existing persisted charge tracking as a replacement.
    Reading startup;
    auto startupReport = Report(0);
    auto initial = Observe(startup, startupReport, 1500);
    assert(initial.sample && !initial.resetTracking && startup.percent == 0);
    for (const int legacyPercent : {0, 5, 100}) {
        Reading legacyReading;
        auto legacy = Report(legacyPercent);
        legacy.rawReportPolicy = false;
        legacy.cacheIdentity.clear();
        legacy.outcome = BatteryOutcome::Unspecified;
        assert(Observe(legacyReading, legacy, 1500).sample);
        assert(legacyReading.identity.empty() && legacyReading.percent == legacyPercent);
        auto unavailable = Report(-1);
        unavailable.outcome = BatteryOutcome::NoResponse;
        const auto firstBinding = Observe(legacyReading, unavailable, 2500);
        assert(firstBinding.resetTracking && !firstBinding.sample);
        assert(legacyReading.percent == -1 && !legacyReading.tick && legacyReading.utc.empty());
        assert(Resolve(unavailable, legacyReading, 2500, 30000, true).state == State::Unknown);
        const auto recovered = Observe(legacyReading, startupReport, 3000);
        assert(recovered.sample && !recovered.resetTracking && legacyReading.percent == 0);
    }

    // Same public key/name does not transfer readings to another receiver, slot or cable.
    for (const auto identity : {L"flow2|receiver-b", L"logi:unit:b|slot:2", L"cable:a"}) {
        auto replacement = Report(-1);
        replacement.cacheIdentity = identity;
        replacement.transportId = identity;
        replacement.outcome = BatteryOutcome::NoResponse;
        const auto changed = Observe(r, replacement, 3500);
        assert(changed.resetTracking && !changed.sample && r.percent == -1 && !r.tick);
        assert(Resolve(replacement, r, 3500, 30000, true).state == State::Unknown);
    }

    // Older posted results cannot resurrect a binding after confirmed removal.
    // Logitech unit replacement changes its public key. Slot evidence must
    // invalidate the old key even while the physical receiver stays present.
    auto oldUnit = Report(73);
    oldUnit.key = L"logi:unit-a";
    oldUnit.transportSlot = 1;
    oldUnit.logicalIdentity = L"unit-a";
    oldUnit.cacheIdentity = L"logi:unit-a|receiver-a|slot:1";
    Reading oldReading;
    Apply(oldReading, oldUnit, 1500);
    auto newUnit = oldUnit;
    newUnit.key = L"logi:unit-b";
    newUnit.logicalIdentity = L"unit-b";
    newUnit.cacheIdentity = L"logi:unit-b|receiver-a|slot:1";
    newUnit.percent = 45;
    poll.ignoredProducts.clear();
    poll.presentTransports.insert(oldUnit.transportId);
    poll.devices = {newUnit};
    assert(Missing(oldUnit, oldReading, poll, 1000, 2000, 30000, false) == MissingAction::Invalidate);
    poll.devices.front().rawReportPolicy = false;  // positive different unit, another model
    assert(Superseded(oldReading, poll));
    newUnit.transportSlot = 2;
    poll.devices = {newUnit};
    assert(!Superseded(oldReading, poll));
    newUnit.transportSlot = 1;
    newUnit.logicalIdentity.clear();  // failed unit lookup is not replacement evidence
    poll.devices = {newUnit};
    assert(!Superseded(oldReading, poll));
    assert(AmbiguousSlot(newUnit, oldReading));
    newUnit.transportSlot = 2;
    assert(!AmbiguousSlot(newUnit, oldReading));

    // A retry triggered by another device cannot present a stale charged flag,
    // resurrect a removed receiver, or drop the only confirmed reading.
    DevicePollSnapshot first, retry;
    auto active = Report(100);
    active.chargeKnown = active.charging = true;
    active.batteryBand = BatteryBand::Normal;
    first.devices = {active};
    Reading power;
    auto charging = Apply(power, active, 1200);
    assert(charging.live && charging.charging && !charging.full);
    retry.inventoryComplete = true;
    MergeRetry(retry, first);
    assert(retry.devices.empty() && retry.priorReports.empty());
    retry.presentTransports.insert(active.transportId);
    retry.transportOutcomes[active.transportId] = BatteryOutcome::NoResponse;
    MergeRetry(retry, first);
    assert(retry.devices.size() == 1 && retry.priorReports.size() == 1);
    Reading fromRetry;
    Apply(fromRetry, retry.priorReports.at(active.cacheIdentity), 1400);
    const auto saved = Apply(fromRetry, retry.devices[0], 1500);
    assert(saved.percent == 100 && !saved.live && !saved.asleep && !saved.charging && !saved.full);
    assert(saved.reason == Reason::NoResponse && saved.readingTick == 1000 && saved.dim);
    active.batteries.push_back({L"Test", 100, true});
    const auto display = ForDashboard(active, saved);
    assert(display.percent == -1 && !display.charging && !display.full && display.batteries.empty());
    assert(ForDashboard(active, charging).charging && ForDashboard(active, charging).percent == 100);
    active.percent = 99;
    active.charging = false;
    active.full = true;
    active.reportTick = 2000;
    auto complete = Apply(fromRetry, active, 2100);
    assert(complete.live && !complete.charging && complete.full && complete.percent == 99);

    // Only newly observed current evidence may drive measurement effects. Repeated
    // UI resolution never changes the cache or re-arms an existing low alert.
    r = Reading{};
    s = Report(10);
    bool warned = false;
    auto observation = Observe(r, s, 1500);
    assert(CanMeasure(s, r, observation, 1500, 30000));
    assert(alerts::ShouldNotify(s, 15, warned));
    auto missing = s;
    missing.percent = -1;
    missing.outcome = BatteryOutcome::NoResponse;
    assert(!CanMeasure(missing, r, Observe(r, missing, 2000), 2000, 30000) && warned);
    for (std::uint64_t now : {2500, 61000, 181000, 10000000}) {
        assert(Resolve(missing, r, now, 30000, true).percent == 10);
        assert(r.tick == 1000 && warned);
    }
    s.reportTick = 10001000;
    Apply(r, s, 10002000);
    assert(!alerts::ShouldNotify(s, 15, warned) && warned);
    s.charging = true;
    charge::Tracker tracker;
    charge::Observe(tracker, true, s.percent, s.reportSeconds);
    const auto before = tracker;
    assert(!Observe(r, missing, 10003000).sample);
    assert(tracker.startTime == before.startTime && tracker.lastPercent == before.lastPercent);

    // The exact smoothing implementation called by the app cannot overwrite raw
    // reports; unopted G502 X retains its existing workaround and expiry.
    ChargeSmoother smoothing;
    auto legacy = Report(72);
    legacy.rawReportPolicy = false;
    legacy.name = L"Logitech G502 X";
    smoothing.Apply(legacy, 1000);
    legacy.percent = 45;
    legacy.charging = true;
    smoothing.Apply(legacy, 2000);
    assert(legacy.percent == 72);
    auto raw = legacy;
    raw.rawReportPolicy = true;
    raw.percent = 45;
    raw.reportTick = 2000;
    smoothing.Apply(raw, 3000);
    Reading rawReading;
    assert(Apply(rawReading, raw, 3000).percent == 45 && rawReading.percent == 45);
    legacy.percent = 45;
    smoothing.Apply(legacy, 12ull * 60 * 60 * 1000 + 1001);
    assert(legacy.percent == 45);

    // The existing opt-in for showing the last reading offline still applies.
    s.connected = false;
    auto offline = Resolve(s, r, 10002000, 30000, false);
    assert(offline.state == State::Disconnected && offline.percent == -1 && offline.dim && !offline.live);
    s.showLastBatteryOffline = true;
    auto keptOffline = Resolve(s, r, 10002000, 30000, false);
    assert(keptOffline.percent == 10 && !keptOffline.live && !keptOffline.charging);
    assert(Reading{}.percent == -1);  // session restart never loads a historical measurement
    // Hiding is independent from dimming and is shared by tray, widget and export.
    View historical;
    historical.state = State::LastKnown;
    historical.percent = 73;
    for (bool dim : {false, true}) {
        historical.dim = dim;
        assert(Hidden(historical, DeviceKind::Keyboard, true, false, false, true, false));
        assert(!Hidden(historical, DeviceKind::Keyboard, true, false, false, false, false));
        assert(!Hidden(historical, DeviceKind::Mouse, true, false, false, true, true));
        assert(Hidden(historical, DeviceKind::Mouse, true, true, false, true, true));
        assert(Hidden(historical, DeviceKind::Mouse, true, false, false, true, false));
    }
    View unknownSleep;
    unknownSleep.asleep = true;
    assert(Hidden(unknownSleep, DeviceKind::Keyboard, false, false, false, true, false));
    assert(!Hidden(offline, DeviceKind::Keyboard, true, false, true, true, false));
    assert(Hidden(offline, DeviceKind::Keyboard, true, true, true, true, false));
    {   // Devices that did not opt in keep their one-poll debounce and are not hidden by age alone.
        DeviceStatus d;
        d.key = L"plain";
        d.percent = 55;
        d.charging = true;
        Reading plain;
        auto hidden = [&](std::uint64_t now) {
            return Hidden(Resolve(d, plain, now, 60000, true), DeviceKind::Mouse, true, false, false, true, false);
        };
        assert(Apply(plain, d, 1000).live);
        const auto idle = Resolve(d, plain, 241000, 60000, true);
        assert(idle.live && idle.charging && !idle.dim && !hidden(241000));
        assert(Resolve(d, plain, 86401000, 60000, true).reason == Reason::ReadingAged && !hidden(86401000));
        d.percent = -1;
        d.asleep = true;  // second missed poll
        const auto asleep = Resolve(d, plain, 121000, 60000, true);
        assert(asleep.asleep && asleep.percent == 55 && asleep.dim && !asleep.charging && hidden(121000));
        // A joined connection may take over without a level and without losing the last one.
        d.joinedFrom = L"other";
        assert(CanApply(d, plain) && !Observe(plain, d, 122000).resetTracking && plain.percent == 55);
        assert(Resolve(d, plain, 122000, 60000, true).percent == 55);
    }
    {   // Charging without a level still shows as charging.
        DeviceStatus d;
        d.key = L"pad";
        d.charging = true;
        Reading none;
        const auto v = Apply(none, d, 1000);
        assert(v.charging && !v.live && v.percent == -1 && v.reason == Reason::Unavailable);
        assert(ForDashboard(d, v).charging);
    }
    {   // The same unit moving from its receiver to Bluetooth keeps its reading and its alerts.
        auto unit = Report(15);
        unit.logicalIdentity = L"AB";
        Reading moved;
        Apply(moved, unit, 1500);
        unit.transportId = L"container:bluetooth";
        unit.cacheIdentity = L"logi:unit:AB|container:bluetooth|slot:255";
        unit.percent = -1;
        unit.outcome = BatteryOutcome::NoResponse;
        assert(!Observe(moved, unit, 2500).resetTracking && moved.percent == 15);
        assert(moved.transport == unit.transportId && Resolve(unit, moved, 2500, 30000, true).percent == 15);
        unit.logicalIdentity = L"CD";
        unit.cacheIdentity = L"logi:unit:CD|container:bluetooth|slot:255";
        assert(Observe(moved, unit, 3500).resetTracking && moved.percent == -1);
    }
    std::puts("Battery state production policy tests passed");
}
