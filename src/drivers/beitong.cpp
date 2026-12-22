// BEITONG (Betop) KP20 / BTP-KP20 (20BC:5128), KP40D / BTP-KP40D (20BC:515C) and KP40 / BTP-KP40B
// (20BC:5146) controllers on their 2.4 GHz receivers, and the KP40 on its USB cable (20BC:5145), XInput mode.
// XInput reports the receiver as a wired pad, so the battery is read from the vendor collection
// (usage page 00FF, usage 0003, 64-byte reports with report ID 02) using the same "get base info"
// request BEITONG iControl sends when its home page shows the battery.
//
// Every byte after the report ID is scrambled in both directions with a fixed nibble cipher:
//   enc(x) = S[x >> 4] << 4 | ((x & 0x0F) ^ 0x08),  S = 0 A 6 F 1 C 2 9 E 3 7 D 4 B 5 8
// Zero padding after the payload is sent as plain zeros.
//   Request (plain): 02 15                       -> on the wire: 02 AD 00 00 ...
//   Reply   (plain): 02 15 <battery 0..100> 00 <charge state>
// The KP40D page (kp40d.js, DONGLE_PID 0x515c) sends the same request with the same report ID and
// config channel and parses the reply the same way, except it keeps only the low nibble of the
// charge state byte.
// The KP40B receiver (kp40b.js) answers the same request with the same layout, but only about one request in
// five and only while the pad is awake, so the request is repeated within one deadline. The official app also
// lists the KP40B under the alternate vendor id 20DD.
// The receiver answers without iControl's config mode, so no ping or mode change is needed.
// Other frames on the same collection (02 25 key state, 02 21 sync) only appear while iControl is
// open and are skipped.
// Protocol: reverse engineered from BEITONG iControl 1.0.5 (kp20.js, kp40d.js) and USB traffic of a
// BTP-KP20 receiver; the cipher was confirmed against 32,000+ decoded bytes with no mismatch.
// The KP40D receiver has not been tested on real hardware.
#include "drivers.h"

#include <algorithm>
#include <map>

namespace {

const USHORT kVid = 0x20BC;
const BYTE kReportId = 0x02;
const BYTE kGetBaseInfo = 0x15;  // command 5 (status), sub-command 1 (base info)

const BYTE kNibble[16] = { 0x0, 0xA, 0x6, 0xF, 0x1, 0xC, 0x2, 0x9, 0xE, 0x3, 0x7, 0xD, 0x4, 0xB, 0x5, 0x8 };

BYTE Enc(BYTE x) { return (BYTE)((kNibble[x >> 4] << 4) | ((x & 0x0F) ^ 0x08)); }

BYTE Dec(BYTE x) {
    BYTE hi = 0;
    for (BYTE i = 0; i < 16; i++)
        if (kNibble[i] == (x >> 4)) hi = i;
    return (BYTE)((hi << 4) | ((x & 0x0F) ^ 0x08));
}

const USHORT kKp20Dongle = 0x5128;
const USHORT kKp40dDongle = 0x515C;
// BTP-KP70A on its "BTP-KP70A XINPUT DONGLE": the same request and reply, but in plain text (no cipher).
// Measured on a KP70 by a user (as-shipped firmware, Windows 11); the
// channel is also described in a KP70 write-up (nekotail.moe, "betop-kp70-nte-protocol"). While the dongle
// starts up it shows as 20DD:5130, which does not answer and is left alone.
const USHORT kKp70Dongle = 0x5130;
const USHORT kKp40bDongle = 0x5146;
const USHORT kKp40bCable = 0x5145;  // untested
const USHORT kAltVid = 0x20DD;      // KP40B only: 20DD:5130 is the KP70 dongle starting up

const wchar_t* ReceiverName(USHORT pid) {
    switch (pid) {
    case kKp20Dongle: return L"BEITONG KP20";
    case kKp40dDongle: return L"BEITONG KP40D";
    case kKp70Dongle: return L"BEITONG KP70";
    case kKp40bDongle:
    case kKp40bCable: return L"BEITONG KP40";
    default: return nullptr;
    }
}

// Whether the last poll got an answer: an awake KP40B gets the long deadline, a switched-off one a short one.
// Has an entry only for receivers whose pad answered in this session.
std::map<USHORT, bool> g_answering;

}  // namespace

void PollBeitong(PollContext& ctx) {
    auto products = ctx.Products(kVid);
    for (auto product : ctx.Products(kAltVid))
        if (product.second == kKp40bDongle || product.second == kKp40bCable) products.push_back(product);
    for (auto [vid, pid] : products) {
        const wchar_t* name = ReceiverName(pid);
        if (!name) continue;
        for (const HidColl* c : ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.page() == 0x00FF && c.usage() == 0x0003 && c.outLen() >= 3 && c.inLen() >= 5;
             })) {
            HidDev d;
            if (!d.Open(*c)) continue;
            const bool plain = pid == kKp70Dongle;
            const bool kp40b = pid == kKp40bDongle || pid == kKp40bCable;
            auto dec = [plain](BYTE x) { return plain ? x : Dec(x); };
            std::vector<BYTE> r;
            bool found = false;
            auto answered = g_answering.find(pid);
            // One absolute deadline. The KP40B request is sent again within it; unrelated frames never extend it.
            const ULONGLONG end = GetTickCount64() + (kp40b && answered != g_answering.end() && answered->second ? 3000 : 800);
            do {
                d.Flush();
                if (!d.Write({ kReportId, plain ? kGetBaseInfo : Enc(kGetBaseInfo) })) break;
                const ULONGLONG window = kp40b ? std::min<ULONGLONG>(end, GetTickCount64() + 700) : end;
                while (!found && (LONGLONG)window - (LONGLONG)GetTickCount64() > 0) {
                    if (d.Read(r, kp40b ? 150 : 200) < 5) continue;
                    found = r[0] == kReportId && dec(r[1]) == kGetBaseInfo &&
                            (!plain || std::any_of(r.begin() + 2, r.end(), [](BYTE b) { return b != 0; }));  // not our request read back
                }
            } while (!found && (LONGLONG)end - (LONGLONG)GetTickCount64() > 0);
            if (found || answered != g_answering.end()) g_answering[pid] = found;
            DeviceStatus s;
            s.key = L"beitong:" + Hex4(pid);
            s.name = name;
            s.kind = DeviceKind::Gamepad;
            s.via = pid == kKp40bCable ? L"USB cable" : L"2.4 GHz receiver";
            if (!found) {
                // The receiver stays enumerated but silent while the pad is off. A pad read before stays listed,
                // dimmed at its last level (restored from the battery history after a restart).
                if (!g_answering.count(pid) && !ctx.SeenBefore(s.key)) continue;
                s.asleep = true;
                s.showLastBatteryOffline = true;
                ctx.Add(s, vid, pid);
                break;
            }
            BYTE level = dec(r[2]);
            if (level > 100) continue;
            s.percent = level;
            BYTE charge = dec(r[4]);
            if (pid == kKp40dDongle || kp40b || plain) charge &= 0x0F;  // kp40d.js and kp40b.js keep only the low nibble
            s.charging = charge == 1;
            ctx.Add(s, vid, pid);
            break;
        }
    }
}
