#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> replies;
std::vector<std::vector<BYTE>> writes;
int opens = 0;
bool openOk = true, writeOk = true;
HidColl Collection() {
    HidColl c;
    c.vid = 0x19F5; c.pid = 0xA011; c.iface = 1;
    c.caps.UsagePage = 1; c.caps.Usage = 0;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 65;
    return c;
}
std::vector<BYTE> Reply(BYTE battery) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0xAA; r[1] = 5; r[4] = 1; r[5] = 0x20; r[8] = battery;
    r[3] = (BYTE)(1 + 0x20 + battery);
    return r;
}
// 2.4 GHz dongle 19F5:8F01: config read 55 05 00 76 36 40, battery at reply byte 40.
HidColl DongleCollection() {
    HidColl c = Collection();
    c.pid = 0x8F01;
    return c;
}
std::vector<BYTE> DongleReply(BYTE battery) {
    // Real reply captured from the keyboard, with the battery byte replaced and the checksum redone.
    const BYTE real[] = {
        0xaa, 0x05, 0x00, 0x58, 0x36, 0x40, 0x00, 0x00, 0x50, 0x04, 0xaa, 0xbb, 0x01, 0x85, 0x00, 0x04,
        0x0e, 0x64, 0x04, 0x00, 0x00, 0x00, 0xff, 0x1f, 0x00, 0xbb, 0x00, 0x00, 0x80, 0x00, 0xff, 0xd0,
        0x05, 0x64, 0x04, 0x00, 0x00, 0xff, 0x1f, 0x00, 0x64, 0x00, 0x00, 0x00, 0x00, 0x01, 0x3c, 0x00,
        0x05, 0x1f, 0x01, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x00 };
    std::vector<BYTE> r(real, real + sizeof(real));
    r[40] = battery;
    unsigned sum = 0;
    for (size_t i = 4; i < r.size(); ++i) sum += r[i];
    r[3] = (BYTE)sum;
    return r;
}
PollContext PollDongle(std::vector<std::vector<BYTE>> input, HidColl c = DongleCollection()) {
    replies = std::move(input); writes.clear(); opens = 0;
    PollContext ctx; ctx.colls = { c }; PollNuphy(ctx); return ctx;
}
PollContext Poll(std::vector<std::vector<BYTE>> input, HidColl c = Collection()) {
    replies = std::move(input); writes.clear(); opens = 0;
    PollContext ctx; ctx.colls = { c }; PollNuphy(ctx); return ctx;
}
}
bool HidDev::Open(const HidColl&) { ++opens; return openOk; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& r, int timeout) {
    assert(timeout == 400); writes.push_back(r); return writeOk;
}
int HidDev::Read(std::vector<BYTE>& r, int timeout) {
    assert(timeout > 0 && timeout <= 400);
    if (replies.empty()) return -1;
    r = replies.front(); replies.erase(replies.begin()); return (int)r.size();
}
int main() {
    for (BYTE level : { 0, 10, 50, 100, 0xE4 }) {
        auto ctx = Poll({ Reply(level) });
        assert(ctx.out.size() == 1 && ctx.out[0].percent == (level & 0x7F));
        assert(ctx.out[0].charging == ((level & 0x80) != 0));
        assert(ctx.out[0].kind == DeviceKind::Keyboard && ctx.IsClaimed(0x19F5, 0xA011));
        assert(writes == std::vector<std::vector<BYTE>>({ { 0, 0x55, 5, 0, 0x21, 1, 0x20, 0, 0 } }));
    }
    // Do not accept echoes, other registers/modes, errors, damaged or short replies.
    for (int index : { 0, 1, 2, 3, 4, 5, 6, 7 }) {
        auto bad = Reply(50); bad[index] ^= 1;
        assert(Poll({ bad }).out.empty());
        assert(Poll({ bad, Reply(50) }).out.size() == 1);
    }
    auto shortReply = Reply(50); shortReply.resize(8);
    assert(Poll({ shortReply }).out.empty());
    assert(Poll({ Reply(101) }).out.empty());
    assert(Poll({}).out.empty());
    for (int field = 0; field < 6; ++field) {
        auto c = Collection();
        if (field == 0) ++c.vid;
        if (field == 1) ++c.pid;
        if (field == 2) ++c.iface;
        if (field == 3) ++c.caps.Usage;
        if (field == 4) --c.caps.InputReportByteLength;
        if (field == 5) --c.caps.OutputReportByteLength;
        assert(Poll({ Reply(50) }, c).out.empty() && opens == 0);
    }
    openOk = false; assert(Poll({ Reply(50) }).out.empty() && writes.empty()); openOk = true;
    writeOk = false; assert(Poll({ Reply(50) }).out.empty()); writeOk = true;
    PollContext claimed; claimed.colls = { Collection() }; claimed.Claim(0x19F5, 0xA011);
    opens = 0; PollNuphy(claimed); assert(opens == 0);
    // 2.4 GHz dongle.
    {
        // The reply exactly as captured (battery byte 0x64 = 100, checksum 0x58).
        auto captured = DongleReply(0x64);
        assert(captured[3] == 0x58);
    }
    for (BYTE level : { 0, 63, 95, 100 }) {
        auto ctx = PollDongle({ DongleReply(level) });
        assert(ctx.out.size() == 1 && ctx.out[0].percent == level && !ctx.out[0].charging);
        assert(ctx.out[0].kind == DeviceKind::Keyboard && ctx.out[0].via == L"2.4 GHz receiver");
        assert(ctx.IsClaimed(0x19F5, 0x8F01));
        assert(writes == std::vector<std::vector<BYTE>>({ { 0, 0x55, 5, 0, 0x76, 0x36, 0x40, 0, 0 } }));
    }
    for (int index : { 0, 1, 2, 3, 4, 5, 6, 7 }) {
        auto bad = DongleReply(95); bad[index] ^= 1;
        assert(PollDongle({ bad }).out.empty());
        assert(PollDongle({ bad, DongleReply(95) }).out.size() == 1);
    }
    {
        auto corrupt = DongleReply(95); corrupt[41] ^= 1;        // checksum no longer matches
        assert(PollDongle({ corrupt }).out.empty());
        auto tooHigh = DongleReply(101);                          // not a percentage
        assert(PollDongle({ tooHigh }).out.empty());
        auto shortReply = DongleReply(95); shortReply.resize(8);
        assert(PollDongle({ shortReply }).out.empty());
        assert(PollDongle({}).out.empty());
        // Telemetry between the request and the answer is skipped.
        std::vector<BYTE> telemetry(64, 0); telemetry[0] = 0xA0; telemetry[1] = 0x10;
        assert(PollDongle({ telemetry, DongleReply(95) }).out.size() == 1);
    }
    for (int field = 0; field < 5; ++field) {
        auto c = DongleCollection();
        if (field == 0) ++c.vid;
        if (field == 1) ++c.pid;
        if (field == 2) ++c.caps.Usage;
        if (field == 3) --c.caps.InputReportByteLength;
        if (field == 4) --c.caps.OutputReportByteLength;
        assert(PollDongle({ DongleReply(95) }, c).out.empty() && opens == 0);
    }
    {
        PollContext claimed; claimed.colls = { DongleCollection() }; claimed.Claim(0x19F5, 0x8F01);
        opens = 0; PollNuphy(claimed); assert(opens == 0);
    }
    std::puts("nuphy_driver_test: ok");
}
