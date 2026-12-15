// BEITONG (Betop) KP20 / BTP-KP20 (20BC:5128), KP40D / BTP-KP40D (20BC:515C) and
// KP40 / BTP-KP40B (20BC:5146 over the receiver, 20BC:5145 over the USB cable) controllers, XInput mode.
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
// The receiver answers without iControl's config mode, so no ping or mode change is needed.
// Other frames on the same collection (02 25 key state, 02 21 sync) only appear while iControl is
// open and are skipped.
// The KP40B (BTP-KP40B, 鲲鹏 40) dongle answers the same request and keeps the same reply layout
// (battery at byte 2, charge state at byte 4); kp40b.js reads both fields the same way. The receiver
// stays silent while no pad is paired to it, so a missing answer only means "pad asleep or unpaired".
// The official app also registers every product under the alternate vendor ID 20DD, which is polled too.
// Protocol: reverse engineered from BEITONG iControl 1.0.5 (kp20.js, kp40d.js) and USB traffic of a
// BTP-KP20 receiver; the cipher was confirmed against 32,000+ decoded bytes with no mismatch.
// The KP40D receiver has not been tested on real hardware; the KP40B receiver has (see 20BC:5146).
#include <map>

#include "drivers.h"

namespace {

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
const USHORT kKp40bDongle = 0x5146;
const USHORT kKp40bPad = 0x5145;  // KP40 / BTP-KP40B over its USB cable

const wchar_t* ReceiverName(USHORT pid) {
    switch (pid) {
    case kKp20Dongle: return L"BEITONG KP20";
    case kKp40dDongle: return L"BEITONG KP40D";
    case kKp40bDongle: return L"BEITONG KP40";
    case kKp40bPad: return L"BEITONG KP40";
    default: return nullptr;
    }
}

// Whether the previous poll got an answer from this receiver. The KP40B answers about one request in
// five, so a few attempts are needed while the pad is awake; a pad that is switched off stays quiet,
// and then a single short attempt keeps the poll fast.
std::map<USHORT, bool>& AnswerState() {
    static std::map<USHORT, bool> state;
    return state;
}

bool Answering(USHORT pid) {
    auto it = AnswerState().find(pid);
    return it != AnswerState().end() && it->second;
}

void SetAnswering(USHORT pid, bool on) { AnswerState()[pid] = on; }

}  // namespace

void PollBeitong(PollContext& ctx) {
    // The official app registers the same products under 20BC and, as an alternate, under 20DD, so a
    // firmware that re-enumerates with the other vendor ID stays supported.
    static const USHORT kVids[] = { 0x20BC, 0x20DD };
    for (USHORT vidWanted : kVids)
        for (auto [vid, pid] : ctx.Products(vidWanted)) {
            const wchar_t* name = ReceiverName(pid);
            if (!name) continue;
            for (const HidColl* c : ctx.Find(vid, pid, [](const HidColl& c) {
                     return c.page() == 0x00FF && c.usage() == 0x0003 && c.outLen() >= 3 && c.inLen() >= 5;
                 })) {
                HidDev d;
                if (!d.Open(*c)) continue;
                std::vector<BYTE> r;
                bool found = false;
                // The receiver answers only while the pad is awake, and even then it drops most
                // requests (measured: roughly one in five answered, the rest are 02 69 sync frames).
                // One absolute deadline, re-sending inside it; unrelated frames do not extend it.
                ULONGLONG deadline = GetTickCount64() + (Answering(pid) ? 3000 : 800);
                while ((LONGLONG)deadline - (LONGLONG)GetTickCount64() > 0) {
                    d.Flush();
                    if (!d.Write({ kReportId, Enc(kGetBaseInfo) })) break;
                    ULONGLONG window = GetTickCount64() + 700;
                    while ((LONGLONG)window - (LONGLONG)GetTickCount64() > 0) {
                        if (d.Read(r, 150) < 5) continue;
                        if (r[0] == kReportId && Dec(r[1]) == kGetBaseInfo) { found = true; break; }
                    }
                    if (found) break;
                }
                SetAnswering(pid, found);
                if (!found) {
                    // The receiver is plugged in (its vendor collection exists) but the pad is asleep or
                    // switched off, so it does not answer. Still report the device: the tray entry stays
                    // put and dims at the last known level instead of vanishing until the pad wakes up.
                    DeviceStatus s;
                    s.key = L"beitong:" + Hex4(pid);
                    s.name = name;
                    s.kind = DeviceKind::Gamepad;
                    s.via = pid == kKp40bPad ? L"USB" : L"2.4 GHz receiver";
                    s.percent = -1;
                    s.connected = true;
                    s.asleep = true;
                    s.graceSec = 3600;
                    ctx.Add(s, vid, pid);
                    break;
                }
                BYTE level = Dec(r[2]);
                if (level > 100) continue;
                DeviceStatus s;
                s.key = L"beitong:" + Hex4(pid);
                s.name = name;
                s.kind = DeviceKind::Gamepad;
                s.via = pid == kKp40bPad ? L"USB" : L"2.4 GHz receiver";
                // A short grace only covers a receiver that briefly drops off the bus; the "pad off"
                // case is handled above by reporting the device with no reading, so the entry never
                // has to be deleted to disappear.
                s.graceSec = 3600;
                s.percent = level;
                BYTE charge = Dec(r[4]);
                // kp40d.js and kp40b.js both keep only the low nibble of the charge state byte
                if (pid == kKp40dDongle || pid == kKp40bDongle || pid == kKp40bPad) charge &= 0x0F;
                s.charging = charge == 1;
                ctx.Add(s, vid, pid);
                break;
            }
        }
}
