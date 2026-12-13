// Simulated Bloody R72 / R73 / R76 / R77 receivers and wired mice exercising PollBloody end to end:
// shared receiver model identification, sleeping/off mouse, silent receiver, wired USB cable mode,
// cable + receiver deduplication, dock charging (0x58 after 0x56), unknown sentinel (0xFF),
// unknown model ID fallback, strict matching, and missing/incomplete notify handling.
#include "../src/drivers/drivers.h"
#include "../src/drivers/bloody_protocol.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <deque>
#include <map>
#include <vector>

namespace {

struct FakeDevice {
    bool answersFirmware = true;
    std::vector<BYTE> firmwareReply;               // FF02 reply after 0x00 report ID stripped
    std::deque<std::vector<BYTE>> preNotifyQueue;  // stale FF01 reports queued before flush
    std::vector<std::vector<BYTE>> notifyBurst;    // FF01 reports emitted on NotifyReadyFeature
    bool failNotifyOpen = false;
    bool notifyFlushedBeforeTrigger = false;
    bool notifyTriggered = false;
    std::deque<std::vector<BYTE>> cmdReadable;
    std::deque<std::vector<BYTE>> notifyReadable;
};

std::map<USHORT, FakeDevice> fakes;
int opens = 0;
int featureWrites = 0;

HidColl CmdColl(USHORT vid, USHORT pid, USHORT page = Bloody::kCmdPage, USHORT usage = Bloody::kCmdUsage,
                USHORT feat = Bloody::kCmdFeatLen, USHORT inLen = Bloody::kCmdInLen) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = 2;
    c.path = L"test-cmd";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = inLen;
    c.caps.FeatureReportByteLength = feat;
    return c;
}

HidColl NotifyColl(USHORT vid, USHORT pid, USHORT page = Bloody::kNotifyPage, USHORT usage = Bloody::kNotifyUsage,
                   USHORT inLen = Bloody::kNotifyInLen) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = 1;
    c.path = L"test-notify";
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = inLen;
    return c;
}

std::vector<BYTE> FwReply(BYTE modelId, BYTE rfConnected) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x80;
    r[1] = 0x01;
    r[2] = 0x07;
    r[3] = 0x00;
    r[4] = modelId;
    r[5] = rfConnected;
    return r;
}

std::vector<BYTE> NotifyPkt(BYTE b1, BYTE b2 = 0, BYTE b3 = 0) {
    return { 0x06, b1, b2, b3, 0x00, 0x00, 0x00, 0x00 };
}

std::vector<BYTE> EndBurstPkt() {
    return { 0x06, 0x55, 0xBB, 0x66, 0xCC, 0x77, 0xDD, 0x88 };
}

void Reset() {
    fakes.clear();
    opens = 0;
    featureWrites = 0;
}

}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    c_ = c;
    assert(fakes.count(c.pid));
    FakeDevice& f = fakes.at(c.pid);
    if (c.page() == Bloody::kNotifyPage) {
        if (f.failNotifyOpen) return false;
        f.notifyReadable = f.preNotifyQueue;
    }
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    return true;
}

bool HidDev::OpenReadOnly(const HidColl& c) {
    return Open(c);
}

void HidDev::Close() {
    h_ = INVALID_HANDLE_VALUE;
}

void HidDev::Flush() {
    FakeDevice& f = fakes.at(c_.pid);
    if (c_.page() == Bloody::kNotifyPage) {
        f.notifyReadable.clear();
        if (!f.notifyTriggered) f.notifyFlushedBeforeTrigger = true;
    } else if (c_.page() == Bloody::kCmdPage) {
        f.cmdReadable.clear();
    }
}

bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    FakeDevice& f = fakes.at(c_.pid);
    ++featureWrites;
    assert(c_.page() == Bloody::kCmdPage);
    if (data == Bloody::FirmwareVersionFeature()) {
        if (f.answersFirmware && !f.firmwareReply.empty()) {
            f.cmdReadable.push_back(f.firmwareReply);
        }
        return true;
    }
    if (data == Bloody::NotifyReadyFeature()) {
        f.notifyTriggered = true;
        for (const auto& pkt : f.notifyBurst) {
            f.notifyReadable.push_back(pkt);
        }
        return true;
    }
    // Only the two read-only queries may ever be sent.
    assert(false && "Unexpected feature report sent by PollBloody");
    return false;
}

int HidDev::Read(std::vector<BYTE>& buf, int timeoutMs) {
    FakeDevice& f = fakes.at(c_.pid);
    auto& q = (c_.page() == Bloody::kNotifyPage) ? f.notifyReadable : f.cmdReadable;
    if (q.empty()) {
        Sleep((DWORD)std::min(timeoutMs, 20));
        return -1;
    }
    buf = q.front();
    q.pop_front();
    return (int)buf.size();
}

std::wstring Hex4(USHORT v) {
    wchar_t b[8];
    swprintf(b, 8, L"%04X", v);
    return b;
}

int main() {
    // 1. Bloody R72 Ultra on shared receiver 1956:3031 (live-captured sequence with stale report flushed).
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x01, 0x01);
        f.preNotifyQueue.push_back(NotifyPkt(0x56, 99, 1));  // stale reading must be flushed before trigger
        f.notifyBurst = {
            NotifyPkt(0x56, 35, 0),
            NotifyPkt(0x87, 0),
            NotifyPkt(0x81, 0),
            NotifyPkt(0x58, 0),
            EndBurstPkt(),
        };
        fakes[0x3031] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031) };
        PollBloody(ctx);
        assert(ctx.out.size() == 1);
        assert(ctx.out[0].key == L"bloody:3065");
        assert(ctx.out[0].name == L"Bloody R72 Ultra");
        assert(ctx.out[0].via == L"2.4 GHz receiver");
        assert(ctx.out[0].kind == DeviceKind::Mouse);
        assert(ctx.out[0].percent == 35 && !ctx.out[0].charging);
        assert(ctx.out[0].graceSec == 1800 && ctx.out[0].vid == 0x1956);
        assert(ctx.IsClaimed(0x1956, 0x3031));
        assert(fakes[0x3031].notifyFlushedBeforeTrigger);
    }

    // 2. Receiver answers 0x80 with rfConnected == 0 (mouse asleep / off): claimed, no entry, no notify sent.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x01, 0x00);
        fakes[0x3031] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031) };
        ULONGLONG t0 = GetTickCount64();
        PollBloody(ctx);
        assert(GetTickCount64() - t0 < 1500);
        assert(ctx.out.empty() && ctx.IsClaimed(0x1956, 0x3031));
        assert(!fakes[0x3031].notifyTriggered);
    }

    // 3. Silent receiver (no 0x80 reply): not reported, not claimed, bounded wait.
    Reset();
    {
        FakeDevice f;
        f.answersFirmware = false;
        fakes[0x3031] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031) };
        ULONGLONG t0 = GetTickCount64();
        PollBloody(ctx);
        assert(GetTickCount64() - t0 < 1500);
        assert(ctx.out.empty() && !ctx.IsClaimed(0x1956, 0x3031));
    }

    // 4. Wired USB cable (1956:3065) charging: works even if 0x80 rfConnected bit is 0.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x01, 0x00);
        f.notifyBurst = {
            NotifyPkt(0x56, 48, 1),
            NotifyPkt(0x58, 0),
            EndBurstPkt(),
        };
        fakes[0x3065] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3065), CmdColl(0x1956, 0x3065) };
        PollBloody(ctx);
        assert(ctx.out.size() == 1);
        assert(ctx.out[0].key == L"bloody:3065");
        assert(ctx.out[0].name == L"Bloody R72 Ultra");
        assert(ctx.out[0].via == L"USB cable");
        assert(ctx.out[0].percent == 48 && ctx.out[0].charging);
        assert(ctx.IsClaimed(0x1956, 0x3065));
    }

    // 5. Cable (3065) + receiver (3031) plugged in at once: single entry preferring cable charging state.
    Reset();
    {
        FakeDevice dongle;
        dongle.firmwareReply = FwReply(0x01, 0x01);
        dongle.notifyBurst = { NotifyPkt(0x56, 48, 0), NotifyPkt(0x58, 0), EndBurstPkt() };
        fakes[0x3031] = dongle;

        FakeDevice cable;
        cable.firmwareReply = FwReply(0x01, 0x00);
        cable.notifyBurst = { NotifyPkt(0x56, 48, 1), NotifyPkt(0x58, 0), EndBurstPkt() };
        fakes[0x3065] = cable;

        PollContext ctx;
        // Put receiver collections BEFORE cable collections to prove order-independence.
        ctx.colls = {
            NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031),
            NotifyColl(0x1956, 0x3065), CmdColl(0x1956, 0x3065),
        };
        PollBloody(ctx);
        assert(ctx.out.size() == 1);
        assert(ctx.out[0].key == L"bloody:3065");
        assert(ctx.out[0].via == L"USB cable" && ctx.out[0].charging && ctx.out[0].percent == 48);
        assert(ctx.IsClaimed(0x1956, 0x3031) && ctx.IsClaimed(0x1956, 0x3065));
    }

    // 6. Dock charging: 0x58 active arrives AFTER 0x56 (discharging byte) and BEFORE 0x55 0xBB.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x0B, 0x01);  // Bloody R72 Ultra Duo
        f.notifyBurst = {
            NotifyPkt(0x56, 80, 0),
            NotifyPkt(0x87, 0),
            NotifyPkt(0x58, 1),  // docked!
            EndBurstPkt(),
        };
        fakes[0x3064] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3064), CmdColl(0x1956, 0x3064) };
        PollBloody(ctx);
        assert(ctx.out.size() == 1);
        assert(ctx.out[0].key == L"bloody:3046");
        assert(ctx.out[0].name == L"Bloody R72 Ultra Duo");
        assert(ctx.out[0].percent == 80 && ctx.out[0].charging);
    }

    // 7. Unknown battery sentinel (0xFF) in 0x56: no entry emitted, receiver still claimed.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x02, 0x01);
        f.notifyBurst = { NotifyPkt(0x56, 0xFF, 0), EndBurstPkt() };
        fakes[0x3031] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031) };
        PollBloody(ctx);
        assert(ctx.out.empty() && ctx.IsClaimed(0x1956, 0x3031));
    }

    // 8. Unknown model ID on a known receiver: graceful fallback name and receiver-based key.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x77, 0x01);
        f.notifyBurst = { NotifyPkt(0x56, 60, 0), EndBurstPkt() };
        fakes[0x3088] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3088), CmdColl(0x1956, 0x3088) };
        PollBloody(ctx);
        assert(ctx.out.size() == 1);
        assert(ctx.out[0].key == L"bloody:3088");
        assert(ctx.out[0].name == L"Bloody Wireless Mouse");
        assert(ctx.out[0].percent == 60 && !ctx.out[0].charging);
    }

    // 9. Strict matching: R36 PIDs, wrong VID, wrong usage page / lengths are never opened.
    Reset();
    {
        PollContext ctx;
        ctx.colls = {
            NotifyColl(0x1956, 0x3001), CmdColl(0x1956, 0x3001),  // R36 Ultra dongle
            NotifyColl(0x1956, 0x3002), CmdColl(0x1956, 0x3002),  // R36 Ultra wired
            NotifyColl(0x1956, 0x3003), CmdColl(0x1956, 0x3003),  // R36 Pro dongle
            NotifyColl(0x1956, 0x3004), CmdColl(0x1956, 0x3004),  // R36 Pro wired
            NotifyColl(0x09DA, 0x3031), CmdColl(0x09DA, 0x3031),  // wrong VID
            NotifyColl(0x1956, 0x3031, 0xFF00, 1, 8),             // wrong notify page
            CmdColl(0x1956, 0x3031, 0xFF00, 1, 9, 65),            // wrong cmd page
            CmdColl(0x1956, 0x3031, 0xFF02, 1, 17, 65),           // wrong featLen
        };
        PollBloody(ctx);
        assert(opens == 0 && featureWrites == 0 && ctx.out.empty() && ctx.claimed.empty());
    }

    // 10. Missing FF01 collection or burst without 0x55 0xBB sentinel: exits cleanly within deadline.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x01, 0x01);
        f.notifyBurst = { NotifyPkt(0x56, 42, 0) };  // no 0x55 0xBB terminator
        fakes[0x3031] = f;
        PollContext ctx;
        // First: FF01 missing -> never opens FF02.
        ctx.colls = { CmdColl(0x1956, 0x3031) };
        PollBloody(ctx);
        assert(opens == 0 && ctx.out.empty());

        // Second: FF01 present, no 0x55 0xBB -> returns battery cleanly after single deadline.
        ctx.colls = { NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031) };
        ULONGLONG t0 = GetTickCount64();
        PollBloody(ctx);
        assert(GetTickCount64() - t0 < 1500);
        assert(ctx.out.size() == 1 && ctx.out[0].percent == 42);
    }

    // 11. Leading 0x55 0xBB keepalive before 0x56 (observed live on 1956:3031) must not abort before battery arrives.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x01, 0x01);
        f.notifyBurst = {
            EndBurstPkt(),
            NotifyPkt(0x56, 60, 0),
            NotifyPkt(0x58, 0),
            EndBurstPkt(),
        };
        fakes[0x3031] = f;
        PollContext ctx;
        ctx.colls = { NotifyColl(0x1956, 0x3031), CmdColl(0x1956, 0x3031) };
        PollBloody(ctx);
        assert(ctx.out.size() == 1 && ctx.out[0].percent == 60 && !ctx.out[0].charging);
    }

    // 12. Linux hidraw descriptor layout: unnumbered FF02:0001 reports inLen == 64 instead of Windows' 65.
    Reset();
    {
        FakeDevice f;
        f.firmwareReply = FwReply(0x01, 0x01);
        f.notifyBurst = { NotifyPkt(0x56, 75, 0), NotifyPkt(0x58, 0), EndBurstPkt() };
        fakes[0x3031] = f;
        PollContext ctx;
        ctx.colls = {
            NotifyColl(0x1956, 0x3031),
            CmdColl(0x1956, 0x3031, Bloody::kCmdPage, Bloody::kCmdUsage, Bloody::kCmdFeatLen, 64),
        };
        PollBloody(ctx);
        assert(ctx.out.size() == 1 && ctx.out[0].name == L"Bloody R72 Ultra" && ctx.out[0].percent == 75);
    }

    std::puts("Bloody driver tests passed (receiver, sleep, silent, cable, dedup, dock, sentinel, fallback, strict, timeout)");
    return 0;
}
