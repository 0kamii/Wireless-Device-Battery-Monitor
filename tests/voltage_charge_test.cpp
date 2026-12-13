#include "../src/voltage_charge.h"
#include <cassert>
#include <cstdio>
using namespace voltage_charge;

int main() {
    constexpr std::uint64_t t0 = 1000000, min = 60000;
    const Curve none = Curve::None, prox = Curve::ProXWireless;

    // G HUB charging curve: 4.00 V on the charger is ~20%, not the 85% of the discharge curve
    assert(ProXChargingPercent(4001, false) == 20);
    assert(ProXChargingPercent(4078, false) == 50);
    assert(ProXChargingPercent(4274, false) == 87);
    assert(ProXChargingPercent(4257, true) == 90);
    assert(ProXChargingPercent(4211, true) == 99);
    assert(ProXChargingPercent(4300, true) == 87);
    assert(ProXChargingPercent(4100, true) == 100);

    // PRO X at 20%, cable in: discharge curve says 85%, shown follows the charging curve
    {
        State st;
        assert(Adjust(st, false, false, 20, 3690, prox, t0) == 20);
        assert(Adjust(st, true, false, 85, 3800, prox, t0 + min) == 20);   // voltage not up yet: idle level kept
        assert(Adjust(st, true, false, 85, 4001, prox, t0 + 3 * min) == 20);
        assert(Adjust(st, true, false, 92, 4078, prox, t0 + 60 * min) == 50);
        assert(Adjust(st, true, false, 91, 4070, prox, t0 + 61 * min) == 50);  // noise: never goes down
        assert(Adjust(st, true, false, 100, 4274, prox, t0 + 120 * min) == 87);
        // constant-voltage phase: voltage falls while the charge keeps rising
        assert(Adjust(st, true, false, 100, 4257, prox, t0 + 130 * min) == 90);
        assert(Adjust(st, true, false, 100, 4211, prox, t0 + 160 * min) == 99);
        assert(Adjust(st, true, true, 100, 4206, prox, t0 + 161 * min) == 100);  // full: at once
    }
    // 68% when plugged in, charging curve reads 71% at once: rises at most 1% a minute from 68
    {
        State st;
        Adjust(st, false, false, 68, 3830, prox, t0);
        int curve71 = 4168;
        assert(ProXChargingPercent(curve71, false) == 71);
        assert(Adjust(st, true, false, 95, curve71, prox, t0 + 30000) == 69);   // 68.5
        assert(Adjust(st, true, false, 95, curve71, prox, t0 + 60000) == 69);   // 69.0
        assert(Adjust(st, true, false, 95, curve71, prox, t0 + 120000) == 70);  // 70.0
        assert(Adjust(st, true, false, 95, curve71, prox, t0 + 180000) == 71);  // caught up
        assert(Adjust(st, true, false, 95, curve71, prox, t0 + 600000) == 71);
    }
    // near the peak without having passed it: still the rising side
    {
        State st;
        Adjust(st, false, false, 85, 3800, prox, t0);
        assert(Adjust(st, true, false, 100, 4259, prox, t0 + min) == 85);
        assert(Adjust(st, true, false, 100, 4256, prox, t0 + 2 * min) == 85);  // 3 mV dip: not topping
    }
    // no curve: idle level raised at the steady rate, capped by the voltage reading
    {
        State st;
        assert(Adjust(st, false, false, 20, 0, none, t0) == 20);
        assert(Adjust(st, true, false, 82, 0, none, t0 + min) == 20);
        assert(Adjust(st, true, false, 85, 0, none, t0 + 61 * min) == 55);
        assert(Adjust(st, true, false, 50, 0, none, t0 + 62 * min) == 55);  // never goes down while charging
        assert(Adjust(st, true, true, 99, 0, none, t0 + 401 * min) == 100);
    }
    // unplug: voltage still high, shown capped by the charging value until it settles
    {
        State st;
        Adjust(st, false, false, 20, 3690, prox, t0);
        int c = Adjust(st, true, false, 90, 4049, prox, t0 + 40 * min);
        assert(c == 40);
        assert(Adjust(st, false, false, 75, 3950, prox, t0 + 41 * min) == 40);
        assert(Adjust(st, false, false, 38, 3780, prox, t0 + 50 * min) == 38);
        assert(Adjust(st, false, false, 38, 3780, prox, t0 + 70 * min) == 38);  // settled: as read
        assert(Adjust(st, false, false, 70, 3900, prox, t0 + 71 * min) == 70);
    }
    // plugged in with no earlier reading: PRO X uses its curve, others show the reading
    {
        State a, b;
        assert(Adjust(a, true, false, 85, 4001, prox, t0) == 20);
        assert(Adjust(b, true, false, 80, 0, none, t0) == 80);
    }
    std::puts("voltage_charge_test: ok");
}
