// Replay G5M PRO Dual 8K receiver and USB replies through the production driver.
#include "../src/drivers/drivers.h"
#include "../src/drivers/hecate_g5m_pro.h"
#include "../src/alert_rules.h"
#include "../src/history_model.h"
#include "../src/reading_freshness.h"
#include "../src/refresh_policy.h"

#include <cassert>
#include <cstdio>
#include <deque>

namespace {
std::deque<std::vector<BYTE>> replies;
int opens = 0, writes = 0;
USHORT silentPid = 0;

HidColl Receiver() {
    HidColl c;
    c.vid = 0x35BB;
    c.pid = 0xD3F9;
    c.iface = 1;
    c.caps.UsagePage = 0xFFA0;
    c.caps.Usage = 2;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    return c;
}

PollContext Poll(const HidColl& c) {
    opens = writes = 0;
    PollContext ctx;
    ctx.colls.push_back(c);
    PollHecateG5mPro(ctx);
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; ++opens; return true; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    ++writes;
    assert(data == std::vector<BYTE>({ 0xA0, 0x02 }));  // HID backend pads to 64 bytes
    return true;
}
int HidDev::Read(std::vector<BYTE>& r, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 500);
    if (c_.pid == silentPid || replies.empty()) return -1;
    r = replies.front();
    replies.pop_front();
    return static_cast<int>(r.size());
}

int main() {
    auto other = Receiver();
    for (USHORT pid : { 0xD3FB, 0xA00B }) {
        other.pid = pid;
        assert(Poll(other).out.empty() && opens == 0);
    }
    other = Receiver();
    other.caps.UsagePage = 0xFF0B;
    assert(Poll(other).out.empty() && opens == 0);
    other = Receiver();
    other.caps.OutputReportByteLength = 128;
    assert(Poll(other).out.empty() && opens == 0);

    std::vector<BYTE> frame = {
        0xA1, 0x02, 0xFF, 0x02, 0x04, 0x04, 0x00, 0x02, 0x00, 0x02, 0x02, 0x11, 0x04, 0xBB, 0x35, 0xF8,
        0xD3, 0x02, 0x13, 0x06, 0, 0, 0, 0, 0, 0, 0x02, 0x25, 0x01, 0x51, 0x02, 0x26, 0x01, 0x01
    };
    frame.resize(64, 0);
    replies = { { 0xA1, 0x02 }, frame };
    auto ctx = Poll(Receiver());
    assert(ctx.IsClaimed(0x35BB, 0xD3F9) && ctx.out.size() == 1);
    const auto& s = ctx.out.front();
    assert(s.key == L"hecate:g5mpro:dual8k" && s.kind == DeviceKind::Mouse && s.via == L"2.4 GHz receiver");
    assert(s.connected && !s.asleep && s.percent == 81 && !s.charging);
    PollHecateG5mPro(ctx);
    assert(opens == 1 && writes == 1 && ctx.out.size() == 1);

    // While charging, the USB interface supplies a status code rather than a percentage.
    auto cable = Receiver();
    cable.pid = 0xD3F8;
    auto charging = frame;
    charging[29] = 0xBC;
    charging[33] = 3;
    replies = { charging };
    auto usb = Poll(cable);
    assert(usb.out.size() == 1 && usb.out[0].charging && !usb.out[0].asleep);
    assert(usb.out[0].percent < 0 && usb.out[0].levelText == L"charging");
    assert(usb.out[0].key == s.key && usb.out[0].via == L"USB cable");

    // Both interfaces enumerate. Prefer the cable even if the receiver was listed first.
    PollContext both;
    both.colls = { Receiver(), cable };
    replies = { charging };
    opens = writes = 0;
    PollHecateG5mPro(both);
    assert(both.out.size() == 1 && both.out[0].charging && both.out[0].key == s.key);
    assert(both.IsClaimed(0x35BB, 0xD3F8) && both.IsClaimed(0x35BB, 0xD3F9));
    assert(opens == 1 && writes == 1);

    // A stale USB interface must not prevent a valid receiver reading.
    PollContext transition;
    transition.colls = both.colls;
    silentPid = cable.pid;
    replies = { frame };
    PollHecateG5mPro(transition);
    silentPid = 0;
    assert(transition.out.size() == 1 && transition.out[0].key == s.key);
    assert(transition.out[0].via == s.via && !transition.out[0].charging && transition.out[0].percent == 81);

    replies = { charging };
    assert(Poll(Receiver()).out.front().asleep);
    for (int index : { 29, 30, 31, 32, 33 }) {
        replies = { charging };
        replies.front()[index] = 0xFF;
        auto bad = Poll(cable);
        assert(bad.out.size() == 1 && bad.out[0].asleep && !bad.out[0].charging && bad.out[0].percent < 0);
    }

    for (int level : { 0, 100 }) {
        frame[29] = static_cast<BYTE>(level);
        replies = { frame };
        auto result = Poll(Receiver());
        assert(result.out.size() == 1 && result.out[0].percent == level);
    }

    // Feed the real driver's output into the app's policies. Low levels are simulated.
    using namespace alerts;
    auto wireless = [&](BYTE level) {
        frame[29] = level;
        replies = { frame };
        auto result = Poll(Receiver());
        assert(result.out.size() == 1);
        return result.out.front();
    };
    LowLatch latch;
    assert(EvaluateLow(wireless(21), 20, latch) == LowAlert::None);
    assert(EvaluateLow(wireless(20), 20, latch) == LowAlert::Low);
    assert(EvaluateLow(wireless(20), 20, latch) == LowAlert::None);
    assert(EvaluateLow(Poll(Receiver()).out.front(), 20, latch) == LowAlert::None);  // timeout
    assert(EvaluateLow(wireless(19), 20, latch) == LowAlert::None);
    assert(EvaluateLow(wireless(10), 20, latch) == LowAlert::Critical);
    assert(EvaluateLow(wireless(5), 20, latch) == LowAlert::Emergency);

    const auto& plugged = usb.out.front();
    assert(EvaluateLow(plugged, 20, latch) == LowAlert::None);
    assert(!reading_freshness::Confirmed(plugged.percent, plugged.connected, plugged.asleep));
    bool notified = false;
    assert(!ShouldNotifyChargeLimit(plugged, 80, 79, notified));
    ChargedLatch charged;
    assert(!ShouldNotifyCharged(plugged, 99, charged));
    assert(EvaluateLow(wireless(19), 20, latch) == LowAlert::Low);

    std::map<std::wstring, int> overrides{ { s.key, 30 } };
    latch = {};
    assert(EvaluateLow(wireless(30), EffectiveThreshold(overrides, plugged.key), latch) == LowAlert::Low);
    overrides[s.key] = kDisabled;
    assert(EvaluateLow(wireless(1), EffectiveThreshold(overrides, plugged.key), latch) == LowAlert::None);

    battery_history::Store history;
    assert(history.Record({ s.key, 1795000000, s.percent, s.charging }));
    assert(!history.Record({ plugged.key, 1795000120, plugged.percent, plugged.charging }));
    auto unplugged = wireless(86);
    assert(history.Record({ unplugged.key, 1795001800, unplugged.percent, unplugged.charging }));
    assert(history.samples.size() == 2 && history.samples.back().key == s.key);

    // Captured USB transition: BC/03 -> 64/03. A wireless 64/01 is just a level.
    auto usbFull = charging;
    usbFull[29] = 0x64;
    replies = { usbFull };
    auto full = Poll(cable).out.front();
    assert(full.full && !full.charging && full.percent == 100 && !full.retryAfterMs);
    assert(ShouldNotifyCharged(full, plugged.percent, charged));
    assert(!ShouldNotifyCharged(full, 100, charged));

    auto pending = wireless(100);
    assert(pending.retryAfterMs == 2000 && pending.percent < 0 && !pending.full);
    assert(!history.Record({ pending.key, 1795001900, pending.percent, pending.charging }));
    std::vector<DeviceStatus> readings{ pending, DeviceStatus{} };
    readings.back().key = L"other";
    assert(refresh_policy::DeferUnconfirmed(readings, 60000) == 2000);
    assert(readings.size() == 1 && readings.front().key == L"other");
    auto settled = wireless(96);
    assert(settled.percent == 96 && !settled.retryAfterMs && !settled.full);
    assert(!ShouldNotifyCharged(settled, 100, charged));
    replies = { charging };
    auto again = Poll(cable).out.front();
    assert(!ShouldNotifyCharged(again, 96, charged));
    assert(wireless(99).percent == 99);
    auto hundred = wireless(100);
    assert(hundred.percent == 100 && !hundred.full && !hundred.charging);
    assert(!ShouldNotifyCharged(hundred, -1, charged));

    // A wake starts the same confirmation window. An early refresh cannot shorten it.
    auto asleep = Poll(Receiver()).out.front();
    assert(asleep.asleep && wireless(100).retryAfterMs == 2000);
    hecate::Dual8kReconnect reconnect;
    reconnect.Check(asleep, false, 1000);
    auto check = [&](uint64_t now) {
        auto sample = hundred;
        reconnect.Check(sample, false, now);
        return sample;
    };
    assert(check(2000).retryAfterMs == 2000);
    assert(check(2500).retryAfterMs == 1500);
    assert(check(3999).percent < 0);
    assert(check(4000).percent == 100);
    assert(check(4001).retryAfterMs == 0);

    for (int index : { 30, 31, 32, 33 }) {
        replies = { usbFull };
        replies.front()[index] = 0xFF;
        auto bad = Poll(cable).out.front();
        assert(bad.asleep && bad.percent < 0 && !bad.full);
    }

    // A missing, truncated or malformed reply must not replace the last good reading.
    auto expectAsleep = [] {
        auto result = Poll(Receiver());
        assert(result.out.size() == 1 && result.out[0].asleep && result.out[0].percent < 0);
    };
    replies.clear();
    expectAsleep();
    replies = { frame };
    replies.front().resize(30);
    expectAsleep();
    for (int index : { 0, 1, 26, 27, 28, 29 }) {
        replies = { frame };
        replies.front()[index] = 0xFF;
        expectAsleep();
    }
    std::puts("HECATE G5M PRO Dual 8K receiver tests passed");
}
