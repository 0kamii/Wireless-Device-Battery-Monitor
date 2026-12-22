// HECATE G5 Max headset and MOJHON gamepads. Untested here.
#include "drivers.h"

#include "ask.h"

// HECATE G5 Max Wireless headset on its 2.4 GHz receiver (35BB:A00B) or USB cable (35BB:A211). Protocol
// captured from HECATE's software by a user and verified on the headset over both connections. Vendor collections FF02:0002 with 64-byte reports:
//   receiver  D0 35 BB 01 00 ...  ->  D0 35 BB 0A 00 01 LL CH
//   cable     E0 35 BB 01 00 ...  ->  E0 35 BB 07 00 01 LL CH     LL = level %, CH = charging
// The cable is asked first; both connections are one headset.
void PollHecateG5(PollContext& ctx) {
    constexpr USHORT kVid = 0x35BB;
    struct Link { USHORT pid; BYTE report, kind; const wchar_t* via; };
    for (const Link& l : { Link{ 0xA211, 0xE0, 0x07, L"USB cable" }, Link{ 0xA00B, 0xD0, 0x0A, L"2.4 GHz receiver" } }) {
        if (ctx.IsClaimed(kVid, l.pid)) continue;
        bool listed = false;
        for (const auto& o : ctx.out) listed |= o.key == L"hecate:g5max";
        if (listed) { ctx.Claim(kVid, l.pid); continue; }
        auto colls = ctx.Find(kVid, l.pid, [](const HidColl& c) {
            return c.page() == 0xFF02 && c.usage() == 0x0002 && c.inLen() == 64 && c.outLen() == 64;
        });
        if (colls.empty()) continue;
        DeviceStatus s;
        s.key = L"hecate:g5max";
        s.name = L"HECATE G5 Max";
        s.kind = DeviceKind::Headset;
        s.via = l.via;
        s.graceSec = 600;
        s.connected = false;
        for (const HidColl* c : colls) {
            HidDev d;
            if (!d.Open(*c)) continue;
            if (AskHid(d, { l.report, 0x35, 0xBB, 0x01 }, 800, [&](const std::vector<BYTE>& r) {
                    if (r.size() < 8 || r[0] != l.report || r[1] != 0x35 || r[2] != 0xBB || r[3] != l.kind || r[4] != 0x00 ||
                        r[5] != 0x01 || r[6] < 1 || r[6] > 100)
                        return false;
                    s.percent = r[6];
                    s.charging = r[7] != 0;
                    s.connected = true;
                    return true;
                }))
                break;
        }
        ctx.Add(s, kVid, l.pid);
    }
}

// MOJHON (BIGBIGWON) gamepads on their 2.4 GHz receiver or cable (E2B7:122C, e.g. Storm 2 / "GALE2"). Protocol
// from VigilWatt (MIT, github.com/evren-oct/vigil-watt, docs/hardware/brands/mojhon.md, from USB captures of
// the maker's app). Vendor collection FFAB, 64-byte frames (65 with report ID 0):
//   request  A5 04 04 SS             read register 04; SS = sum of the bytes before it
//   reply    A5 NN 04 LL CC .. SS    NN = frame length, LL = level %, CC = 01 charging
// The BLITZ 2 receiver (413D:2104) sends the same frames on FF7A:0001 (issue #4875, confirmed on hardware).
// No reply: the pad is off (the receiver stays enumerated).
static void PollMojhonPad(PollContext& ctx, USHORT vid, USHORT pid, USHORT page, const wchar_t* key, const wchar_t* name,
                          bool unproven = false) {
    if (ctx.IsClaimed(vid, pid)) return;
    auto colls = ctx.Find(vid, pid, [page](const HidColl& c) { return c.page() == page && c.inLen() == 65 && c.outLen() == 65; });
    if (colls.empty()) return;
    HidDev d;
    if (!d.Open(*colls[0])) return;
    DeviceStatus s;
    s.key = key;
    s.name = name;
    s.kind = DeviceKind::Gamepad;
    s.via = L"2.4 GHz receiver";
    s.graceSec = 300;
    s.connected = false;
    AskHid(d, { 0x00, 0xA5, 0x04, 0x04, 0xAD }, 800, [&](const std::vector<BYTE>& r) {
        if (r.size() < 2) return false;
        size_t len = r[1];
        if (r[0] != 0xA5 || len < 5 || len > r.size() || r[2] != 0x04 || r[3] > 100) return false;
        BYTE sum = 0;
        for (size_t i = 0; i + 1 < len; i++) sum = (BYTE)(sum + r[i]);
        if (sum != r[len - 1]) return false;
        s.percent = r[3];
        s.charging = len > 5 && r[4] == 0x01;
        s.connected = true;
        return true;
    });
    if (unproven && !s.connected) return;  // never answered: leave the id to the other readers
    ctx.Add(s, vid, pid);
}

void PollMojhon(PollContext& ctx) {
    PollMojhonPad(ctx, 0xE2B7, 0x122C, 0xFFAB, L"mojhon:122c", L"MOJHON gamepad");
    PollMojhonPad(ctx, 0x413D, 0x2104, 0xFF7A, L"mojhon:2104", L"MOJHON BLITZ 2");
    // The same collection as the BLITZ 2 (device requests, hardware untested).
    PollMojhonPad(ctx, 0x413D, 0x2204, 0xFF7A, L"mojhon:2204", L"MOJHON gamepad", true);
    PollMojhonPad(ctx, 0x413D, 0x2106, 0xFF7A, L"mojhon:2106", L"MOJHON gamepad", true);
    PollMojhonPad(ctx, 0x3537, 0x2106, 0xFF7A, L"mojhon:3537:2106", L"MOJHON gamepad", true);
}
