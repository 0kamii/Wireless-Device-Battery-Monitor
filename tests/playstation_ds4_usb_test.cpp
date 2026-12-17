// DualShock 4 USB readings with a simulated HID transport: a real DS4 on its cable, and a pad that only
// emulates a DS4 over its own dongle (GameSir Cyclone 2 in DS4 mode), whose battery byte stays 0.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<BYTE> report;

HidColl Ds4(USHORT pid) {
    HidColl c;
    c.vid = 0x054C;
    c.pid = pid;
    c.path = L"ds4";
    c.caps.UsagePage = 0x01;
    c.caps.Usage = 0x05;
    c.caps.InputReportByteLength = 64;
    return c;
}

std::vector<BYTE> UsbReport(BYTE battery) {
    std::vector<BYTE> r(64, 0);
    r[0] = 0x01;
    r[30] = battery;
    return r;
}

PollContext Poll(USHORT pid, BYTE battery) {
    report = UsbReport(battery);
    PollContext ctx;
    ctx.colls = { Ds4(pid) };
    PollPlayStation(ctx);
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    return true;
}
bool HidDev::OpenReadOnly(const HidColl& c) { return Open(c); }
bool HidDev::OpenFeatureOnly(const HidColl& c) { return Open(c); }
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() {}
bool HidDev::GetFeature(BYTE, std::vector<BYTE>&) { return false; }
int HidDev::Read(std::vector<BYTE>& out, int) {
    out = report;
    return (int)out.size();
}
std::wstring Hex4(USHORT v) {
    wchar_t s[8];
    swprintf(s, 8, L"%04X", v);
    return s;
}
int Clamp100(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }

int main() {
    // Real DS4 on USB, charging at level 6 (cable bit 0x10 set).
    auto ctx = Poll(0x09CC, 0x16);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 60 && ctx.out[0].charging);
    // Real DS4 on USB, full (level 11).
    ctx = Poll(0x09CC, 0x1B);
    assert(ctx.out[0].percent == 100 && !ctx.out[0].charging);
    // DS4-mode emulation on its dongle: battery byte 0, no cable bit. Listed, but no made-up 5%.
    ctx = Poll(0x05C4, 0x00);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == -1 && !ctx.out[0].charging);
    assert(ctx.out[0].kind == DeviceKind::Gamepad && ctx.out[0].name == L"DualShock 4");
    std::puts("playstation_driver_test: ok");
    return 0;
}
