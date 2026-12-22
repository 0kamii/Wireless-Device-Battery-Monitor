// IO by Red Square Graphite 2 Pro Wireless on its 2.4 GHz receiver (JieLi 4C4A:4155, bcdDevice
// 0x0012). The receiver exposes a 64-byte feature-report mailbox on FF22:0001 (mi_00/col02) that
// tunnels commands to the headset MCU (Actions ZS303AH) over the 2.4 GHz link:
//   AA 01                     -> identity reply: aa 01 00 00 03 09 ff 25 12 04 17 08
//   AA 03 <len> <addr b0..b3> -> read headset RAM; reply: aa 03 <len> <data...>  (len <= 58)
// SetFeature posts the request, GetFeature returns the current 64-byte reply buffer; a round trip
// takes ~250 ms over the wireless link.
//
// The headset's batadc driver state sits at 0x0100A078:
//   +0x142  charger status (0 on battery, 1 charging)
//   +0x160  battery voltage in mV (u16)
//   +0x1D5  percentage cached by the firmware (u8), derived from the voltage via a coarse table
// and the pointer at 0x0100F9F8 must point at the battery module struct 0x0100F9C0.
// Only reads are sent. The same VID:PID is used by the Logitech G435 on a JieLi receiver, so the
// device is only claimed once the headset answers the mailbox handshake.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

constexpr USHORT kVid = 0x4C4A, kPid = 0x4155, kReceiverVersion = 0x0012;
constexpr DWORD kBatteryState = 0x0100A078;
constexpr DWORD kChargerStatusOffset = 0x142;
constexpr DWORD kVoltageOffset = 0x160;
constexpr DWORD kPercentOffset = 0x1D5;
constexpr DWORD kModulePointerAddress = 0x0100F9F8;
constexpr DWORD kExpectedModulePointer = 0x0100F9C0;
constexpr int kMaxRead = 58;

bool IsGraphiteCollection(const HidColl& c) {
    return c.version == kReceiverVersion && c.page() == 0xFF22 && c.usage() == 0x0001 &&
           c.featLen() == 64;
}

struct HeadsetBattery {
    int percent = -1;
    int millivolts = 0;
    bool charging = false;
};

// Waits for the mailbox reply buffer to hold an answer to the request just posted. A stale reply
// from the previous poll has the same shape and is harmless: every address is read at the same
// length, so old data is only ever returned when the MCU did not answer in time.
bool WaitReply(HidDev& d, BYTE cmd, BYTE len, std::vector<BYTE>& reply) {
    for (int waited = 0; waited <= 600; waited += 10) {
        Sleep(10);
        std::vector<BYTE> r;
        if (!d.GetFeature(0xAA, r) || r.size() != 64) continue;
        if (r[0] == 0xAA && r[1] == cmd && r[2] == len) {
            reply = std::move(r);
            return true;
        }
    }
    return false;
}

std::vector<BYTE> MemoryRequest(DWORD address, BYTE len) {
    std::vector<BYTE> request(64, 0);
    request[0] = 0xAA;
    request[1] = 0x03;
    request[3] = 0x01;
    request[4] = len;
    request[5] = (BYTE)(address >> 24);
    request[6] = (BYTE)(address >> 16);
    request[7] = (BYTE)(address >> 8);
    request[8] = (BYTE)address;
    return request;
}

bool ReadMemory(HidDev& d, DWORD address, BYTE len, std::vector<BYTE>& out) {
    if (len == 0 || len > kMaxRead) return false;
    if (!d.SetFeature(MemoryRequest(address, len))) return false;
    std::vector<BYTE> reply;
    if (!WaitReply(d, 0x03, len, reply)) return false;
    out.assign(reply.begin() + 3, reply.begin() + 3 + len);
    return true;
}

// The headset firmware's battery level table (function at 0x100254A4), used when the cached
// percentage byte cannot be read.
int PercentFromVoltage(int mv) {
    if (mv > 4049) return 100;
    if (mv >= 3960) return 90;
    if (mv >= 3890) return 80;
    if (mv >= 3810) return 70;
    if (mv >= 3760) return 60;
    if (mv >= 3700) return 50;
    if (mv >= 3630) return 40;
    if (mv >= 3530) return 30;
    if (mv >= 3360) return 20;
    return 10;
}

bool ReadBattery(const HidColl& c, HeadsetBattery& out) {
    HidDev d;
    if (!d.OpenFeatureOnly(c)) return false;

    std::vector<BYTE> request(64, 0);
    request[0] = 0xAA;
    request[1] = 0x01;
    if (!d.SetFeature(request)) return false;
    std::vector<BYTE> reply;
    if (!WaitReply(d, 0x01, 0x00, reply)) return false;

    std::vector<BYTE> raw;
    if (!ReadMemory(d, kModulePointerAddress, 4, raw) || raw.size() != 4) return false;
    DWORD pointer = (DWORD)raw[0] | ((DWORD)raw[1] << 8) | ((DWORD)raw[2] << 16) | ((DWORD)raw[3] << 24);
    if (pointer != kExpectedModulePointer) return false;

    // Charger status and voltage are 30 bytes apart: read them in one mailbox round trip.
    const BYTE stateLen = (BYTE)(kVoltageOffset - kChargerStatusOffset + 2);
    if (!ReadMemory(d, kBatteryState + kChargerStatusOffset, stateLen, raw)) return false;
    out.charging = raw[0] == 1;
    const BYTE* volt = &raw[kVoltageOffset - kChargerStatusOffset];
    out.millivolts = (int)volt[0] | ((int)volt[1] << 8);
    if (out.millivolts < 2000 || out.millivolts > 5000) return false;

    BYTE cached = 0xFF;
    if (ReadMemory(d, kBatteryState + kPercentOffset, 1, raw) && !raw.empty()) cached = raw[0];
    out.percent = cached <= 100 ? (int)cached : PercentFromVoltage(out.millivolts);
    return true;
}

}  // namespace

void PollGraphite(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kPid)) return;

    for (const HidColl* c : ctx.Find(kVid, kPid, IsGraphiteCollection)) {
        HeadsetBattery battery;
        if (!ReadBattery(*c, battery)) continue;

        DeviceStatus s;
        s.key = L"graphite:4155";
        s.name = L"IO Graphite 2 Pro Wireless";
        s.kind = DeviceKind::Headset;
        s.via = L"2.4 GHz receiver";
        s.percent = battery.percent;
        s.millivolts = battery.millivolts;
        s.charging = battery.charging;
        ctx.Add(s, kVid, kPid);
        return;
    }
}
