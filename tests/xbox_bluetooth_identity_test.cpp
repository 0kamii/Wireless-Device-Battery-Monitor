// Test the exact Bluetooth deduplication logic used by PollBluetooth with synthetic
// Windows device-container IDs. No Xbox controllers or Win32 API mocking required.
#include "../src/drivers/bluetooth_identity.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {
DeviceStatus Bt(const std::wstring& containerId, const std::wstring& name, int level) {
    DeviceStatus status;
    status.key = L"bt:" + containerId;
    status.name = name;
    status.via = L"Bluetooth";
    status.kind = DeviceKind::Gamepad;
    status.percent = level;
    status.btContainer = containerId;
    return status;
}

bool AddIfDistinct(std::vector<DeviceStatus>& out, const DeviceStatus& candidate) {
    if (IsDuplicateBluetoothDevice(candidate, out)) return false;
    out.push_back(candidate);
    return true;
}
}  // namespace

int main() {
    // Reported scenario: two Xbox Wireless Controllers on one Bluetooth motherboard.
    // Both share the same name, but each has its own Windows container ID.
    const std::wstring firstId = L"{4ECA5F3F-7FD8-5F0A-96FD-CFE00AC01DAA}";
    const std::wstring secondId = L"{44444444-1111-2222-3333-555555555555}";
    auto first = Bt(firstId, L"Xbox Wireless Controller", 78);
    auto second = Bt(secondId, L"Xbox Wireless Controller", 56);

    std::vector<DeviceStatus> out;
    assert(AddIfDistinct(out, first));
    assert(AddIfDistinct(out, second));
    assert(out.size() == 2 && out[0].name == out[1].name);
    assert(out[0].key != out[1].key && out[0].percent == 78 && out[1].percent == 56);

    // The same physical controller appearing again must not produce a second entry,
    // even if Windows gives it a different display name or battery level.
    auto duplicateId = Bt(firstId, L"Xbox Wireless Controller (renamed)", 80);
    assert(!AddIfDistinct(out, duplicateId));
    assert(out.size() == 2);

    // The second device still appears regardless of enumeration order.
    std::vector<DeviceStatus> reversed;
    assert(AddIfDistinct(reversed, second));
    assert(AddIfDistinct(reversed, first));
    assert(reversed.size() == 2 && reversed[0].key == second.key && reversed[1].key == first.key);

    // An unrelated Bluetooth device (JBL) coexists with both controllers.
    auto jbl = Bt(L"{BBBBBBBB-1111-2222-3333-444444444444}", L"JBL Boombox", 65);
    jbl.kind = DeviceKind::Headset;
    assert(AddIfDistinct(out, jbl));
    assert(out.size() == 3);

    // A vendor driver that reports over Bluetooth itself (Galaxy Buds) still hides
    // Windows' entry with the same name.
    std::vector<DeviceStatus> buds;
    DeviceStatus budsDriver = Bt(L"x", L"Galaxy Buds3 Pro", 70);
    budsDriver.key = L"galaxybuds:x";
    buds.push_back(budsDriver);
    assert(!AddIfDistinct(buds, Bt(L"{CCCCCCCC-1111-2222-3333-444444444444}", L"Galaxy Buds3 Pro", 70)));

    // Preserve the existing guard for vendor drivers that already reported
    // a device by name, e.g. when no matching HID container can be obtained.
    std::vector<DeviceStatus> vendor;
    DeviceStatus existing;
    existing.key = L"vendor:1234";
    existing.name = L"Other wireless mouse";
    existing.via = L"2.4 GHz receiver";
    vendor.push_back(existing);
    assert(!AddIfDistinct(vendor, Bt(L"{AAAAAAAA}", L"Other wireless mouse", 20)));
    assert(vendor.size() == 1);

    // Different device names must not be affected by the vendor fallback.
    assert(AddIfDistinct(vendor, Bt(L"{CCCCCCCC}", L"Other wireless keyboard", 95)));
    assert(vendor.size() == 2);

    // A headset on its USB cable (vendor driver) that the user renamed in Windows' Bluetooth settings:
    // the model name plus " - owner". Case differences are ignored too.
    std::vector<DeviceStatus> renamed;
    DeviceStatus cable = Bt(L"x", L"Jabra Evolve3 85", 96);
    cable.key = L"jabra:253F";
    cable.via = L"USB cable";
    renamed.push_back(cable);
    assert(!AddIfDistinct(renamed, Bt(L"{DDDDDDDD}", L"Jabra Evolve3 85 - Office", 49)));
    assert(!AddIfDistinct(renamed, Bt(L"{EEEEEEEE}", L"JABRA EVOLVE3 85", 49)));
    // Only " - " marks a rename: another model sharing the start of the name is a different device.
    assert(AddIfDistinct(renamed, Bt(L"{FFFFFFFF}", L"Jabra Evolve3 85 Pro", 60)));
    assert(AddIfDistinct(renamed, Bt(L"{12121212}", L"Jabra Evolve3", 60)));
    // A Bluetooth entry never hides another Bluetooth entry by name, renamed or not.
    assert(AddIfDistinct(renamed, Bt(L"{34343434}", L"Jabra Evolve3 85 Pro - Office", 60)));
    assert(renamed.size() == 4);

    // Physical identity is stronger than a display name, even across sources.
    std::vector<DeviceStatus> colliding;
    existing.key = L"bt:{CCCCCCCC}";
    existing.name = L"Some other name";
    existing.via = L"HID";
    existing.btContainer = L"{CCCCCCCC}";
    colliding.push_back(existing);
    assert(!AddIfDistinct(colliding, Bt(L"{CCCCCCCC}", L"Xbox Wireless Controller", 95)));
    assert(colliding.size() == 1);

    // Logi POP Mouse: HID++ and Windows use different names and keys. The shared physical
    // container must still deduplicate them and reuse the first entry's stable key after sleep.
    DeviceStatus logi;
    logi.key = L"logi:unit:TESTUNIT";
    logi.name = L"Logitech Logi POP Mouse";
    logi.via = L"USB / Bluetooth";
    logi.kind = DeviceKind::Mouse;
    logi.btContainer = L"{12345678-1234-5678-90AB-CDEF12345678}";
    auto popBluetooth = Bt(logi.btContainer, L"Logi POP Mouse", 90);
    popBluetooth.kind = DeviceKind::Mouse;
    std::vector<DeviceStatus> logitech{ logi };
    assert(!AddIfDistinct(logitech, popBluetooth));
    assert(ReusePhysicalDeviceKey(popBluetooth, { logi }) == logi.key);
    assert(ReusePhysicalDeviceKey(logi, { popBluetooth }) == popBluetooth.key);

    // Two identical POP Mouse units are distinct physical devices and must both remain visible.
    auto secondPop = Bt(L"{87654321-4321-8765-BA09-FEDC87654321}", L"Logi POP Mouse", 80);
    secondPop.kind = DeviceKind::Mouse;
    std::vector<DeviceStatus> twoMice;
    assert(AddIfDistinct(twoMice, popBluetooth));
    assert(AddIfDistinct(twoMice, secondPop));
    assert(twoMice.size() == 2 && twoMice[0].key != twoMice[1].key);

    std::puts("Bluetooth identity regression tests passed (Xbox, Logitech, vendor fallback, renamed headset, JBL).");
}
