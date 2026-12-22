#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {

using Frame = std::vector<BYTE>;
std::vector<Frame> pending;
std::vector<std::vector<BYTE>> writes;
bool openOk = true, writeOk = true;
int opens = 0, reads = 0, flushes = 0;

BYTE Checksum(const std::vector<BYTE>& r, size_t from, size_t count) {
    unsigned sum = 0;
    for (size_t i = 0; i < count; ++i) sum += r[from + i];
    return (BYTE)((85 - (sum & 0xFF) - 8) & 0xFF);
}

// Command/reply builder matching the captured Pwnage Symm 3 frames.
std::vector<BYTE> Packet(BYTE cmd, BYTE error, BYTE addr, BYTE len, BYTE value, BYTE charging) {
    std::vector<BYTE> r(17, 0);
    r[0] = 0x08;
    r[1] = cmd;
    r[2] = error;
    r[4] = addr;
    r[5] = len;
    r[6] = value;
    r[7] = charging;
    r[8] = 0x0E;
    r[9] = 0xCE;
    r[16] = Checksum(r, 1, 15);
    return r;
}

std::vector<BYTE> Reply(BYTE percent, BYTE charging) {
    return Packet(0x04, 0, 0, 2, percent, charging);
}

HidColl Collection() {
    HidColl c;
    c.vid = 0x3662;
    c.pid = 0x2012;
    c.iface = 1;
    c.caps.UsagePage = 0xFF02;
    c.caps.Usage = 0x0002;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 17;
    return c;
}

PollContext Poll(std::vector<std::vector<BYTE>> frames, HidColl c = Collection(), bool claimed = false) {
    pending = std::move(frames);
    writes.clear();
    opens = reads = flushes = 0;
    PollContext ctx;
    ctx.colls = {c};
    if (claimed) ctx.Claim(c.vid, c.pid);
    PollPwnage(ctx);
    return ctx;
}

}  // namespace

// Production driver linked against a simulated transport; no device access.
bool HidDev::Open(const HidColl& c) { c_ = c; ++opens; return openOk; }
void HidDev::Close() {}
void HidDev::Flush() { ++flushes; }
std::wstring HidProduct(const HidColl&) { return L"PUC Pro Symm 3 Wireless Mouse"; }
std::wstring Hex4(USHORT v) {
    wchar_t buf[8];
    swprintf(buf, 8, L"%04X", v);
    return buf;
}
int HidDev::Read(std::vector<BYTE>& r, int timeout) {
    assert(timeout > 0 && timeout <= 1000);
    ++reads;
    if (pending.empty()) return -1;
    r = pending.front();
    pending.erase(pending.begin());
    return static_cast<int>(r.size());
}
int HidDev::WriteAndRead(const std::vector<BYTE>& req, std::vector<BYTE>& r, int timeout, bool* written) {
    const std::vector<BYTE> expected = {0x08, 0x04, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x49};
    writes.push_back(req);
    assert(req == expected);  // only the fixed, read-only battery query is permitted
    if (written) *written = writeOk;
    if (!writeOk) return -1;
    return Read(r, timeout);
}

int main() {
    // Captured reply: 08 04 00 00 00 02 28 00 0E CE ... 43 -> 40%, not charging.
    const auto captured = Packet(0x04, 0, 0, 2, 0x28, 0);
    const std::vector<BYTE> capturedBytes = {0x08, 0x04, 0x00, 0x00, 0x00, 0x02, 0x28, 0x00, 0x0E,
                                             0xCE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x43};
    assert(captured == capturedBytes);
    auto ctx = Poll({captured});
    assert(ctx.out.size() == 1 && ctx.IsClaimed(0x3662, 0x2012));
    const DeviceStatus& s = ctx.out[0];
    assert(s.percent == 40 && !s.charging && !s.asleep && s.connected);
    assert(s.key == L"pwnage:2012" && s.name == L"PUC Pro Symm 3 Wireless Mouse");
    assert(s.kind == DeviceKind::Mouse && s.via == L"2.4 GHz receiver" && s.graceSec == 1800);
    assert(writes.size() == 1 && opens == 1 && flushes == 1);

    // Charging flag and boundary values.
    ctx = Poll({Reply(1, 1)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 1 && ctx.out[0].charging);
    ctx = Poll({Reply(0, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 0 && !ctx.out[0].charging);
    ctx = Poll({Reply(100, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 100 && !ctx.out[0].charging);

    // Non-battery reports (status, DPI and other commands) are ignored until the reply arrives.
    const std::vector<std::vector<BYTE>> noise = {
        {0x08, 0x03, 0x00, 0x00, 0x00, 0x01, 0x01, 0x35, 0x8B, 0xF0, 0, 0, 0, 0, 0, 0, 0x98},
        {0x08, 0x01, 0x00, 0x00, 0x00, 0x08, 0xE3, 0x6C, 0x0A, 0xDF, 0x0F, 0x04, 0x05, 0x00, 0x00, 0x00, 0xF4},
    };
    ctx = Poll({noise[0], noise[1], Packet(0x04, 0, 0, 2, 52, 0)});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 52 && !ctx.out[0].charging && reads == 3);

    // Malformed or unrelated replies never become percentages.
    for (const auto& frame : {
             std::vector<BYTE>{}, std::vector<BYTE>(16, 0), std::vector<BYTE>(18, 0),
             Packet(0x03, 0, 0, 2, 40, 0),                          // wrong command echo
             Packet(0x04, 1, 0, 2, 40, 0),                          // error flag set
             Packet(0x04, 0, 1, 2, 40, 0),                          // wrong address echo
             Packet(0x04, 0, 0, 1, 40, 0),                          // wrong payload length
             Packet(0x04, 0, 0, 3, 40, 0),                          // wrong payload length
             Packet(0x04, 0, 0, 2, 101, 0),                         // out of range percentage
             Packet(0x04, 0, 0, 2, 40, 2),                          // invalid charging flag
         }) {
        auto badFrame = frame;
        if (badFrame.size() == 17 && badFrame[0] == 0x08) badFrame[16] = Checksum(badFrame, 1, 15);
        ctx = Poll({badFrame});
        assert(ctx.out.empty() && opens == 1 && flushes == 1);
    }
    auto flipped = captured;
    flipped[16] ^= 1;
    ctx = Poll({flipped});
    assert(ctx.out.empty());
    auto id = captured;
    id[0] = 0x09;
    ctx = Poll({id});
    assert(ctx.out.empty());

    // Asleep / powered off: no reply (or only unrelated noise) reports nothing and keeps the old value.
    ctx = Poll({});
    assert(ctx.out.empty() && opens == 1 && writes.size() == 1);
    ctx = Poll(std::vector<std::vector<BYTE>>(100, noise[0]));
    assert(ctx.out.empty() && reads <= 33 && writes.size() == 1);

    // A reply arriving after some unrelated reports is still accepted.
    ctx = Poll({noise[0], noise[1], captured});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 40);

    // Only the dongle's 17/17-byte FF02:0002 collection on interface 1 is queried.
    for (int change = 0; change < 8; ++change) {
        auto c = Collection();
        if (change == 0) c.vid = 0x3663;
        if (change == 1) c.pid = 0x2011;  // wired Symm 3, untested
        if (change == 2) c.pid = 0x2010;
        if (change == 3) c.caps.UsagePage = 0xFF00;
        if (change == 4) c.caps.Usage = 0x0001;
        if (change == 5) c.caps.InputReportByteLength = 16;
        if (change == 6) c.caps.OutputReportByteLength = 16;
        if (change == 7) c.iface = 0;
        ctx = Poll({captured}, c);
        assert(ctx.out.empty() && opens == 0 && reads == 0 && writes.empty());
    }

    // Already claimed by another driver, or the device cannot be opened/written: never steal or fake a level.
    ctx = Poll({captured}, Collection(), true);
    assert(ctx.out.empty() && opens == 0);
    openOk = false;
    ctx = Poll({captured});
    assert(ctx.out.empty() && opens == 1 && reads == 0 && writes.empty());
    openOk = true;
    writeOk = false;
    ctx = Poll({captured});
    assert(ctx.out.empty() && writes.size() == 1 && reads == 0);
    writeOk = true;

    puts("Pwnage PUC Pro Symm 3 driver tests passed");
}
