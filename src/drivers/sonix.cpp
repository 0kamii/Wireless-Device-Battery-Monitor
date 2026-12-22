// SONiX keyboards on their 2.4 GHz dongle: AJAZZ AK820 MAX ("AJAZZ AK820 MAX 2.4G", 05AC:024F, tested),
// AULA F108 Pro (same 05AC:024F dongle), AJAZZ AK980 V2 (0C45:FEFE) and AJAZZ AK820 Pro (0C45:FDFD,
// some units ship a 0C45:FEFE "2.4G Dongle"). The 05AC dongle reuses Apple's vendor id, so the dongles
// are also matched by their vendor collection: usage page FF60 / usage 61, 33-byte input
// and output reports (report id 0 + 32 bytes). These dongles require interface 3;
// EPOMAKER P75 (342D:E479, request #2525, hardware untested) uses interface 1;
// RSQ_20055_2.4G (342D:E411, issue #3808, untested) reports interface 1, FF60:0061, 33/33;
// Galaxy100 (342D:E489, request #3802, hardware untested) reports interface 2.
//   request [20 01 00 ... sum]          sum = byte sum of the 31 bytes before it
//   reply   [20 01 00 level ...]        level in percent
// A reply is recognised by its first three bytes (the echoed command), as the AK820 Pro tools do; its
// checksum is not checked. The keyboard only reports its level while it is switched to 2.4G mode.
// The protocol is read-only.
// MCHOSE K87 receivers on the same 05AC:024F id expose a different layout (the BY collection on
// interface 1, no FF60 on interface 3); aula.cpp runs first and reads those.
// From github.com/donglover69/sonix-keyboard-studio (README, "2.4G dongles"); the AK820 Pro receiver
// 0C45:FDFD and the echo match from github.com/deddroid/ak820-rs (src/device.rs, src/protocol.rs) and
// github.com/usharik/ak820-studio (Sources/AK820Kit/Keyboard.swift).
// Lofree Flow2 84 (OE927) on its 388D:0002 receiver (PR #4162): only with the experimental custom
// firmware LF2-v1 from github.com/softerist/lofree; stock firmware has no battery reading. LF2-v1
// answers the same 20 01 request with a full 32-byte reply:
//   [20 01 00 level status 'L' 'F' '2' 01 ... sum]  status 1 = level valid (0% is a real reading),
//   status 0 with level FF = no reading yet; byte 31 = byte sum of bytes 0..30.
//   r2 reserves 9..30 as zeros. r3 uses 9..12 for 'P', 1, power, band. Power is unknown (0),
//   charging (64h), on battery (65h) or complete (66h). Band is normal (0), low (1), critical (2).
//   The percentage and the charge controller's completion indication are independent.
// The receiver is told apart from the cable (same USB id) by its extra interface-0 collection
// (usage page 1, usage 0, 64-byte reports, no feature report).
// AJAZZ AK820 Max Plus on the 0C45:FEFE dongle (issue #2854, tested by the reporter) echoes 20 01 with
// level 0. AJAZZ's web driver (ajazz.driveall.cn) reads it with GET_DEVICE_INFO (command 10) on the
// same FF60 collection instead, as two read-only requests of 24 bytes each:
//   request [AA 10 18 addr_lo addr_hi 00 last 00 ...]   addr 0 (last 0), then addr 24 (last 1)
//   reply   [55 10 18 addr_lo addr_hi ...  24 data bytes at offset 8]
// In the 48 joined data bytes: [16] work mode (2 = 2.4 GHz), [17] level in percent, [18] charge status.
// The 0C45 dongles try it only when 20 01 gives no level; on 0C45:FDFD (AK820 Pro) it is untested.
#include "drivers.h"
#include "battery_report.h"

#include <algorithm>
#include <map>

namespace {

// iface < 0: match the exact vendor collection on any interface.
struct Dongle { USHORT vid, pid; int iface; };
const Dongle kDongles[] = {
    { 0x05AC, 0x024F, 3 },
    { 0x0C45, 0xFEFE, 3 },
    { 0x0C45, 0xFDFD, 3 },
    { 0x0C45, 0xFEF9, 3 },   // AULA F87S, WEIKAV NUT75 / NUT87 / VEGA108: 65-byte reports, level in device info
    { 0x0C45, 0xFEFA, 3 },   // WEIKAV NUT21, GS3108T: same layout (device request, hardware untested)
    { 0x0C45, 0xFEFD, 3 },   // AJAZZ AK820 MAX (device request, hardware untested)
    { 0x342D, 0xE479, -1 },  // EPOMAKER P75 (hardware untested)
    { 0x342D, 0xE411, 1 },   // RSQ_20055_2.4G (issue #3808, hardware untested)
    { 0x342D, 0xE489, 2 },   // EPOMAKER Galaxy100 (issue #3802, hardware untested)
    { 0x342D, 0xE485, -1 },  // RK Royal Kludge R75 (PR #2593, hardware untested)
    { 0x342D, 0xE4BC, -1 },  // Redragon Arlokks K742B (PR #2594, hardware untested)
    { 0x342D, 0xE4C2, -1 },  // M1 V5 VIA (PR #2595, hardware untested)
    { 0x342D, 0xE407, -1 },  // Lucky65V2 (PR #2597, hardware untested)
    { 0x388D, 0x0003, -1 },  // Lofree Flow2 (PR #2598, hardware untested)
    { 0x0DB0, 0x0CA0, -1 },  // MSI FORGE TKL W FRIEREN EDITION (PR #2599, hardware untested)
    { 0x36B0, 0x30BD, -1 },  // Essential75 (PR #2607, hardware untested)
    { 0x342D, 0xE51A, -1 },  // NUT65 (PR #2608, hardware untested)
    { 0x342D, 0xE487, -1 },  // RK 2.4G Dongle (PR #2609, hardware untested)
    { 0x342D, 0xE537, -1 },  // WEIKAV MAX102 (PR #2610, hardware untested)
    { 0x19F5, 0x3245, -1 },  // NuPhy Air75V2 (PR #2613, hardware untested)
    { 0x362D, 0xD028, -1 },  // SKN Qinglong (PR #2614, hardware untested)
    { 0x362D, 0xD030, -1 },  // Lemokey Link (PR #2616, hardware untested)
    { 0x362D, 0xD101, -1 },  // Wireless Link (PR #2617, hardware untested)
    { 0x342D, 0xE49F, -1 },  // Spade65-QMK-2.4GHz (PR #2619, hardware untested)
    { 0x0DB0, 0x8A8F, -1 },  // MSI FORGE GK600 TKL WIRELESS (PR #4117, hardware untested)
    { 0x373B, 0x111F, -1 },  // ATK A87Pro (PR #4118, hardware untested)
    { 0x55D4, 0x0664, -1 },  // W-SOFLE keyboard (PR #4119, hardware untested)
    { 0xFFFE, 0x003D, -1 },  // CM81 Zeno (PR #4120, hardware untested)
    { 0xFFFE, 0x0047, -1 },  // Vortex NS75 (PR #4121, hardware untested)
    { 0x373B, 0x1053, -1 },  // MAD60 (PR #4122, hardware untested)
    { 0x6D66, 0x8888, -1 },  // Zoom 75 (PR #4123, hardware untested)
    { 0x373B, 0x1151, -1 },  // ATK A98 Pro (PR #4124, hardware untested)
    { 0x373B, 0x1193, -1 },  // REKT Hiro 60 (PR #4125, hardware untested)
    { 0x373B, 0x11FF, -1 },  // ATK YOGO 75 PRO (PR #4126, hardware untested)
    { 0x6D66, 0x8572, -1 },  // Meletrix Zoom64 (PR #4127, hardware untested)
    { 0x36B0, 0x3122, -1 },  // CIDOO QK104PRO (PR #4128, hardware untested)
    { 0x342D, 0xE4C5, -1 },  // M1 V5 VIA 2.4G KB (PR #4129, hardware untested)
    { 0x342D, 0xE471, -1 },  // EPOMAKER TIDE 75 (PR #4130, hardware untested)
    { 0x19F5, 0x32F5, -1 },  // NuPhy Halo75 V2 (PR #4131, hardware untested)
    { 0x36B0, 0x3035, -1 },  // CIDOO QK61 (PR #4132, hardware untested)
    { 0x36B0, 0x3005, -1 },  // Linky87 (PR #4133, hardware untested)
    { 0x342D, 0xEA80, -1 },  // IO Custom 68 2.4G (PR #4134, hardware untested)
    { 0x36B0, 0x2003, -1 },  // wireless 2.4G Dongle (PR #4135, hardware untested)
    { 0x362D, 0xD107, -1 },  // JZM5 (PR #4136, hardware untested)
    { 0x362D, 0x1310, -1 },  // QingNiao 75 (device request, hardware untested)
    { 0x362D, 0x1313, -1 },  // QingLong 4.0 (device request, hardware untested)
    { 0x362D, 0x1316, -1 },  // Qingniao 75 HE (device request, hardware untested)
    { 0x362D, 0x1329, -1 },  // QingLong JT Ultra 8K (device request, hardware untested)
    { 0x362D, 0x132B, -1 },  // QingLong 4.0 Ultra 8K (device request, hardware untested)
    { 0x362D, 0x150C, -1 },  // JamesDonkey A3 HE (device request, hardware untested)
    { 0x36B0, 0x300E, -1 },  // EVO80 (device request, hardware untested)
    { 0x36B0, 0x30A9, -1 },  // EVO75 (device request, hardware untested)
    { 0x36B0, 0x30C3, -1 },  // ESSENTIAL75W (device request, hardware untested)
    { 0x36B0, 0x30CC, -1 },  // CIDOO QK75 (device request, hardware untested)
    { 0x36B0, 0x30DB, -1 },  // Impact 80 JIS (device request, hardware untested)
    { 0x19F5, 0x3265, -1 },  // NuPhy Air96 V2 (device request, hardware untested)
    { 0x342D, 0xE40B, -1 },  // Terra Nova 2.4G (device request, hardware untested)
    { 0x1EA7, 0xCED3, -1 },  // Zoom75 ireless (device request, hardware untested)
    { 0x222C, 0x111C, -1 },  // Jiffy 75 LP (device request, hardware untested)
    { 0x28E9, 0x3199, -1 },  // MMD KM40 (device request, hardware untested)
    { 0x28E9, 0xCB0C, -1 },  // Bread65V2 (device request, hardware untested)
    { 0x28E9, 0xCB66, -1 },  // HY64_V2_2.4G (device request, hardware untested)
    { 0x3869, 0x63E1, -1 },  // IQUNIX EV63 (device request, hardware untested)
    { 0x3869, 0x7C18, -1 },  // IQUNIX EV63 (device request, hardware untested)
    { 0x379A, 0x0303, -1 },  // Rockfall 3 Wireless (device request, hardware untested)
    { 0x514B, 0x4D02, -1 },  // QK80 MK2 (device request, hardware untested)
    { 0xA1C3, 0xB0BB, -1 },  // ONIONITE87_2.4G (device request, hardware untested)
    { 0x342D, 0xE406, -1 },  // 87C 2.4G dongle (device request, hardware untested)
    { 0x342D, 0xE421, -1 },  // CHUNRI87 (device request, hardware untested)
    { 0x342D, 0xE453, -1 },  // RK 2.4G dongle (device request, hardware untested)
    { 0x342D, 0xE494, -1 },  // iLovbee B98 (device request, hardware untested)
    { 0x342D, 0xE4D2, -1 },  // MonsGeek M1 V5 VIA (device request, hardware untested)
    { 0x342D, 0xE4D3, -1 },  // MonsGeek M2 V5 VIA (device request, hardware untested)
    { 0x342D, 0xE4E3, -1 },  // Akko Gem 01 VIA (device request, hardware untested)
    { 0x342D, 0xE50A, -1 },  // 2.4G Wireless Rx (K717) (device request, hardware untested)
    { 0x342D, 0xE538, -1 },  // Lucky65 V3 (device request, hardware untested)
    { 0x342D, 0xE543, -1 },  // S21 (device request, hardware untested)
    { 0x342D, 0xE554, -1 },  // WEIKAV NUT108 (device request, hardware untested)
};

// These SONiX dongles carry the same 32-byte frames in 65-byte reports.
bool Is65Byte(USHORT vid, USHORT pid) { return vid == 0x0C45 && (pid == 0xFEF9 || pid == 0xFEFA); }

const size_t kLen = 32;  // payload bytes after the report id; the last one is the checksum

BYTE Sum(const std::vector<BYTE>& b, size_t from, size_t n) {
    unsigned s = 0;
    for (size_t i = from; i < from + n; i++) s += b[i];
    return (BYTE)(s & 0xFF);
}

// Returns the level byte, or -1 when the dongle did not answer.
int QueryLevel(HidDev& d) {
    std::vector<BYTE> req(1 + kLen, 0);  // [0] = report id 0
    req[1] = 0x20;
    req[2] = 0x01;
    req[kLen] = Sum(req, 1, kLen - 1);
    d.Flush();
    if (!d.Write(req)) return -1;
    ULONGLONG end = GetTickCount64() + 500;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return -1;
        std::vector<BYTE> r;
        int n = d.Read(r, left);  // report id 0 is stripped: r[0] is the first payload byte
        if (n < 0) return -1;
        if (n < 4 || r[0] != 0x20 || r[1] != 0x01 || r[2] != 0x00) continue;
        return r[3];
    }
}

// One GET_DEVICE_INFO packet: copies the reply's 24 data bytes to out.
bool ReadInfoPacket(HidDev& d, int addr, bool last, BYTE* out) {
    std::vector<BYTE> req(1 + kLen, 0);
    req[1] = 0xAA;
    req[2] = 0x10;
    req[3] = 24;
    req[4] = (BYTE)(addr & 0xFF);
    req[5] = (BYTE)(addr >> 8);
    req[7] = last ? 1 : 0;
    d.Flush();
    if (!d.Write(req)) return false;
    ULONGLONG end = GetTickCount64() + 500;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return false;
        std::vector<BYTE> r;
        int n = d.Read(r, left);
        if (n < 0) return false;
        if (n < 32 || r[0] != 0x55 || r[1] != 0x10 || r[2] != 24 || r[3] != req[4] || r[4] != req[5]) continue;
        std::copy(r.begin() + 8, r.begin() + 32, out);
        return true;
    }
}

// Returns false when the dongle does not answer GET_DEVICE_INFO with a plausible level.
bool QueryDeviceInfo(HidDev& d, int& level, bool& charging) {
    BYTE info[48] = {};
    if (!ReadInfoPacket(d, 0, false, info) || !ReadInfoPacket(d, 24, true, info + 24)) return false;
    if (info[16] > 3 || info[17] < 1 || info[17] > 100) return false;
    level = info[17];
    charging = info[18] != 0;
    return true;
}

enum class Flow2 { Level, NoReading, Stock, Silent, Failed, Invalid };

// One LF2-v1 query. A stock-firmware echo (no LF2 signature) ends it at once.
Flow2 QueryFlow2(HidDev& d, DeviceStatus& status, ULONGLONG deadline) {
    std::vector<BYTE> req(1 + kLen, 0);
    req[1] = 0x20;
    req[2] = 0x01;
    req[kLen] = Sum(req, 1, kLen - 1);
    d.Flush();
    // Both attempts share the collection's absolute budget, including their writes.
    const ULONGLONG end = std::min(deadline, GetTickCount64() + 2000);
    int writeMs = std::min(500, (int)((LONGLONG)end - (LONGLONG)GetTickCount64()));
    if (writeMs <= 0) return Flow2::Silent;
    if (!d.Write(req, writeMs)) return Flow2::Failed;
    Flow2 missed = Flow2::Silent;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return missed;
        std::vector<BYTE> r;
        int n = d.Read(r, left);
        if (n < 0) return missed;
        if (n < 4 || r[0] != 0x20 || r[1] != 0x01 || r[2] != 0x00) continue;
        // Only a stock echo is evidence for suppressing future probes. Truncated LF2
        // telemetry and unsupported versions must remain retryable.
        if (n == 4) return Flow2::Stock;
        missed = Flow2::Invalid;
        if (n != (int)kLen || r.size() != kLen) continue;
        if (r[5] != 'L' || r[6] != 'F' || r[7] != '2') {
            if (r == std::vector<BYTE>(req.begin() + 1, req.end())) return Flow2::Stock;
            continue;
        }
        if (r[8] != 1) continue;
        if (r[31] != Sum(r, 0, 31)) continue;
        const bool legacy = std::all_of(r.begin() + 9, r.begin() + 31, [](BYTE b) { return b == 0; });
        if (r[4] == 0 && r[3] == 0xFF) {
            if (legacy) return Flow2::NoReading;
            continue;
        }
        if (r[4] != 1 || r[3] > 100) continue;
        if (!legacy) {
            if (r[9] != 0x50 || r[10] != 1 ||
                (r[11] != 0 && r[11] != 0x64 && r[11] != 0x65 && r[11] != 0x66) ||
                r[12] != (r[3] <= 5 ? 2 : r[3] <= 20 ? 1 : 0) ||
                !std::all_of(r.begin() + 13, r.begin() + 31, [](BYTE b) { return b == 0; })) continue;
            status.batteryBand = r[12] == 2 ? BatteryBand::Critical :
                                 r[12] == 1 ? BatteryBand::Low : BatteryBand::Normal;
            status.chargeKnown = r[11] != 0;
            status.charging = r[11] == 0x64;
            status.full = r[11] == 0x66;
        }
        status.percent = r[3];
        return Flow2::Level;
    }
}

// Suppression follows the actual collection and is cleared when it disappears.
std::set<std::wstring> g_flow2Stock;
std::map<std::wstring, std::wstring> g_flow2Keys;

BatteryOutcome Flow2Outcome(Flow2 got) {
    switch (got) {
        case Flow2::Level: return BatteryOutcome::Reported;
        case Flow2::NoReading: return BatteryOutcome::Unavailable;
        case Flow2::Invalid: return BatteryOutcome::InvalidResponse;
        case Flow2::Failed: return BatteryOutcome::QueryFailed;
        default: return BatteryOutcome::NoResponse;
    }
}

int Flow2Strength(Flow2 got) {
    switch (got) {
        case Flow2::Level: return 5;
        case Flow2::NoReading: return 4;
        case Flow2::Invalid: return 3;
        case Flow2::Failed: return 2;
        default: return 1;
    }
}

void PollFlow2Receiver(PollContext& ctx) {
    constexpr USHORT vid = 0x388D, pid = 0x0002;
    if (ctx.IsClaimed(vid, pid)) return;
    const auto receivers = ctx.Find(vid, pid, [](const HidColl& c) {
        return c.iface == 0 && c.page() == 0x0001 && c.usage() == 0 && c.inLen() == 64 && c.outLen() == 64 &&
               c.featLen() == 0;
    });
    const auto via = ctx.Find(vid, pid, [](const HidColl& c) {
        return c.iface == 2 && c.page() == 0xFF60 && c.usage() == 0x0061 && c.inLen() == kLen + 1 &&
               c.outLen() == kLen + 1;
    });
    std::set<std::wstring> present;
    for (const HidColl* c : via) {
        const bool paired = std::any_of(receivers.begin(), receivers.end(), [c](const HidColl* rx) {
            // On a non-removable port the interfaces have no common container, only their own paths.
            return rx->transportId == c->transportId ||
                   (rx->transportId.rfind(L"path:", 0) == 0 && c->transportId.rfind(L"path:", 0) == 0);
        });
        if (paired) present.insert(c->transportId + L"|" + c->path);
    }
    for (auto it = g_flow2Stock.begin(); it != g_flow2Stock.end();) {
        if (!present.count(*it)) it = g_flow2Stock.erase(it);
        else ++it;
    }
    for (auto it = g_flow2Keys.begin(); it != g_flow2Keys.end();) {
        const bool here = std::any_of(via.begin(), via.end(),
                                      [&](const HidColl* c) { return c->transportId == it->first; });
        if (here) ++it;
        else it = g_flow2Keys.erase(it);
    }
    std::set<std::wstring> handled;
    for (const HidColl* c : via) {
        const std::wstring collectionId = c->transportId + L"|" + c->path;
        if (!present.count(collectionId) || g_flow2Stock.count(collectionId)) continue;
        const bool bound = !c->transportId.empty();
        if (bound && handled.count(c->transportId)) continue;
        DeviceStatus s;
        s.key = L"sonix:388D:0002";
        s.name = L"Lofree Flow 2";
        s.kind = DeviceKind::Keyboard;
        s.via = L"2.4 GHz receiver";
        s.pid = pid;
        if (bound) {
            auto found = g_flow2Keys.find(c->transportId);
            if (found == g_flow2Keys.end()) {
                // The first free key: a receiver moved to another port keeps its name and history.
                std::wstring key = s.key;
                for (size_t slot = 2; std::any_of(g_flow2Keys.begin(), g_flow2Keys.end(),
                                                  [&](const auto& used) { return used.second == key; }); ++slot)
                    key = s.key + L"#" + std::to_wstring(slot);
                found = g_flow2Keys.emplace(c->transportId, key).first;
            }
            s.key = found->second;
            s.rawReportPolicy = true;
            s.transportId = c->transportId;
            s.cacheIdentity = L"flow2:" + c->transportId;
            s.note = L"Battery unavailable";
        } else s.graceSec = 1800;
        const ULONGLONG deadline = GetTickCount64() + 4000;
        HidDev d;
        Flow2 got = Flow2::Failed;
        if (d.Open(*c)) {
            got = QueryFlow2(d, s, deadline);
            if (got == Flow2::Silent || got == Flow2::Invalid) {
                Flow2 retry = QueryFlow2(d, s, deadline);
                if (retry == Flow2::Stock || Flow2Strength(retry) > Flow2Strength(got)) got = retry;
            }
        }
        if (got == Flow2::Stock) {
            g_flow2Stock.insert(collectionId);
            continue;
        }
        if (!bound && got != Flow2::Level && got != Flow2::NoReading) continue;
        s.outcome = Flow2Outcome(got);
        if (got == Flow2::Level) {
            StampBatteryReport(s);
            s.note.clear();
        }
        ctx.Add(s, vid, pid);
        if (!bound) break;
        handled.insert(c->transportId);
    }
}

std::wstring KeyboardName(const HidColl& c) {
    std::wstring name = HidProduct(c);
    const std::wstring suffix = L" 2.4G";
    if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        name.resize(name.size() - suffix.size());
    return name.empty() ? L"Wireless keyboard" : name;
}

}  // namespace

void PollSonix(PollContext& ctx) {
    for (const Dongle& m : kDongles) {
        if (ctx.IsClaimed(m.vid, m.pid)) continue;
        for (const HidColl* c : ctx.Find(m.vid, m.pid, [&m](const HidColl& c) {
                 return (m.iface < 0 || c.iface == m.iface) && c.page() == 0xFF60 && c.usage() == 0x0061 &&
                        c.outLen() == c.inLen() &&
                        (c.outLen() == 1 + kLen || (Is65Byte(m.vid, m.pid) && c.outLen() == 65));
             })) {
            HidDev d;
            if (!d.Open(*c)) continue;
            // The first request can go unanswered while the 2.4 GHz link wakes up; retry once.
            int level = QueryLevel(d);
            if (level < 0) level = QueryLevel(d);
            bool charging = false;
            if (m.vid == 0x0C45 && level <= 0) {
                int infoLevel = -1;
                if (QueryDeviceInfo(d, infoLevel, charging)) level = infoLevel;
            }
            if (level < 0) continue;
            DeviceStatus s;
            s.key = L"sonix:" + Hex4(m.vid) + L":" + Hex4(m.pid);
            s.name = KeyboardName(*c);
            s.kind = DeviceKind::Keyboard;
            s.via = L"2.4 GHz receiver";
            s.connected = level >= 1 && level <= 100;  // 0: keyboard off, out of range or in another mode
            if (s.connected) s.percent = level;
            s.charging = s.connected && charging;
            s.graceSec = 1800;  // keep the last value if a sleeping keyboard stops answering
            ctx.Add(s, m.vid, m.pid);
            break;
        }
    }
    PollFlow2Receiver(ctx);
}
