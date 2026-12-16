#pragma once
// SCUF "Blitzwave" transport (SCUF Nemesis Pro / Nemesis Pro 8K and its PC Wireless Performance Dongle).
// Header-only so the framing can be unit tested without a device.
//
// Frame:  <hdr0> <hdr1> COBS(<cmd u16 LE> <payload...> <crc16 LE>) 00
//   hdr0 = version(0) | source << 2 | dest << 5      hdr1 = pipe | session << 4
//   crc  = CRC-16/CCITT-FALSE (init FFFF, poly 1021) over hdr0 hdr1 cmd payload
// Hosts: 2 = host on the controller's own USB cable, 3 = host on the dongle.
// Devices: 4 = controller, 5 = dongle.  Pipes: 1 command, 2 reply, 3 notification.
// A reply carries <cmd u16> <status u8> <data...>; status 0 = ok, 2 = invalid session, 3 = unsupported,
// 5 = not connected.
// Protocol: SCUF Nemesis Pro Companion App (gambit-hid-pool.js), confirmed on 1B1C:3A42.
#include <cstdint>
#include <vector>

namespace scuf {

constexpr uint8_t kHostCable = 2, kHostDongle = 3;
constexpr uint8_t kController = 4, kDongle = 5;
constexpr uint8_t kPipeCommand = 1, kPipeReply = 2, kPipeNotification = 3;

inline uint16_t Crc16(const uint8_t* d, size_t n) {
    unsigned crc = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= (unsigned)d[i] << 8;
        for (int j = 0; j < 8; j++) crc = (crc & 0x8000) ? ((crc << 1) ^ 0x1021) & 0xFFFF : (crc << 1) & 0xFFFF;
    }
    return (uint16_t)crc;
}

inline std::vector<uint8_t> CobsEncode(const std::vector<uint8_t>& in) {
    std::vector<uint8_t> out{ 0 };
    size_t code = 0;
    uint8_t dist = 1;
    for (uint8_t b : in) {
        if (b == 0) { out[code] = dist; code = out.size(); out.push_back(0); dist = 1; continue; }
        out.push_back(b);
        if (++dist == 0xFF) { out[code] = dist; code = out.size(); out.push_back(0); dist = 1; }
    }
    out[code] = dist;
    return out;
}

inline bool CobsDecode(const uint8_t* in, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    size_t i = 0;
    while (i < n) {
        uint8_t code = in[i++];
        if (code == 0) break;
        for (int j = 1; j < code; j++) {
            if (i >= n) return false;
            out.push_back(in[i++]);
        }
        if (code < 0xFF && i < n) out.push_back(0);
    }
    return true;
}

inline std::vector<uint8_t> BuildFrame(uint8_t source, uint8_t dest, uint8_t pipe, uint8_t session, uint16_t cmd,
                                       const std::vector<uint8_t>& payload = {}) {
    uint8_t h0 = (uint8_t)(((source & 7) << 2) | ((dest & 7) << 5));
    uint8_t h1 = (uint8_t)((pipe & 15) | ((session & 15) << 4));
    std::vector<uint8_t> crcIn{ h0, h1, (uint8_t)(cmd & 0xFF), (uint8_t)(cmd >> 8) };
    crcIn.insert(crcIn.end(), payload.begin(), payload.end());
    uint16_t crc = Crc16(crcIn.data(), crcIn.size());
    std::vector<uint8_t> body(crcIn.begin() + 2, crcIn.end());
    body.push_back((uint8_t)(crc & 0xFF));
    body.push_back((uint8_t)(crc >> 8));
    std::vector<uint8_t> f{ h0, h1 };
    auto enc = CobsEncode(body);
    f.insert(f.end(), enc.begin(), enc.end());
    f.push_back(0);
    return f;
}

inline bool LooksLikeHeader(const uint8_t* d, size_t n) {
    if (n < 2) return false;
    unsigned src = (d[0] >> 2) & 7, dst = (d[0] >> 5) & 7, pipe = d[1] & 15;
    return (d[0] & 3) == 0 && src >= 1 && src <= 5 && dst >= 1 && dst <= 5 && pipe >= 1 && pipe <= 3;
}

struct Reply {
    uint8_t source = 0, dest = 0, pipe = 0, session = 0;
    uint16_t cmd = 0;
    uint8_t status = 0xFF;
    std::vector<uint8_t> data;  // after cmd and status
};

// Parses one single-report frame (an input report with any report ID byte already removed, or still
// present as 01 / 03 in front). Multi-report replies are not needed for the commands used here.
inline bool ParseFrame(const uint8_t* d, size_t n, Reply& r) {
    if (n >= 3 && (d[0] == 0x01 || d[0] == 0x03) && LooksLikeHeader(d + 1, n - 1)) { d++; n--; }
    if (!LooksLikeHeader(d, n)) return false;
    size_t end = 2;
    while (end < n && d[end] != 0) end++;
    if (end >= n) return false;  // no terminator in this report
    std::vector<uint8_t> dec;
    if (!CobsDecode(d + 2, end - 2, dec) || dec.size() < 4) return false;
    size_t len = dec.size() - 2;
    uint16_t crcGot = (uint16_t)(dec[len] | (dec[len + 1] << 8));
    std::vector<uint8_t> chk{ d[0], d[1] };
    chk.insert(chk.end(), dec.begin(), dec.begin() + len);
    if (Crc16(chk.data(), chk.size()) != crcGot) return false;
    r.source = (d[0] >> 2) & 7;
    r.dest = (d[0] >> 5) & 7;
    r.pipe = d[1] & 15;
    r.session = (d[1] >> 4) & 15;
    r.cmd = (uint16_t)(dec[0] | (dec[1] << 8));
    r.status = len >= 3 ? dec[2] : 0xFF;
    r.data.assign(dec.begin() + (len >= 3 ? 3 : len), dec.begin() + len);
    return true;
}

}  // namespace scuf
