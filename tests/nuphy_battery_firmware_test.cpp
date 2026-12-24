// NuPhy Halo75 V2 / Halo96 V2 battery firmware reader with a simulated receiver; no hardware access.
#include "../src/drivers/drivers.h"

#include <atomic>
#include <cstdio>

namespace {
int failures = 0;
std::wstring product;
std::atomic<int> report{ 0 };  // usage the receiver forwards next, 0 = silent

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

std::vector<DeviceStatus> Poll(const wchar_t* path, bool seen) {
    HidColl c;
    c.vid = 0x19F5; c.pid = 0x3247; c.iface = 1;
    c.path = path;
    c.caps.UsagePage = 0x000C; c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = 3;
    const std::set<std::wstring> history{ std::wstring(L"nuphy:") + path };
    PollContext ctx;
    ctx.colls = { c };
    if (seen) ctx.seenBefore = &history;
    PollNuphyHalo96(ctx);
    return ctx.out;
}
}  // namespace

bool HidDev::OpenReadOnly(const HidColl& c) { c_ = c; return true; }
void HidDev::Close() {}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    if (const int usage = report.exchange(0)) {
        out = { 0x03, (BYTE)(usage & 0xFF), (BYTE)(usage >> 8) };
        return 3;
    }
    Sleep(timeoutMs);
    return -1;
}
std::wstring HidProduct(const HidColl&) { return product; }

int main() {
    product = L"NuPhy Halo75 V2 Dongle";
    CHECK(Poll(L"stock", false).empty());  // stock firmware never reports: nothing is listed

    // The app started after the keyboard's report: listed without a level, so the app shows the last one.
    auto out = Poll(L"restarted", true);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK(out[0].name == L"NuPhy Halo75 V2" && out[0].connected && !out[0].asleep);
        CHECK(out[0].percent == -1 && !out[0].charging);  // never passed on as a new reading
        CHECK(out[0].showLastBatteryOffline && out[0].outcome == BatteryOutcome::NotYetRead);
    }

    report = 0x0341;
    for (int i = 0; i < 40 && (out.empty() || out[0].percent < 0); ++i) { Sleep(50); out = Poll(L"restarted", true); }
    CHECK(out.size() == 1 && out[0].percent == 65 && out[0].outcome == BatteryOutcome::Unspecified);

    // The firmware always says 100% while charging: only the charging state is passed on.
    report = 0x0464;
    for (int i = 0; i < 40 && !(out.size() == 1 && out[0].charging); ++i) { Sleep(50); out = Poll(L"restarted", true); }
    CHECK(out.size() == 1 && out[0].charging && out[0].percent == -1 && !out[0].FullyCharged());
    CHECK(out.size() == 1 && out[0].showLastBatteryOffline);

    product = L"NuPhy Halo96 V2 Dongle";
    CHECK(Poll(L"halo96", true).empty());  // reports every 15 seconds: unchanged

    if (!failures) std::puts("NuPhy battery firmware tests passed");
    return failures != 0;
}
