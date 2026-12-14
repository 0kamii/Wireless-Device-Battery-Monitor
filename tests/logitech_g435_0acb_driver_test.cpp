// Logitech G435 on the 046D:0ACB dongle: bridge messages, reply parsing, poll gate and charging inference.
// Reply bytes are the captures published by deddroid/logitech-g435-battery (src/protocol.rs tests, issue #3)
// and minchiki/g435-hub (hub/src/hid.rs tests).
#include "../src/drivers/logitech_g435_0acb.cpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace {

std::vector<wchar_t> savedDevicePrefs;

LSTATUS ReadDevicePrefs(HKEY, LPCWSTR, LPCWSTR value, DWORD, LPDWORD, PVOID data, LPDWORD size) {
    assert(std::wcscmp(value, L"DevicePrefs") == 0);
    if (savedDevicePrefs.empty()) return ERROR_FILE_NOT_FOUND;
    const DWORD bytes = static_cast<DWORD>(savedDevicePrefs.size() * sizeof(wchar_t));
    if (data) {
        assert(*size >= bytes);
        std::memcpy(data, savedDevicePrefs.data(), bytes);
    }
    *size = bytes;
    return ERROR_SUCCESS;
}

LSTATUS WriteDevicePrefs(HKEY, LPCWSTR, LPCWSTR value, DWORD type, LPCVOID data, DWORD size) {
    assert(std::wcscmp(value, L"DevicePrefs") == 0 && type == REG_MULTI_SZ);
    const auto* chars = static_cast<const wchar_t*>(data);
    savedDevicePrefs.assign(chars, chars + size / sizeof(wchar_t));
    return ERROR_SUCCESS;
}

}  // namespace

#define RegGetValueW ReadDevicePrefs
#define RegSetKeyValueW WriteDevicePrefs
#include "../src/device_prefs.cpp"
#undef RegSetKeyValueW
#undef RegGetValueW

namespace {

int hidOpens = 0;
int audioChecks = 0;

bool ActiveAudio() { ++audioChecks; return true; }

std::vector<DeviceStatus> Poll(const std::vector<HidColl>& colls) {
    PollContext ctx;
    ctx.colls = colls;
    PollG435Acb(ctx, ActiveAudio);
    return ctx.out;
}

void TestUnknownBattery() {
    HidColl dongle;
    dongle.vid = 0x046D;
    dongle.pid = 0x0ACB;
    dongle.path = L"test G435 dongle";
    dongle.caps.UsagePage = 0xFFC0;
    dongle.caps.Usage = 1;
    dongle.caps.FeatureReportByteLength = 64;
    dongle.caps.OutputReportByteLength = 515;

    const auto checkUnknown = [](const std::vector<DeviceStatus>& devices, bool waitingForAudio) {
        assert(devices.size() == 1);
        const DeviceStatus& device = devices.front();
        assert(device.key == L"g435:0ACB" && device.connected && device.percent == -1);
        assert(_wcsicmp(device.key.c_str(), L"G435:0acb") == 0);
        assert(device.note == (waitingForAudio ? L"Waiting for a pause in the audio to read the battery" : L""));
    };
    const auto first = Poll({ dongle });
    checkUnknown(first, true);
    checkUnknown(Poll({ dongle }), true);  // audio recheck has not come due
    assert(audioChecks == 1 && hidOpens == 0);

    device_prefs::SetG435ReadDuringAudio(true);
    checkUnknown(Poll({ dongle }), false);  // first read failed to open the HID collection
    device_prefs::SetG435ReadDuringAudio(false);
    checkUnknown(Poll({ dongle }), false);  // failed read is still in backoff
    assert(audioChecks == 1 && hidOpens == 1);

    assert(Poll({}).empty());
    checkUnknown(Poll({ dongle }), false);  // the returning dongle is still settling
    assert(audioChecks == 1 && hidOpens == 1);
    dongle.pid = 0x0ADF;
    assert(Poll({ dongle }).empty());
    device_prefs::Forget(G435Acb::kDeviceKey);
}

void TestToggle() {
    using namespace device_prefs;
    const auto& key = G435Acb::kDeviceKey;
    Load();
    assert(GetG435Monitoring() == G435Monitoring::Unset && !G435ReadDuringAudio());  // off until the user turns it on
    assert(IsG435AcbDevice(L"G435:0acb") && !IsG435AcbDevice(L"g435:0ADF") && !IsG435AcbDevice(L"g435:jieli"));

    for (bool enabled : { true, false }) {
        SetG435ReadDuringAudio(enabled);
        assert(Decode(Encode(All())).at(key).extra.at(L"g435ReadDuringAudio") == (enabled ? L"1" : L"0"));
        Save();
        Forget(key);
        assert(GetG435Monitoring() == G435Monitoring::Unset);
        Load();
        assert(G435ReadDuringAudio() == enabled);
        Forget(key);
    }

    // The setting belongs to the 0ACB dongle only.
    Get(L"g435:0ADF").extra[L"g435ReadDuringAudio"] = L"1";
    Save();
    Load();
    assert(!G435ReadDuringAudio());
    Forget(L"g435:0ADF");
}

}  // namespace

bool HidDev::Open(const HidColl&) { ++hidOpens; return false; }
void HidDev::Close() {}
void HidDev::Flush() { assert(false); }
bool HidDev::Write(const std::vector<BYTE>&, int) { assert(false); return false; }
int HidDev::Read(std::vector<BYTE>&, int) { assert(false); return -1; }
bool HidDev::GetFeature(BYTE, std::vector<BYTE>&) { assert(false); return false; }

static std::vector<std::uint8_t> Hex(const std::string& s) {
    std::vector<std::uint8_t> v;
    for (size_t i = 0; i + 1 < s.size(); i += 2) v.push_back((std::uint8_t)std::stoi(s.substr(i, 2), nullptr, 16));
    return v;
}

int main() {
    using namespace G435Acb;

    TestUnknownBattery();
    TestToggle();

    // Requests as sent in the trace of deddroid's issue #3 (enter, connect status, battery, leave).
    assert(Enter() == Hex("060103"));
    assert(Leave() == Hex("060803"));
    assert(Send(Pa(kCatWireless, 1, 1, { kGetConnect })) == Hex("060403060050410e0101e3"));
    assert(Send(Pa(kCatOta, 2, 1, { 0x00, 0x31 })) == Hex("060403070050410602010031"));
    assert(Send(Pa(kCatWireless, 3, 2, { kSetMode, 0x01 })) == Hex("060403070050410e0302e101"));
    assert(NextSeq(1) == 2 && NextSeq(126) == 127 && NextSeq(127) == 1);

    // ACKs on the input endpoint; a volume-key report (ID 3) is not one.
    auto ack = Hex("065a000000000000");
    assert(ParseAck(ack.data(), ack.size()) == kAckOk);
    auto already = Hex("06fe");
    assert(ParseAck(already.data(), already.size()) == kAckAlready);
    auto key = Hex("0301000000");
    assert(ParseAck(key.data(), key.size()) == -1);
    auto empty = Hex("06ffffffff");
    assert(IsEmpty(empty.data(), empty.size()));

    // GET_BATTERY replies: 4146 mV (deddroid) and 3768 mV (minchiki, "dongle 2026-11-01").
    auto b1 = Hex("06504901c875480d00070006820032100000ffffff");
    assert(ParseBatteryRaw(b1.data(), b1.size()) == 4146 && IsBatteryMv(4146));
    assert(!IsEmpty(b1.data(), b1.size()));
    auto b2 = Hex("06504901c6272c1e000700068400b80e0000ffff");
    assert(ParseBatteryRaw(b2.data(), b2.size()) == 3768);
    // From issue #3: ...00 06 82 00 d6 0e = 3798 mV.
    auto b3 = Hex("0650490100000000000700068200d60e0000ffff");
    assert(ParseBatteryRaw(b3.data(), b3.size()) == 3798);
    // Remote mode 0: the dongle answers itself with 210, which is not a headset voltage.
    auto wrong = Hex("06504901c0d64300000700068200d2000000ffff");
    assert(ParseBatteryRaw(wrong.data(), wrong.size()) == 210 && !IsBatteryMv(210));
    // Without the 0x80 flag on the sequence byte it is not a reply.
    auto noflag = Hex("06504901000000000007000602003210");
    assert(ParseBatteryRaw(noflag.data(), noflag.size()) == -1);

    // Remote "get" replies.
    auto mode1 = Hex("0650490ec7000000000200e001ffff");
    assert(ParseRemoteValue(mode1.data(), mode1.size(), 0xE0) == 1);
    auto mode0 = Hex("0650490ec5000000000200e000ffff");
    assert(ParseRemoteValue(mode0.data(), mode0.size(), 0xE0) == 0);
    auto conn = Hex("0650490ec2000000000200e301ffff");
    assert(ParseRemoteValue(conn.data(), conn.size(), kGetConnect) == 1);
    assert(ParseRemoteValue(conn.data(), conn.size(), 0xE0) == -1);
    auto connOff = Hex("0650490ec4000000000200e300ffff");
    assert(ParseRemoteValue(connOff.data(), connOff.size(), kGetConnect) == 0);

    // Same Li-Po curve as deddroid (and the 0ADF driver).
    assert(G435Adf::Percent(4146) == 95 && G435Adf::Percent(3725) == 40);
    assert(G435Adf::Percent(4300) == 100 && G435Adf::Percent(3300) == 0);

    // Gate: first poll reads at once, a newly plugged dongle settles, reads are 15 min apart, failures 5 min.
    for (bool readDuringAudio : { false, true }) {
        Gate g;
        assert(!g.Due(0, readDuringAudio));
        g.Seen(1000, false);
        assert(g.Due(1000, readDuringAudio));
        g.Done(1000, true);
        const std::uint64_t next = 1000 + 15 * 60 * 1000;
        assert(!g.Due(next - 1, readDuringAudio) && g.Due(next, readDuringAudio));
        g.Done(next, false);
        const std::uint64_t retry = next + 5 * 60 * 1000;
        assert(!g.Due(retry - 1, readDuringAudio) && g.Due(retry, readDuringAudio));
        Gate plugged;
        plugged.Seen(5000, true);
        const std::uint64_t settled = 5000 + 15 * 1000;
        assert(!plugged.Due(settled - 1, readDuringAudio) && plugged.Due(settled, readDuringAudio));
    }

    // Active audio defers a due read for 30 seconds. The opt-in bypasses that delay and sampling.
    {
        Gate g;
        const std::uint64_t now = 1000;
        const std::uint64_t recheck = now + 30 * 1000;
        int audioSamples = 0;
        auto audioInUse = [&] { ++audioSamples; return true; };
        g.Seen(now, false);
        assert(g.Due(now));
        assert(g.DeferForAudio(now, false, audioInUse) && audioSamples == 1);
        assert(!g.Due(recheck - 1) && g.Due(recheck));
        assert(g.Due(now, true));
        assert(!g.DeferForAudio(now, true, audioInUse) && audioSamples == 1);
        assert(!g.DeferForAudio(recheck, false, [] { return false; }));
    }

    // Charging inference.
    {
        const std::uint64_t m = 15 * 60 * 1000;
        ChargeInference ci;
        assert(!ci.Observe(3700, 0));          // first reading
        assert(!ci.Observe(3690, m));          // discharging
        assert(ci.Observe(3725, 2 * m));       // +35 mV: charging
        assert(ci.Observe(3760, 3 * m));       // still rising
        assert(ci.Observe(3750, 4 * m));       // within 15 mV of the peak
        assert(!ci.Observe(3740, 5 * m));      // 20 mV below the peak: unplugged
        assert(!ci.Observe(3800, 5 * m + 3 * 60 * 60 * 1000));  // a rise after a 3 h gap does not count
    }

    std::puts("logitech_g435_0acb_driver_test: ok");
    return 0;
}
