#include "../src/status_json.h"

#include <cassert>
#include <cstdio>
#include <string>

namespace {

StatusDevice Make(DeviceKind kind, const wchar_t* name, int percent, int lastPct = -1) {
    StatusDevice d;
    d.key = std::wstring(L"key:") + name;
    d.name = name;
    d.kind = kind;
    d.percent = percent;
    d.lastPct = lastPct;
    return d;
}

bool Has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

void TestKinds() {
    assert(std::string(KindId(DeviceKind::Headset)) == "headset");
    assert(std::string(KindId(DeviceKind::Mouse)) == "mouse");
    assert(std::string(KindId(DeviceKind::Touchpad)) == "touchpad");
    assert(std::string(KindId(DeviceKind::Keyboard)) == "keyboard");
    assert(std::string(KindId(DeviceKind::Gamepad)) == "gamepad");
    assert(std::string(KindId(DeviceKind::Phone)) == "phone");
    assert(std::string(KindId(DeviceKind::Other)) == "other");
}

void TestEmptyList() {
    std::string json = BuildStatusJson({}, "snapshot", 15, "2026-11-17T10:00:00Z");
    assert(Has(json, "\"version\": 1"));
    assert(Has(json, "\"source\": \"snapshot\""));
    assert(Has(json, "\"updated\": \"2026-11-17T10:00:00Z\""));
    assert(Has(json, "\"devices\": []"));
}

void TestDevice() {
    StatusDevice mouse = Make(DeviceKind::Mouse, L"ATK / VXE NK mouse", 75);
    mouse.via = L"2.4 GHz receiver";
    mouse.detail = L"L 80%, R 75%";
    mouse.millivolts = 2400;
    std::string json = BuildStatusJson({mouse}, "snapshot", 15, "2026-11-17T10:00:00Z");
    assert(Has(json, "\"name\": \"ATK / VXE NK mouse\""));
    assert(Has(json, "\"kind\": \"mouse\""));
    assert(Has(json, "\"via\": \"2.4 GHz receiver\""));
    assert(Has(json, "\"percent\": 75"));
    assert(Has(json, "\"live\": true"));
    assert(Has(json, "\"charging\": false"));
    assert(Has(json, "\"asleep\": false"));
    assert(Has(json, "\"connected\": true"));
    assert(Has(json, "\"low\": false"));
    assert(Has(json, "\"millivolts\": 2400"));
}

void TestAsleepKeepsLastKnown() {
    StatusDevice headset = Make(DeviceKind::Headset, L"Arctis", -1, 42);
    headset.asleep = true;
    std::string json = BuildStatusJson({headset}, "cli", 15, "2026-11-17T10:00:00Z");
    assert(Has(json, "\"percent\": 42"));  // what the widget shows while the device sleeps
    assert(Has(json, "\"live\": false"));
    assert(Has(json, "\"asleep\": true"));
    assert(Has(json, "\"low\": false"));
}

void TestUnknownAndLow() {
    StatusDevice unknown = Make(DeviceKind::Keyboard, L"Unknown", -1);
    std::string json = BuildStatusJson({unknown}, "cli", 15, "2026-11-17T10:00:00Z");
    assert(Has(json, "\"percent\": -1"));  // never seen a value: consumers skip it

    StatusDevice low = Make(DeviceKind::Mouse, L"Low", 10);
    assert(Has(BuildStatusJson({low}, "cli", 15, "x"), "\"low\": true"));

    // Charging at 10% is not a low-battery warning.
    low.charging = true;
    assert(Has(BuildStatusJson({low}, "cli", 15, "x"), "\"low\": false"));
    assert(Has(BuildStatusJson({low}, "cli", 15, "x"), "\"charging\": true"));
}

void TestEscaping() {
    StatusDevice d = Make(DeviceKind::Other, L"Mouse \"Pro\"\\x\n\ttab \x01", 50);
    std::string json = BuildStatusJson({d}, "cli", 15, "x");
    assert(Has(json, "\"name\": \"Mouse \\\"Pro\\\"\\\\x\\n\\ttab \\u0001\""));
}

void TestUtf8() {
    StatusDevice d = Make(DeviceKind::Other, L"Rato \x00E7\x00E3o \x00FC", 50);  // ção ü
    std::string json = BuildStatusJson({d}, "cli", 15, "x");
    assert(Has(json, "\"name\": \"Rato \xC3\xA7\xC3\xA3o \xC3\xBC\""));
}

void TestTwoDevices() {
    StatusDevice a = Make(DeviceKind::Mouse, L"Mouse", 50);
    StatusDevice b = Make(DeviceKind::Headset, L"Headset", 90);
    std::string json = BuildStatusJson({b, a}, "snapshot", 15, "x");  // caller picks the order
    size_t first = json.find("\"Headset\""), second = json.find("\"Mouse\"");
    assert(first != std::string::npos && second != std::string::npos && first < second);
    assert(json.back() == '\n');
}

void TestPaths() {
    std::wstring path = StatusSnapshotPath();
    assert(!path.empty());
    assert(path.size() >= 11 && path.compare(path.size() - 11, 11, L"status.json") == 0);
    assert(IsoTimestampNow().size() == 20 && IsoTimestampNow().back() == 'Z');
}

void TestPowerReports() {
    StatusDevice d = Make(DeviceKind::Keyboard, L"Flow 2", 5);
    auto json = [&]() { return BuildStatusJson({d}, "snapshot", 20, "x"); };
    assert(!Has(json(), "batteryBand"));
    assert(!Has(json(), "chargeState"));
    d.batteryBand = BatteryBand::Critical;
    assert(Has(json(), "\"batteryBand\": \"critical\""));
    assert(Has(json(), "\"chargeState\": \"unknown\""));
    assert(Has(json(), "\"low\": false"));
    d.chargeKnown = true;
    assert(Has(json(), "\"chargeState\": \"on_battery\""));
    assert(Has(json(), "\"low\": true"));
    d.charging = true;
    assert(Has(json(), "\"chargeState\": \"charging\""));
    assert(Has(json(), "\"low\": false"));
    d.charging = false;
    d.full = true;
    assert(Has(json(), "\"chargeState\": \"complete\""));
    assert(Has(json(), "\"low\": false"));
    d.full = false;
    d.batteryBand = BatteryBand::Low;
    assert(Has(json(), "\"batteryBand\": \"low\""));
    d.batteryBand = BatteryBand::Normal;
    assert(Has(json(), "\"batteryBand\": \"normal\""));
    d.charging = true;
    for (int stale = 0; stale < 3; ++stale) {
        d.asleep = stale == 0;
        d.connected = stale != 1;
        d.percent = stale == 2 ? -1 : 5;
        d.lastPct = 5;
        assert(!Has(json(), "batteryBand"));
        assert(!Has(json(), "chargeState"));
        assert(Has(json(), "\"charging\": false"));
        assert(Has(json(), "\"low\": false"));
    }
}

void TestResidentView() {
    StatusDevice d = Make(DeviceKind::Keyboard, L"Flow 2", 99, 80);
    d.charging = true;
    d.full = true;
    d.chargeKnown = true;
    d.batteryBand = BatteryBand::Critical;
    battery_state::View v;
    v.state = battery_state::State::LastKnown;
    v.reason = battery_state::Reason::NoResponse;
    v.percent = 0;
    v.readingTick = 100;
    v.readingUtc = "2026-11-17T10:00:00Z";
    d.view = v;
    d.readingAgeSeconds = 120;
    auto json = [&]() { return BuildStatusJson({d}, "snapshot", 20, "x"); };
    assert(Has(json(), "\"version\": 1"));
    assert(Has(json(), "\"percent\": 0"));
    assert(Has(json(), "\"state\": \"last_known\""));
    assert(Has(json(), "\"reason\": \"no_response\""));
    assert(Has(json(), "\"last_reading_at\": \"2026-11-17T10:00:00Z\""));
    assert(Has(json(), "\"reading_age_seconds\": 120"));
    assert(Has(json(), "\"live\": false"));
    assert(Has(json(), "\"charging\": false"));
    assert(Has(json(), "\"low\": false"));
    assert(Has(json(), "\"asleep\": false"));
    assert(!Has(json(), "batteryBand"));
    assert(!Has(json(), "chargeState"));
    d.view->reason = battery_state::Reason::SleepReported;
    assert(Has(json(), "\"asleep\": true"));
    d.view->state = battery_state::State::Disconnected;
    d.view->reason = battery_state::Reason::Disconnected;
    d.view->percent = -1;
    d.connected = false;
    assert(Has(json(), "\"percent\": -1"));
    assert(Has(json(), "\"state\": \"disconnected\""));
    d.view = battery_state::View{};
    assert(Has(json(), "\"state\": \"unknown\""));
    assert(Has(json(), "\"last_reading_at\": null"));
    assert(Has(json(), "\"reading_age_seconds\": null"));

    d.connected = true;
    d.view = v;
    d.view->state = battery_state::State::Current;
    d.view->reason = battery_state::Reason::None;
    d.view->live = true;
    assert(Has(json(), "\"live\": true"));
    assert(Has(json(), "\"low\": true"));
    assert(Has(json(), "\"chargeState\": \"on_battery\""));
    d.view->charging = true;
    assert(Has(json(), "\"charging\": true"));
    assert(Has(json(), "\"chargeState\": \"charging\""));
    assert(Has(json(), "\"low\": false"));
    d.view->charging = false;
    d.view->full = true;
    assert(Has(json(), "\"chargeState\": \"complete\""));
    assert(Has(json(), "\"low\": false"));

    {   // A device that is not bound to a receiver may charge without a level, or sleep while low.
        StatusDevice plain = d;
        plain.receiverBound = false;
        plain.connected = true;
        plain.batteryBand = BatteryBand::Unreported;
        plain.view = battery_state::View{};
        plain.view->charging = true;
        assert(BuildStatusJson({ plain }, "snapshot", 15, "x").find("\"charging\": true") != std::string::npos);
        plain.view->charging = false;
        plain.view->state = battery_state::State::LastKnown;
        plain.view->percent = 10;
        assert(BuildStatusJson({ plain }, "snapshot", 15, "x").find("\"low\": true") != std::string::npos);
        plain.receiverBound = true;
        assert(BuildStatusJson({ plain }, "snapshot", 15, "x").find("\"low\": false") != std::string::npos);
    }
    d.view.reset();
    const auto cli = BuildStatusJson({d}, "cli", 20, "x");
    assert(!Has(cli, "\"state\""));
    assert(!Has(cli, "\"reason\""));
    assert(!Has(cli, "last_reading_at"));
    assert(!Has(cli, "reading_age_seconds"));
}

}  // namespace

int main() {
    TestKinds();
    TestEmptyList();
    TestDevice();
    TestAsleepKeepsLastKnown();
    TestUnknownAndLow();
    TestEscaping();
    TestUtf8();
    TestTwoDevices();
    TestPaths();
    TestPowerReports();
    TestResidentView();
    std::puts("Status JSON tests passed");
    return 0;
}
