// Exercise the iKF 2.4 GHz model table with a simulated receiver.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <vector>

namespace {

std::vector<std::vector<BYTE>> queued;
std::vector<std::vector<BYTE>> writes;
bool answer = true;
BYTE replyPercent = 90;

std::vector<BYTE> Ack() {
    return { 0x03, 0x55, 0x80, 0x00, 0x05, 0x00, 0xFF, 0x00, 0x01, 0xFE, 0xAA, 0x00 };
}

std::vector<BYTE> BatteryReply(BYTE percent) {
    return { 0x03, 0x55, 0x80, 0x00, 0x08, 0x00, 0xFF, 0x00, 0x04, 0x0C, percent, 0x00, 0x00, 0xAA, 0x00 };
}

HidColl Receiver(USHORT pid, USHORT inLen = 64, USHORT outLen = 64) {
    HidColl c;
    c.path = L"ikf";
    c.vid = 0x38B1;
    c.pid = pid;
    c.iface = 4;
    c.caps.UsagePage = 0xFF00;
    c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = inLen;
    c.caps.OutputReportByteLength = outLen;
    return c;
}

}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; h_ = reinterpret_cast<HANDLE>(1); overlapped_ = true; return true; }
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() { queued.clear(); }
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    assert(data.size() == 64);
    assert(data[0] == 0x02 && data[1] == 0x55 && data[2] == 0x80);
    assert(data[6] == 0xFF && data[8] == 0x02 && data[9] == 0xFA && data[10] == 0x0C && data[11] == 0xAA);
    writes.push_back(data);
    if (answer) {
        queued.push_back(Ack());
        queued.push_back(BatteryReply(replyPercent));
    }
    return true;
}
int HidDev::Read(std::vector<BYTE>& buf, int) {
    if (queued.empty()) return -1;
    buf = queued.front();
    queued.erase(queued.begin());
    return (int)buf.size();
}

int main() {
    struct Expected { USHORT pid; const wchar_t* name; const wchar_t* key; };
    const Expected models[] = {
        { 0x3411, L"iKF-V11 Pro", L"ikf:38b1:3411" },
        { 0x3412, L"iKF-King G", L"ikf:38b1:3412" },
        { 0x3418, L"iKF-影刺 Pro", L"ikf:38b1:3418" },
        { 0x3419, L"iKF-V11 Pro 2.0", L"ikf:38b1:3419" },
        { 0x341A, L"iKF-V11 Turbo", L"ikf:38b1:341a" },
    };
    for (const Expected& e : models) {
        queued.clear();
        writes.clear();
        answer = true;
        replyPercent = 77;
        PollContext ctx;
        ctx.colls = { Receiver(e.pid) };
        PollIkf(ctx);
        assert(writes.size() == 1);
        assert(ctx.out.size() == 1);
        assert(ctx.out[0].name == e.name);
        assert(ctx.out[0].key == e.key);
        assert(ctx.out[0].kind == DeviceKind::Headset);
        assert(ctx.out[0].via == L"2.4 GHz receiver");
        assert(ctx.out[0].percent == 77 && !ctx.out[0].charging);
        assert(ctx.out[0].graceSec == 1800 && ctx.out[0].vid == 0x38B1);
        assert(ctx.IsClaimed(0x38B1, e.pid));
    }

    // Two matching receivers at once: one entry each, same battery query.
    queued.clear();
    writes.clear();
    replyPercent = 55;
    {
        PollContext ctx;
        ctx.colls = { Receiver(0x3411), Receiver(0x341A) };
        PollIkf(ctx);
        assert(ctx.out.size() == 2 && writes.size() == 2);
        assert(ctx.out[0].key == L"ikf:38b1:3411" && ctx.out[1].key == L"ikf:38b1:341a");
        assert(ctx.out[0].percent == 55 && ctx.out[1].percent == 55);
    }

    // A 38B1 product not in the table is left alone.
    queued.clear();
    writes.clear();
    {
        PollContext ctx;
        ctx.colls = { Receiver(0x341B), Receiver(0x3FC6) };
        PollIkf(ctx);
        assert(ctx.out.empty() && writes.empty() && !ctx.IsClaimed(0x38B1, 0x341B));
    }

    // Wrong report lengths are never queried.
    queued.clear();
    writes.clear();
    {
        PollContext ctx;
        ctx.colls = { Receiver(0x3411, 65, 65), Receiver(0x3411, 64, 0) };
        PollIkf(ctx);
        assert(ctx.out.empty() && writes.empty());
    }

    // Already claimed by another driver: no query.
    queued.clear();
    writes.clear();
    {
        PollContext ctx;
        ctx.colls = { Receiver(0x3411) };
        ctx.Claim(0x38B1, 0x3411);
        PollIkf(ctx);
        assert(ctx.out.empty() && writes.empty());
    }

    // No battery answer: one retry, then nothing is listed or claimed.
    queued.clear();
    writes.clear();
    answer = false;
    {
        PollContext ctx;
        ctx.colls = { Receiver(0x3412) };
        PollIkf(ctx);
        assert(ctx.out.empty() && writes.size() == 2 && !ctx.IsClaimed(0x38B1, 0x3412));
    }

    std::puts("ikf_driver_test: ok");
    return 0;
}
