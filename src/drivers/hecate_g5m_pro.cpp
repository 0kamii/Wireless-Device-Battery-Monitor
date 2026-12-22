// HECATE G5M PRO Dual 8K (35BB:D3F9 receiver, D3F8 USB). Unlike D3FB it has no Kysona report 08.
// A0 02 is the read-only device-info query also used by ml903_nearlink.cpp, with a different reply.
// Captured on firmware 2.2.0.0 and checked against HECATE Connect:
//   A1 02 ... [26] 02 25 01 50 02 26 01 01    80% on the receiver
//   A1 02 ... [26] 02 25 01 BC 02 26 01 03    charging over USB, no live percentage
//   A1 02 ... [26] 02 25 01 64 02 26 01 03    fully charged, still on USB
#include "drivers.h"
#include "hecate_g5m_pro.h"
#include "ask.h"

void PollHecateG5mPro(PollContext& ctx) {
    constexpr USHORT vid = 0x35BB, cable = 0xD3F8, receiver = 0xD3F9;
    auto status = [](const HidColl& c) {
        return c.page() == 0xFFA0 && c.usage() == 0x0002 && c.inLen() == 64 && c.outLen() == 64;
    };
    // The receiver stays enumerated but stops answering when the cable is plugged in.
    // Try USB first and keep one stable key across both links.
    DeviceStatus s;
    USHORT link = 0;
    for (USHORT pid : { cable, receiver }) {
        if (ctx.IsClaimed(vid, pid)) continue;
        auto colls = ctx.Find(vid, pid, status);
        if (colls.empty()) continue;
        ctx.Claim(vid, pid);
        if (link && !s.asleep) break;
        HidDev d;
        if (!d.Open(*colls.front())) continue;
        link = pid;
        s.asleep = !AskHid(d, { 0xA0, 0x02 }, pid == cable ? 250 : 500, [&](const std::vector<BYTE>& r) {
            if (r.size() != 64 || r[0] != 0xA1 || r[1] != 0x02 ||
                r[26] != 0x02 || r[27] != 0x25 || r[28] != 1)
                return false;
            bool usb = pid == cable && r[30] == 0x02 && r[31] == 0x26 && r[32] == 1 && r[33] == 3;
            if (r[29] <= 100) {
                if (pid == cable && r[29] == 100 && !usb) return false;
                s.percent = r[29];
                s.full = usb && s.percent == 100;
                return true;
            }
            if (!usb || r[29] != 0xBC) return false;
            s.charging = true;
            s.levelText = L"charging";
            return true;
        });
    }
    if (!link) return;
    static thread_local hecate::Dual8kReconnect reconnect;
    reconnect.Check(s, link == cable, PlatNowMs());
    s.key = L"hecate:g5mpro:dual8k";
    s.name = L"HECATE G5M PRO Dual 8K";
    s.kind = DeviceKind::Mouse;
    s.via = link == cable ? L"USB cable" : L"2.4 GHz receiver";
    s.graceSec = 1800;
    ctx.Add(s, vid, link);
}
