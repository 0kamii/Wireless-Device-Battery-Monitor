// Check the iKF-V11 Pro receiver framing against frames captured from the real dongle.
#include "../src/drivers/ikf_protocol.h"

#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    // Query built by BuildBatteryQuery matches the frame that got a battery reply from 38B1:3411.
    std::uint8_t q[Ikf::kReportLen];
    Ikf::BuildBatteryQuery(q, sizeof(q), 0);
    const std::uint8_t expected[] = { 0x02, 0x55, 0x80, 0x00, 0x06, 0x00, 0xFF, 0x00, 0x02, 0xFA, 0x0C, 0xAA };
    for (size_t i = 0; i < sizeof(expected); ++i) assert(q[i] == expected[i]);
    for (size_t i = sizeof(expected); i < sizeof(q); ++i) assert(q[i] == 0);
    Ikf::BuildBatteryQuery(q, sizeof(q), 7);
    assert(q[7] == 7);

    // Real replies: an intermediate 0xFE notice, then the 0x0C battery answer (90%).
    const std::uint8_t ack[] = { 0x03, 0x55, 0x80, 0x00, 0x05, 0x00, 0xFF, 0x00, 0x01, 0xFE, 0xAA };
    int percent = -1;
    assert(!Ikf::DecodeBattery(ack, sizeof(ack), percent));
    const std::uint8_t battery[] = { 0x03, 0x55, 0x80, 0x00, 0x08, 0x00, 0xFF, 0x00, 0x04, 0x0C, 0x5A, 0x00, 0x00, 0xAA, 0x00 };
    assert(Ikf::DecodeBattery(battery, sizeof(battery), percent));
    assert(percent == 90);

    // Boundary values and rejection cases.
    std::vector<std::uint8_t> r(battery, battery + sizeof(battery));
    r[10] = 0;
    assert(Ikf::DecodeBattery(r.data(), r.size(), percent) && percent == 0);
    r[10] = 100;
    assert(Ikf::DecodeBattery(r.data(), r.size(), percent) && percent == 100);
    r[10] = 101;  // out of range
    assert(!Ikf::DecodeBattery(r.data(), r.size(), percent));
    r[10] = 50;
    assert(!Ikf::DecodeBattery(r.data(), 11, percent));  // truncated
    r[0] = 0x02;  // output report id, not an input reply
    assert(!Ikf::DecodeBattery(r.data(), r.size(), percent));
    r[0] = 0x03;
    r[13] = 0x00;  // missing frame terminator
    assert(!Ikf::DecodeBattery(r.data(), r.size(), percent));

    std::printf("ikf_protocol_test: ok\n");
    return 0;
}
