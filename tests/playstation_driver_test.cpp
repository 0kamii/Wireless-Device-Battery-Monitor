// Production PlayStation poller with a simulated HID transport (no hardware required).
// Regression: the poller used to read feature report 05 over Bluetooth on every poll, which switches a
// DualSense / DualShock 4 to full reports and takes input away from games, joy.cpl and browsers.
#include "../src/drivers/drivers.h"

#include <cstdio>

namespace {
int failures = 0, featureReads = 0, writableOpens = 0, readOnlyOpens = 0, featureOnlyOpens = 0, flushes = 0;
BYTE lastFeatureId = 0;
std::vector<std::vector<BYTE>> reports;
std::vector<std::vector<BYTE>> reportsAfterFeature;
size_t next = 0;
const char* current = "";

void Check(bool ok, const char* expression, int line) {
    if (!ok) { std::printf("FAIL %s:%d %s\n", current, line, expression); ++failures; }
}
#define CHECK(x) Check((x), #x, __LINE__)

HidColl Pad(USHORT pid, bool bluetooth, bool btDisconnected = false) {
    HidColl c;
    c.vid = 0x054C; c.pid = pid;
    c.path = bluetooth ? L"bt-pad" : L"usb-pad";
    c.btDisconnected = btDisconnected;
    c.caps.UsagePage = 0x01; c.caps.Usage = 0x05;
    c.caps.InputReportByteLength = bluetooth ? 78 : 64;
    c.caps.FeatureReportByteLength = bluetooth ? 547 : 64;
    return c;
}
std::vector<BYTE> Report(BYTE id, size_t len, size_t at, BYTE value) {
    std::vector<BYTE> r(len, 0);
    r[0] = id;
    r[at] = value;
    return r;
}
PollContext Run(const char* name, HidColl c, std::vector<std::vector<BYTE>> queued,
                bool allowSwitch = false, std::vector<std::vector<BYTE>> afterFeature = {}) {
    current = name;
    featureReads = writableOpens = readOnlyOpens = featureOnlyOpens = flushes = 0;
    lastFeatureId = 0;
    reports = std::move(queued);
    reportsAfterFeature = std::move(afterFeature);
    next = 0;
    SetPlayStationBtFullReports(allowSwitch);
    PollContext ctx;
    ctx.colls = { c };
    PollPlayStation(ctx);
    SetPlayStationBtFullReports(false);
    if (!allowSwitch) CHECK(featureReads == 0);   // never switches the pad's report mode by default
    CHECK(writableOpens == 0);  // a read/feature handle is enough
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; ++writableOpens; return true; }
bool HidDev::OpenReadOnly(const HidColl& c) { c_ = c; ++readOnlyOpens; return true; }
bool HidDev::OpenFeatureOnly(const HidColl& c) { c_ = c; ++featureOnlyOpens; return true; }
void HidDev::Close() {}
void HidDev::Flush() { ++flushes; }
bool HidDev::GetFeature(BYTE id, std::vector<BYTE>& out) {
    ++featureReads;
    lastFeatureId = id;
    out.assign(41, 0);
    out[0] = id;
    if (!reportsAfterFeature.empty()) {
        reports = reportsAfterFeature;
        next = 0;
    }
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int) {
    if (next >= reports.size()) return -1;
    out = reports[next++];
    return (int)out.size();
}
std::wstring Hex4(USHORT v) { wchar_t b[8]; std::swprintf(b, 8, L"%04X", v); return b; }
int Clamp100(int x) { return x < 0 ? 0 : x > 100 ? 100 : x; }

int main() {
    {
        // Bluetooth DualSense left in reduced mode: listed, no level, nothing sent.
        PollContext ctx = Run("dualsense bt reduced", Pad(0x0CE6, true), { Report(0x01, 10, 8, 0), Report(0x01, 10, 8, 0) });
        CHECK(ctx.out.size() == 1);
        if (!ctx.out.empty()) {
            CHECK(ctx.out[0].percent == -1);
            CHECK(ctx.out[0].via == L"Bluetooth");
            CHECK(!ctx.out[0].note.empty());
        }
        CHECK(ctx.IsClaimed(0x054C, 0x0CE6));
    }
    {
        // Steam switched the pad to 0x31 reports: the level is read from byte 54.
        PollContext ctx = Run("dualsense bt full", Pad(0x0CE6, true), { Report(0x01, 10, 8, 0), Report(0x31, 78, 54, 0x07) });
        CHECK(ctx.out.size() == 1);
        if (!ctx.out.empty()) {
            CHECK(ctx.out[0].percent == 75);
            CHECK(!ctx.out[0].charging);
            CHECK(ctx.out[0].note.empty());
        }
    }
    {
        PollContext ctx = Run("dualsense bt full charging", Pad(0x0CE6, true), { Report(0x31, 78, 54, 0x14) });
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 45 && ctx.out[0].charging);
    }
    {
        PollContext ctx = Run("dualsense usb", Pad(0x0CE6, false), { Report(0x01, 64, 53, 0x09) });
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 95 && ctx.out[0].via == L"USB cable");
    }
    {
        // DualShock 4 over Bluetooth: 0x11 reports only when something else switched it.
        PollContext ctx = Run("ds4 bt full", Pad(0x09CC, true), { Report(0x11, 78, 32, 0x05) });
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 55);
        PollContext reduced = Run("ds4 bt reduced", Pad(0x09CC, true), { Report(0x01, 10, 8, 0) });
        CHECK(reduced.out.size() == 1 && reduced.out[0].percent == -1);
    }
    {
        // A USB pad that sends nothing is not listed.
        PollContext ctx = Run("usb silent", Pad(0x0CE6, false), {});
        CHECK(ctx.out.empty());
    }
    {
        // Disconnected Bluetooth DualSense whose stale HID node stays present on Windows:
        // reported as disconnected without opening/polling the dead handle.
        PollContext ctx = Run("dualsense bt disconnected", Pad(0x0CE6, true, true), {});
        CHECK(readOnlyOpens == 0);
        CHECK(ctx.out.size() == 1);
        if (!ctx.out.empty()) {
            CHECK(!ctx.out[0].connected);
            CHECK(ctx.out[0].percent == -1);
            CHECK(ctx.out[0].via == L"Bluetooth");
            CHECK(ctx.out[0].note.empty());
        }
        CHECK(ctx.IsClaimed(0x054C, 0x0CE6));
    }
    {
        // Same for DualShock 4 over Bluetooth.
        PollContext ctx = Run("ds4 bt disconnected", Pad(0x09CC, true, true), {});
        CHECK(readOnlyOpens == 0);
        CHECK(ctx.out.size() == 1);
        if (!ctx.out.empty()) {
            CHECK(!ctx.out[0].connected);
            CHECK(ctx.out[0].percent == -1);
            CHECK(ctx.out[0].via == L"Bluetooth");
            CHECK(ctx.out[0].note.empty());
        }
        CHECK(ctx.IsClaimed(0x054C, 0x09CC));
    }
    {
        // Opt-in enabled, DualSense already sending full 0x31 reports: does not touch feature reports.
        PollContext ctx = Run("dualsense bt opt-in already full", Pad(0x0CE6, true), { Report(0x31, 78, 54, 0x06) }, true);
        CHECK(featureReads == 0);
        CHECK(featureOnlyOpens == 0);
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 65 && !ctx.out[0].charging && ctx.out[0].note.empty());
    }
    {
        // Opt-in enabled, DualSense starts in reduced 0x01 mode: reads feature report 0x05 once and reads 0x31.
        PollContext ctx = Run("dualsense bt opt-in switch from 0x01", Pad(0x0CE6, true),
                              { Report(0x01, 10, 8, 0) }, true, { Report(0x31, 78, 54, 0x08) });
        CHECK(featureReads == 1);
        CHECK(lastFeatureId == 0x05);
        CHECK(featureOnlyOpens == 1);
        CHECK(flushes == 1);
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 85 && !ctx.out[0].charging && ctx.out[0].note.empty());
    }
    {
        // Opt-in enabled, DualShock 4 starts in reduced 0x01 mode: reads feature report 0x05 once and reads 0x11.
        PollContext ctx = Run("ds4 bt opt-in switch from 0x01", Pad(0x09CC, true),
                              { Report(0x01, 10, 8, 0) }, true, { Report(0x11, 78, 32, 0x04) });
        CHECK(featureReads == 1);
        CHECK(lastFeatureId == 0x05);
        CHECK(featureOnlyOpens == 1);
        CHECK(flushes == 1);
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 45 && !ctx.out[0].charging && ctx.out[0].note.empty());
    }
    {
        // Opt-in enabled, idle DualSense sends nothing until switched: switches once after passive window.
        PollContext ctx = Run("dualsense bt opt-in switch from silent", Pad(0x0CE6, true),
                              {}, true, { Report(0x31, 78, 54, 0x05) });
        CHECK(featureReads == 1);
        CHECK(lastFeatureId == 0x05);
        CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 55 && ctx.out[0].note.empty());
    }
    {
        // Opt-in enabled, disconnected Bluetooth DualSense: never opens or reads feature reports.
        PollContext ctx = Run("dualsense bt opt-in disconnected", Pad(0x0CE6, true, true), {}, true);
        CHECK(readOnlyOpens == 0);
        CHECK(featureOnlyOpens == 0);
        CHECK(featureReads == 0);
        CHECK(ctx.out.size() == 1 && !ctx.out[0].connected && ctx.out[0].percent == -1);
    }
    if (failures) return 1;
    std::puts("PlayStation driver tests passed");
    return 0;
}
