#pragma once
// iKF 2.4 GHz receiver (38B1:3411, iKF-V11 Pro) battery framing, from iKF Hub's HIDManager /
// ProtocolHandler and confirmed against the receiver:
//   query 64-byte output report on FF00:0001:
//     02 55 80 00 06 00 FF <seq> 02 FA 0C AA 00 ...
//   reply 64-byte input report (report ID 03):
//     03 55 80 00 08 00 FF <seq> 04 0C <percent> xx xx AA 00 ...
// 0xFA-prefixed commands answer asynchronously; payload key 0x0C carries the battery percentage
// in its second byte. The vendor app reads only that byte (no charging flag).
#include <cstddef>
#include <cstdint>

namespace Ikf {

constexpr std::uint8_t kReportIdOut = 0x02;
constexpr std::uint8_t kReportIdIn = 0x03;
constexpr std::size_t kReportLen = 64;
constexpr std::uint8_t kBatteryKey = 0x0C;

inline void BuildBatteryQuery(std::uint8_t* out, std::size_t size, std::uint8_t seq) {
    if (!out || size < kReportLen) return;
    for (std::size_t i = 0; i < size; ++i) out[i] = 0;
    const std::uint8_t frame[] = { kReportIdOut, 0x55, 0x80, 0x00, 0x06, 0x00, 0xFF, seq, 0x02, 0xFA, kBatteryKey, 0xAA };
    for (std::size_t i = 0; i < sizeof(frame); ++i) out[i] = frame[i];
}

// True when `data` is the answer to the 0xFA 0x0C battery query; sets percent (0..100).
inline bool DecodeBattery(const std::uint8_t* data, std::size_t size, int& percent) {
    if (!data || size < 12) return false;
    if (data[0] != kReportIdIn || data[1] != 0x55) return false;
    if ((data[2] & 0x80) == 0) return false;  // final chunk
    if (data[6] != 0xFF) return false;        // app frame header
    const int payloadLen = data[8];
    if (payloadLen < 2 || size < (std::size_t)(9 + payloadLen + 1)) return false;
    if (data[9 + payloadLen] != 0xAA) return false;
    if (data[9] != kBatteryKey) return false;
    if (data[10] > 100) return false;
    percent = data[10];
    return true;
}

}  // namespace Ikf
