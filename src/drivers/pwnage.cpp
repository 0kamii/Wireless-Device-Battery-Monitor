// PUC Pro Symm 3 Wireless Mouse on its 2.4 GHz dongle (3662:2012, issue #4974).
// Protocol from Pwnage's official Drivers Hub web app (https://pwnage.com/pages/drivers-hub,
// hub-3.4.4.min.js): Symm 3 uses reportId 8 with input/output reports, makeCmdWithCrc and
// Command.BatteryLevel = 4. A USBPcap capture of this mouse answering the query confirmed the layout:
//   Collection FF02:0002 (interface 1, 17-byte input and output reports).
//   Command = 16 bytes after report ID 08: [cmd][00][addr hi][addr lo][00 x 11][crc],
//   crc = (85 - (sum of bytes 0..14 mod 256) - 8) mod 256.
//   Battery query cmd 04, addr 0:       08 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 49
//   Reply on the interrupt IN pipe:      08 04 00 00 00 02 28 00 0E CE 00 00 00 00 00 00 43
//   Reply layout: report 08, cmd 04, error 00, echoed addr 00 00, payload length 02,
//   percent (28 = 40%), charging (00 = not charging, 01 = charging), then checksum.
// The hub also lists a wired PID 2011; it is not added here because no wired device was tested.
#include "drivers.h"

namespace {

constexpr USHORT kVid = 0x3662;
constexpr USHORT kPid = 0x2012;
constexpr BYTE kReportId = 0x08;
constexpr BYTE kCmdBattery = 0x04;
constexpr int kTimeoutMs = 1000;

BYTE Checksum(const BYTE* p, size_t n) {
    unsigned sum = 0;
    for (size_t i = 0; i < n; ++i) sum += p[i];
    return (BYTE)((85 - (sum & 0xFF) - 8) & 0xFF);
}

bool IsBatteryCollection(const HidColl& c) {
    return c.iface == 1 && c.page() == 0xFF02 && c.usage() == 0x0002 && c.inLen() == 17 && c.outLen() == 17;
}

bool ParseBattery(const std::vector<BYTE>& r, int& percent, bool& charging) {
    if (r.size() != 17 || r[0] != kReportId || r[1] != kCmdBattery) return false;
    if (r[2] != 0 || r[3] != 0 || r[4] != 0) return false;  // error flag and echoed address
    if (r[5] != 2) return false;                              // payload length
    if (r[16] != Checksum(r.data() + 1, 15)) return false;
    if (r[6] > 100 || r[7] > 1) return false;
    percent = r[6];
    charging = r[7] != 0;
    return true;
}

bool ReadBattery(HidDev& d, int& percent, bool& charging) {
    std::vector<BYTE> req(17, 0);
    req[0] = kReportId;
    req[1] = kCmdBattery;  // bytes 2..15 stay zero: address 0, no payload
    req[16] = Checksum(req.data() + 1, 15);
    d.Flush();
    const ULONGLONG deadline = GetTickCount64() + kTimeoutMs;
    std::vector<BYTE> reply;
    int n = d.WriteAndRead(req, reply, kTimeoutMs);
    for (int count = 0; n > 0 && count < 32; ++count) {
        if (ParseBattery(reply, percent, charging)) return true;
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) break;
        n = d.Read(reply, static_cast<int>(deadline - now));
    }
    return false;
}

}  // namespace

void PollPwnage(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kPid)) return;
    for (const HidColl* c : ctx.Find(kVid, kPid, IsBatteryCollection)) {
        HidDev d;
        if (!d.Open(*c)) continue;
        int percent = -1;
        bool charging = false;
        if (!ReadBattery(d, percent, charging)) continue;  // asleep or off: keep the last reading
        DeviceStatus s;
        s.key = L"pwnage:" + Hex4(kPid);
        s.name = L"PUC Pro Symm 3 Wireless Mouse";
        s.kind = DeviceKind::Mouse;
        s.via = L"2.4 GHz receiver";
        s.percent = percent;
        s.charging = charging;
        s.graceSec = 1800;  // keep the last reading while the mouse sleeps
        ctx.Add(s, kVid, kPid);
        return;
    }
}
