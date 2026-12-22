// GAMEBOOSTER GB-WM18W ("GAMEBOOSTER INFERNO GAMING MOUSE", product string "G75") on its 2.4 GHz
// receiver (36A4:4001) or its USB cable, where the mouse shows up as B6A4:4000; both hardware-tested.
// The vendor app lists 4000 / 4001 under both vendor ids, so 36A4:4000 and B6A4:4001 are matched too
// (untested).
// Protocol read from the vendor app (Gamebooster_Inferno_Gaming_Mouse.exe 1.0, its HID transport and
// battery poll), then confirmed on a GB-WM18W on the receiver (issue #4261):
//   vendor collection FF01:0001 (interface 2), feature report 06, 41 bytes. FF00:0001 next to it only
//   carries input reports and is not used here.
//   request: SET_FEATURE [06 00 00 cmd seq arg valLo valHi len data..]; the battery query is
//            cmd 81 (read), arg 0, val 0, len 3: [06 00 00 81 seq 00 00 00 03 00 ..]
//   reply:   GET_FEATURE 06 about 80 ms later: [06 00 00 81 seq 00 00 00 03 b9 b10 b11 ..]
//            (captured on the receiver: 06 00 00 81 01 00 00 00 03 01 64 03 00 ..,
//             on the receiver while charging from a USB charger: 06 00 00 81 01 00 00 00 03 01 e4 03 00 ..,
//             on the cable while charging: 06 00 00 81 01 00 00 00 03 00 e4 03 00 ..)
//            byte 8 (len) is 0 until the answer is there; the vendor app retries up to 5 times.
//            b9: 1 while the mouse is linked to the receiver (the vendor app shows "not connected" when it
//                is 0 or when no answer comes); 0 on the cable, where the vendor app ignores it,
//            b10: bit 7 = charging, bits 0..6 = battery percent (clamped to 100),
//            b11: not battery related.
//            While the mouse sleeps (seen after a few minutes idle) or is switched off, the receiver answers
//            every request with report 06 and nothing else (all zero, not even the command echo); the vendor
//            app then shows "not connected". That is reported as asleep, so the last level stays.
// Read-only: command 81 only reads the status; the 0x0X commands that write settings are never sent.
#include "drivers.h"

namespace {

constexpr USHORT kVids[] = { 0x36A4, 0xB6A4 };
constexpr USHORT kPidCable = 0x4000;
constexpr USHORT kPidReceiver = 0x4001;
constexpr BYTE kReport = 0x06;
constexpr BYTE kCmdStatus = 0x81;
constexpr int kFeatLen = 41;

BYTE g_seq = 0;

enum class Reply { None, Silent, Status };

// Status: the mouse answered and link / level hold the reply bytes 9 and 10. Silent: only the receiver's
// empty report came back (mouse asleep or off). None: nothing of this protocol answered.
Reply QueryStatus(HidDev& d, BYTE& link, BYTE& level)
{
    Reply result = Reply::None;
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (++g_seq == 0) g_seq = 1;
        std::vector<BYTE> req(kFeatLen, 0);
        req[0] = kReport;
        req[3] = kCmdStatus;
        req[4] = g_seq;
        req[8] = 3;
        if (!d.SetFeature(req)) return result;
        Sleep(80);
        std::vector<BYTE> r;
        if (!d.GetFeature(kReport, r) || r.size() < 12 || r[0] != kReport) continue;
        if (r[3] == 0 && r[8] == 0) {
            bool empty = true;
            for (size_t i = 1; i < r.size(); ++i) empty = empty && r[i] == 0;
            if (empty) result = Reply::Silent;
            continue;
        }
        if (r[3] != kCmdStatus || r[4] != g_seq || r[8] == 0) continue;
        link = r[9];
        level = r[10];
        return Reply::Status;
    }
    return result;
}

}  // namespace

void PollGamebooster(PollContext& ctx)
{
    for (USHORT vid : kVids) {
        for (USHORT pid : { kPidReceiver, kPidCable }) {
            if (ctx.IsClaimed(vid, pid)) continue;
            for (const HidColl* c : ctx.Find(vid, pid, [](const HidColl& c) {
                     return c.page() == 0xFF01 && c.usage() == 0x0001 && c.featLen() == kFeatLen;
                 })) {
                HidDev d;
                if (!d.OpenFeatureOnly(*c)) continue;
                BYTE link = 0, level = 0;
                const Reply reply = QueryStatus(d, link, level);
                if (reply == Reply::None) continue;

                const bool cable = pid == kPidCable;
                DeviceStatus s;
                s.key = L"gamebooster:" + Hex4(vid) + L":" + Hex4(pid);
                s.name = L"GAMEBOOSTER GB-WM18W";
                s.kind = DeviceKind::Mouse;
                s.via = cable ? L"USB cable" : L"2.4 GHz receiver";
                if (reply == Reply::Silent) {
                    s.asleep = true;
                } else if (!cable && link == 0) {
                    s.connected = false;
                } else {
                    s.percent = Clamp100(level & 0x7F);
                    s.charging = (level & 0x80) != 0;
                }
                ctx.Add(s, vid, pid);
                break;
            }
        }
    }
}
