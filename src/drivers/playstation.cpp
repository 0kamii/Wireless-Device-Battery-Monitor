// Sony DualShock 4 / DualSense / DualSense Edge (VID 054C), USB or Bluetooth.
// The battery is part of the regular input report:
//   DualShock 4: USB report 01 byte 30, Bluetooth report 11 byte 32: bits 0-3 level, bit 4 cable
//   DualSense:   USB report 01 byte 53, Bluetooth report 31 byte 54: bits 0-3 level (0-10), bits 4-7 state
// Over Bluetooth both controllers send a reduced report (01, no battery) until a feature report such as
// the calibration report (05) is read. That read switches the pad to full reports for every program, and
// older games without Steam, joy.cpl and browsers that expect the reduced report stop seeing input, so it
// is off by default. If something else (Steam, a game) has switched the pad, the full report is read as
// is; otherwise the Bluetooth pad is listed without a level unless the user opts in via
// SetPlayStationBtFullReports(true). Nothing is ever written to the controller.
// Layout reference: Linux drivers/hid/hid-playstation.c.
#include "drivers.h"

#include <atomic>

namespace {

std::atomic<bool> g_btFullReports{ false };

bool IsDs4(USHORT pid) { return pid == 0x05C4 || pid == 0x09CC || pid == 0x0BA0; }
bool IsDualSense(USHORT pid) { return pid == 0x0CE6 || pid == 0x0DF2; }

// Reading calibration feature report 0x05 over Bluetooth switches DS4 / DualSense from reduced 0x01
// reports to full 0x11 / 0x31 reports carrying the battery field. Uses a zero-access handle so it
// never requires write access or conflicts with other apps.
bool EnableBtFullReports(const HidColl& c) {
    HidDev feat;
    if (!feat.OpenFeatureOnly(c)) return false;
    std::vector<BYTE> cal;
    return feat.GetFeature(0x05, cal);
}

}  // namespace

void SetPlayStationBtFullReports(bool on) { g_btFullReports = on; }

void PollPlayStation(PollContext& ctx) {
    for (const auto& c : ctx.colls) {
        if (c.vid != 0x054C || !(IsDs4(c.pid) || IsDualSense(c.pid))) continue;
        if (c.page() != 0x01 || c.usage() != 0x05) continue;  // the gamepad collection
        bool bt = c.inLen() > 64;
        int pct = -1;
        bool charging = false, found = false;
        const bool connected = !(bt && c.btDisconnected);
        if (connected) {
            HidDev d;
            if (!d.OpenReadOnly(c)) continue;
            const bool allowSwitch = bt && g_btFullReports.load();
            bool switched = false;
            auto trySwitch = [&]() {
                if (switched || !allowSwitch) return false;
                switched = true;
                if (!EnableBtFullReports(c)) return false;
                d.Flush();
                return true;
            };
            std::vector<BYTE> r;
            ULONGLONG end = GetTickCount64() + (allowSwitch ? 200 : 500);
            while (!found) {
                LONGLONG left = (LONGLONG)end - (LONGLONG)GetTickCount64();
                if (left <= 0) {
                    if (trySwitch()) {
                        end = GetTickCount64() + 500;
                        continue;
                    }
                    break;
                }
                if (d.Read(r, (int)(left < 100 ? left : 100)) < 10) continue;
                if (IsDs4(c.pid)) {
                    if (r[0] == 0x01 && bt) {
                        if (trySwitch()) end = GetTickCount64() + 500;
                        continue;
                    }
                    size_t at = r[0] == 0x01 ? 30 : r[0] == 0x11 ? 32 : 0;
                    if (!at || r.size() <= at) continue;
                    int level = r[at] & 0x0F;
                    bool cable = (r[at] & 0x10) != 0;
                    if (c.pid == 0x0BA0 && r[at] == 0) break;  // wireless adapter without a controller
                    pct = cable ? (level >= 11 ? 100 : Clamp100(level * 10)) : Clamp100(level * 10 + 5);
                    charging = cable && level < 11;
                    // A real DS4 on USB is powered by that cable, so its cable bit is always set. Pads that only
                    // emulate a DS4 over their own 2.4 GHz dongle (GameSir Cyclone 2 in DS4 mode) leave the whole
                    // byte at 0, which read as a constant 5%: their level is unknown.
                    if (!bt && c.pid != 0x0BA0 && !cable) { pct = -1; charging = false; }
                    found = true;
                } else {
                    if (r[0] == 0x01 && bt) {
                        if (trySwitch()) end = GetTickCount64() + 500;
                        continue;
                    }
                    size_t at = r[0] == 0x01 ? 53 : r[0] == 0x31 ? 54 : 0;
                    if (!at || r.size() <= at) continue;
                    int level = r[at] & 0x0F, state = r[at] >> 4;
                    pct = Clamp100(level * 10 + 5);
                    charging = state == 0x1;
                    if (state == 0x2) { pct = 100; charging = true; }
                    found = true;
                }
            }
            if (!found && !bt) continue;
        }
        DeviceStatus s;
        UINT h = 2166136261u;
        for (wchar_t ch : c.path) { h ^= ch; h *= 16777619u; }
        s.key = L"ps:" + Hex4(c.pid) + L":" + std::to_wstring(h);
        s.name = IsDs4(c.pid) ? L"DualShock 4" : c.pid == 0x0DF2 ? L"DualSense Edge" : L"DualSense";
        s.kind = DeviceKind::Gamepad;
        s.via = bt ? L"Bluetooth" : (c.pid == 0x0BA0 ? L"Wireless adapter" : L"USB cable");
        s.percent = pct;
        s.charging = charging;
        s.connected = connected;
        if (connected && !found) s.note = L"Battery level appears while Steam or a game uses the controller";
        ctx.out.push_back(s);
        ctx.Claim(c.vid, c.pid);
    }
}
