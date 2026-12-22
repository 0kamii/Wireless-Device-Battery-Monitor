// Thunderobot ML903 NearLink (369B:0024), hardware-tested.
//
// Read-only battery query on FFA0:0002:
//   Output: A0 02 followed by 62 zero bytes (64 bytes total).
//   Input:  A1 02 ... 02 25 <percentage> ...
//
// Verified on a real ML903 connected through NearLink (StarFlash):
// three consecutive queries returned 73%.
//
// The response byte at offset 22 is the battery percentage.
// Other undocumented response fields are intentionally ignored.
// Protocol identified by capturing the official Thunderobot software's
// read-only HID communication with a real ML903 NearLink receiver.

#include "drivers.h"
#include "family_readers.h"

namespace {

constexpr USHORT kVid = 0x369B;
constexpr USHORT kPids[] = { 0x0024, 0x0114, 0x0134 };
constexpr USHORT kUsagePage = 0xFFA0;
constexpr USHORT kUsage = 0x0002;
constexpr size_t kReportLength = 64;
constexpr int kTimeoutMs = 1000;

bool QueryMl903Battery(const HidColl& c, int& percent) {
    HidDev d;
    if (!d.Open(c)) return false;

    d.Flush();

    // A0 02 + 62 zero bytes: the only command verified on ML903 hardware.
    std::vector<BYTE> request(kReportLength, 0);
    request[0] = 0xA0;
    request[1] = 0x02;

    std::vector<BYTE> reply;
    bool written = false;
    int n = d.WriteAndRead(request, reply, kTimeoutMs, &written);

    if (!written || n != static_cast<int>(kReportLength) ||
        reply.size() != kReportLength)
        return false;

    // Validate the response header and the battery field marker.
    if (reply[0] != 0xA1 || reply[1] != 0x02 ||
        reply[20] != 0x02 || reply[21] != 0x25 ||
        reply[22] > 100)
        return false;

    percent = reply[22];
    return true;
}

}  // namespace

// Other mice on the same NearLink collection (known_receivers.cpp). Their 8K receivers take 256-byte requests; the
// reply is found by its A1 02 header and the 02 25 marker in front of the level, as on the ML903. VGN's client reads
// the same item (command 2, item 25h) on its Falcon3 / F1 V2 Extreme receivers (vgn_protocol.cpp).
bool NearLinkQueryBattery(const HidColl& c, int& percent) {
    HidDev d;
    if (!d.Open(c)) return false;
    d.Flush();
    std::vector<BYTE> request(c.outLen(), 0);
    request[0] = 0xA0;
    request[1] = 0x02;
    if (!d.Write(request)) return false;
    const ULONGLONG end = GetTickCount64() + kTimeoutMs;
    std::vector<BYTE> r;
    for (;;) {
        const LONGLONG left = (LONGLONG)end - (LONGLONG)GetTickCount64();
        if (left <= 0 || d.Read(r, (int)left) < 0) return false;
        if (r.size() < 23 || r[0] != 0xA1 || r[1] != 0x02 || r[20] != 0x02 || r[21] != 0x25) continue;
        if (r[22] < 1 || r[22] > 100) return false;
        percent = r[22];
        return true;
    }
}

void PollMl903Nearlink(PollContext& ctx) {
    for (USHORT pid : kPids) {
        if (ctx.IsClaimed(kVid, pid)) continue;

        for (const HidColl* c : ctx.Find(kVid, pid, [](const HidColl& c) {
                 return c.page() == kUsagePage &&
                        c.usage() == kUsage &&
                        c.inLen() == kReportLength &&
                        c.outLen() == kReportLength;
             })) {

            DeviceStatus s;
            s.key = pid == 0x0024 ? std::wstring(L"thunderobot:ml903:nearlink")  // keeps saved settings
                                    : L"thunderobot:ml903:nearlink:" + Hex4(pid);
            s.name = L"Thunderobot ML903";
            s.kind = DeviceKind::Mouse;
            s.via = L"NearLink receiver";
            s.asleep = true;
            s.graceSec = 1800;

            int percent = -1;
            if (QueryMl903Battery(*c, percent)) {
                s.percent = percent;
                s.asleep = false;
            }

            // Keep the device registered even if it is temporarily asleep
            // or does not answer. BatteryHub can retain its previous reading.
            ctx.Add(s, kVid, pid);
            break;
        }
    }
}
