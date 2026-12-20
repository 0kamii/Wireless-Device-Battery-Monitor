#include "../src/drivers/gamesir_ble_protocol.h"

#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    // 19-byte base-info packet: MAC, versions, build date, battery last.
    std::vector<std::uint8_t> p(19, 0x11);
    GameSirBle::Reading r;

    p[18] = 73;
    assert(GameSirBle::Parse(p.data(), p.size(), r) && r.percent == 73 && !r.charging);

    p[18] = 0xFF;  // charging: no level
    assert(GameSirBle::Parse(p.data(), p.size(), r) && r.percent == -1 && r.charging);

    p[18] = 101;   // not a battery value
    assert(!GameSirBle::Parse(p.data(), p.size(), r));

    // Some firmwares prefix the packet with C9.
    std::vector<std::uint8_t> q(20, 0x22);
    q[0] = 0xC9;
    q[19] = 40;
    assert(GameSirBle::Parse(q.data(), q.size(), r) && r.percent == 40);

    // Other notifications (wrong length, or 20 bytes without the prefix) are ignored.
    q[0] = 0x00;
    assert(!GameSirBle::Parse(q.data(), q.size(), r));
    assert(!GameSirBle::Parse(p.data(), 2, r));

    // Hardware capture from GameSir G8+ (BLE 0x8650 / 0x865F, reply to 01 01): 0x3B = 59%.
    const std::uint8_t g8[] = {
        0xA0, 0x5A, 0x59, 0x3E, 0x0A, 0xF9, 0x00, 0x01, 0x00, 0x05,
        0x0C, 0x02, 0xE8, 0x07, 0x05, 0x16, 0x00, 0x01, 0x3B
    };
    assert(GameSirBle::Parse(g8, sizeof(g8), r) && r.percent == 59 && !r.charging);

    std::puts("gamesir_ble_protocol_test: ok");
    return 0;
}
