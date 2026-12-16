// SCUF Blitzwave framing: requests captured from a working exchange with a 1B1C:3A42 dongle.
#include "../src/drivers/scuf_protocol.h"

#include <cstdio>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

int main() {
    // Session request to the dongle (host 3 -> device 5, token 44332211); the dongle answered it.
    CHECK((scuf::BuildFrame(3, 5, 1, 0, 0, { 0x11, 0x22, 0x33, 0x44 }) ==
           std::vector<uint8_t>{ 0xAC, 0x01, 0x01, 0x01, 0x07, 0x11, 0x22, 0x33, 0x44, 0x32, 0xC3, 0x00 }));
    // Battery status (cmd 29) in session 1, to the dongle and to the controller behind it.
    CHECK((scuf::BuildFrame(3, 5, 1, 1, 29) == std::vector<uint8_t>{ 0xAC, 0x11, 0x02, 0x1D, 0x03, 0xF8, 0x20, 0x00 }));
    CHECK((scuf::BuildFrame(3, 4, 1, 1, 29) == std::vector<uint8_t>{ 0x8C, 0x11, 0x02, 0x1D, 0x03, 0xB6, 0x17, 0x00 }));
    // Release session 1.
    CHECK((scuf::BuildFrame(3, 5, 1, 1, 1, { 1 }) == std::vector<uint8_t>{ 0xAC, 0x11, 0x02, 0x01, 0x04, 0x01, 0x41, 0xFA, 0x00 }));

    // A battery reply from the controller: 85 %, charging, read with report ID 01 in front and padding after.
    auto f = scuf::BuildFrame(4, 3, 2, 1, 29, { 0x00, 85, 1 });
    std::vector<uint8_t> report{ 0x01 };
    report.insert(report.end(), f.begin(), f.end());
    report.resize(65, 0);
    scuf::Reply r;
    CHECK(scuf::ParseFrame(report.data(), report.size(), r));
    CHECK(r.source == 4 && r.dest == 3 && r.pipe == 2 && r.session == 1);
    CHECK(r.cmd == 29 && r.status == 0);
    CHECK(r.data.size() == 2 && r.data[0] == 85 && r.data[1] == 1);

    // The same reply without the report ID byte (as HidDev::Read returns ID-0 reports).
    CHECK(scuf::ParseFrame(f.data(), f.size(), r) && r.data[0] == 85);

    // A corrupted CRC is rejected.
    auto bad = f;
    bad[bad.size() - 2] ^= 0x55;
    CHECK(!scuf::ParseFrame(bad.data(), bad.size(), r));

    // Zero bytes inside the payload survive COBS (level 0, not charging).
    auto z = scuf::BuildFrame(4, 3, 2, 3, 29, { 0x00, 0x00, 0x00 });
    CHECK(scuf::ParseFrame(z.data(), z.size(), r) && r.session == 3 && r.data.size() == 2 && r.data[0] == 0 && r.data[1] == 0);

    // Unsupported-command reply the dongle sent for cmd 29: status 3, no data.
    auto u = scuf::BuildFrame(5, 3, 2, 1, 29, { 0x03 });
    CHECK(scuf::ParseFrame(u.data(), u.size(), r) && r.status == 3 && r.data.empty());

    if (failures) return 1;
    std::printf("scuf_protocol_test: all passed\n");
    return 0;
}
