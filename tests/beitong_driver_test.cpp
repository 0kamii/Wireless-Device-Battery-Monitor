// BEITONG receivers with a simulated HID transport; no hardware access.
#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<BYTE>> writes;
int answerAfter = 1;  // which request gets the reply; 0 = never
bool pending = false;
std::vector<BYTE> reply;

BYTE Enc(BYTE x) {
    static const BYTE s[16] = { 0x0, 0xA, 0x6, 0xF, 0x1, 0xC, 0x2, 0x9, 0xE, 0x3, 0x7, 0xD, 0x4, 0xB, 0x5, 0x8 };
    return (BYTE)(s[x >> 4] << 4 | ((x & 0x0F) ^ 0x08));
}
PollContext Poll(USHORT vid, USHORT pid, int after, const std::set<std::wstring>* seen = nullptr) {
    HidColl c;
    c.vid = vid; c.pid = pid;
    c.caps.UsagePage = 0x00FF; c.caps.Usage = 0x0003;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    writes.clear(); pending = false; answerAfter = after;
    PollContext ctx;
    ctx.colls = { c };
    ctx.seenBefore = seen;
    PollBeitong(ctx);
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; return true; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& r, int) {
    assert((r == std::vector<BYTE>{ 0x02, 0xAD }));  // only the read-only "get base info" request
    writes.push_back(r);
    pending = answerAfter && (int)writes.size() == answerAfter;
    return true;
}
int HidDev::Read(std::vector<BYTE>& r, int timeout) {
    if (!pending) { Sleep(timeout); return -1; }
    pending = false;
    r = reply;
    return (int)r.size();
}
std::wstring Hex4(USHORT v) { wchar_t b[8]; swprintf(b, 8, L"%04X", v); return b; }

int main() {
    reply = { 0x02, Enc(0x15), Enc(61), Enc(0), Enc(0x21), 0 };  // charge state in the low nibble
    // Pad off and never read: not listed. Read in an earlier session: listed as asleep.
    auto ctx = Poll(0x20BC, 0x5146, 0);
    assert(ctx.out.empty());
    std::set<std::wstring> seen{ L"beitong:5146" };
    ctx = Poll(0x20BC, 0x5146, 0, &seen);
    assert(ctx.out.size() == 1 && ctx.out[0].asleep && ctx.out[0].percent == -1);
    ctx = Poll(0x20BC, 0x5146, 1);
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"BEITONG KP40" && ctx.out[0].key == L"beitong:5146");
    assert(ctx.out[0].percent == 61 && ctx.out[0].charging && !ctx.out[0].asleep);
    // An awake KP40B drops most requests: the request is repeated.
    ctx = Poll(0x20BC, 0x5146, 3);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 61 && writes.size() == 3);
    // Switched off after it was read in this session: stays listed as asleep.
    ctx = Poll(0x20BC, 0x5146, 0);
    assert(ctx.out.size() == 1 && ctx.out[0].asleep && ctx.out[0].percent == -1);
    // Alternate vendor id: the KP40B only. 20DD:5130 is the KP70 dongle starting up and is never asked.
    assert(Poll(0x20DD, 0x5146, 1).out.size() == 1);
    assert(Poll(0x20DD, 0x5130, 1).out.empty() && writes.empty());
    // The KP20 still gets a single request.
    reply[4] = Enc(1);
    ctx = Poll(0x20BC, 0x5128, 1);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 61 && ctx.out[0].charging && writes.size() == 1);
    std::puts("beitong_driver_test: ok");
}
