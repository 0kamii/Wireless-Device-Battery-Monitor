// Generic battery readings: a 0% from a device that works is "no reading" (issue #9).
#include "../src/drivers/battery_sanity.h"

#include <cassert>
#include <cstdio>

int main() {
    using battery_sanity::GenericLevel;
    using battery_sanity::ScaleHidBattery;
    assert(GenericLevel(0, false) == -1);   // declared but never filled in: not a real empty battery
    assert(GenericLevel(0, true) == 0);     // charging from empty is plausible
    assert(GenericLevel(1, false) == 1);
    assert(GenericLevel(57, false) == 57);
    assert(GenericLevel(100, true) == 100);
    assert(GenericLevel(-1, false) == -1);
    assert(GenericLevel(101, false) == -1);

    // Apple devices declare a 0..255 logical range while reporting 0..100 directly, over both
    // USB (0x05AC) and Bluetooth (0x004C).
    assert(ScaleHidBattery(0x05AC, 100, 0, 255) == 100);
    assert(ScaleHidBattery(0x004C, 100, 0, 255) == 100);
    assert(ScaleHidBattery(0x004C, 73, 0, 255) == 73);
    assert(ScaleHidBattery(0x004C, 255, 0, 255) == 100);
    // Non-Apple devices still scale normally against their declared logical range.
    assert(ScaleHidBattery(0x1234, 100, 0, 255) == 39);
    assert(ScaleHidBattery(0x1234, 50, 0, 100) == 50);
    assert(ScaleHidBattery(0x1234, 80, 0, 0) == 80);
    assert(ScaleHidBattery(0x1234, 120, 0, 0) == -1);

    std::puts("battery_sanity_test: ok");
    return 0;
}
