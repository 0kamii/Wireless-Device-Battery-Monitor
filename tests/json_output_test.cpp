// Tests for the shared --json formatter (no hardware needed).
// Run with: make -f linux/Makefile.linux test
#include "../src/json_output.h"

#include <cassert>
#include <string>
#include <vector>

int main() {
    assert(DevicesToJson({}) == "[]\n");

    DeviceStatus s;
    s.key = L"kysona:373B:1085";
    s.name = L"He said \"hi\" and left";  // quotes must be escaped
    s.via = L"2.4 GHz receiver";
    s.kind = DeviceKind::Headset;
    s.percent = 42;
    s.levelText = L"";
    s.detail = L"L 44%, R 40%";
    s.charging = true;
    s.asleep = false;
    s.connected = true;
    s.millivolts = 0;
    s.graceSec = 900;

    const std::string json = DevicesToJson({s});
    assert(json.front() == '[' && json.back() == '\n');
    assert(json.find("\"kind\":\"headset\"") != std::string::npos);
    assert(json.find("\"percent\":42") != std::string::npos);
    assert(json.find("\"charging\":true") != std::string::npos);
    assert(json.find("\"asleep\":false") != std::string::npos);
    assert(json.find("\"connected\":true") != std::string::npos);
    assert(json.find("\"graceSec\":900") != std::string::npos);
    assert(json.find("He said \\\"hi\\\" and left") != std::string::npos);

    // Backslashes and control characters are escaped too.
    DeviceStatus weird = s;
    weird.name = L"back\\slash\nnext";
    const std::string escaped = DevicesToJson({weird});
    assert(escaped.find("back\\\\slash") != std::string::npos);
    assert(escaped.find("\\nnext") != std::string::npos);

    // One object per device, separated by commas.
    DeviceStatus mouse = s;
    mouse.kind = DeviceKind::Mouse;
    mouse.name = L"Mouse";
    DeviceStatus touchpad = s;
    touchpad.kind = DeviceKind::Touchpad;
    touchpad.name = L"Magic Trackpad";
    const std::string two = DevicesToJson({s, mouse, touchpad});
    assert(two.find("\"kind\":\"headset\"") != std::string::npos);
    assert(two.find("\"kind\":\"mouse\"") != std::string::npos);
    assert(two.find("\"kind\":\"touchpad\"") != std::string::npos);
    assert(two.find("},{") != std::string::npos);

    // A device behind its receiver answers on both nodes, so a driver can report it twice under one
    // identity key (the same unit id). One physical device must give one row (Linux hidraw case).
    DeviceStatus viaReceiver = s;
    viaReceiver.key = L"logi:unit:D3038CC0";
    viaReceiver.via = L"Logitech receiver";
    DeviceStatus viaOwnNode = viaReceiver;
    viaOwnNode.via = L"USB cable";
    DeviceStatus other = s;
    other.key = L"logi:unit:11223344";
    const std::vector<DeviceStatus> deduped = DedupeByKey({viaReceiver, other, viaOwnNode});
    assert(deduped.size() == 2);
    assert(deduped[0].key == L"logi:unit:D3038CC0");
    assert(deduped[0].via == L"Logitech receiver");  // the first listing wins
    assert(deduped[1].key == L"logi:unit:11223344");
    assert(DevicesToJson(deduped).find("},{") != std::string::npos);

    assert(json.find("batteryBand") == std::string::npos);
    assert(json.find("chargeState") == std::string::npos);
    s.batteryBand = BatteryBand::Normal;
    s.percent = 100;
    s.chargeKnown = true;
    assert(DevicesToJson({s}).find("\"chargeState\":\"charging\"") != std::string::npos);
    s.full = true;
    assert(DevicesToJson({s}).find("\"chargeState\":\"complete\"") != std::string::npos);
    s.full = s.charging = false;
    s.batteryBand = BatteryBand::Low;
    s.percent = 20;
    assert(DevicesToJson({s}).find("\"batteryBand\":\"low\"") != std::string::npos);
    assert(DevicesToJson({s}).find("\"chargeState\":\"on_battery\"") != std::string::npos);
    s.batteryBand = BatteryBand::Critical;
    s.percent = 5;
    s.chargeKnown = false;
    assert(DevicesToJson({s}).find("\"batteryBand\":\"critical\"") != std::string::npos);
    assert(DevicesToJson({s}).find("\"chargeState\":\"unknown\"") != std::string::npos);
    s.charging = true;
    s.chargeKnown = true;
    for (int stale = 0; stale < 3; ++stale) {
        s.asleep = stale == 0;
        s.connected = stale != 1;
        s.percent = stale == 2 ? -1 : 5;
        auto historical = DevicesToJson({s});
        assert(historical.find("batteryBand") == std::string::npos);
        assert(historical.find("chargeState") == std::string::npos);
        assert(historical.find("\"charging\":false") != std::string::npos);
    }
    return 0;
}
