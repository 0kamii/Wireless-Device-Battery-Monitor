// Devices added from requests: the production drivers with a simulated device behind the HID layer. Replies
// marked "captured" are frames an owner posted in the issue named beside them; no hardware access.
#include "../src/drivers/drivers.h"

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <string>

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (0)

using Bytes = std::vector<BYTE>;

namespace {
int sent = 0;
Bytes lastRequest;
std::deque<Bytes> inputs;     // input reports waiting to be read
Bytes feature;                // what GetFeature returns
std::deque<Bytes> getInputs;  // GetInputReport answers
std::function<void(const Bytes&)> device;  // sees each request, fills the queues above
std::wstring product;
}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; h_ = reinterpret_cast<HANDLE>(1); return true; }
bool HidDev::OpenReadOnly(const HidColl& c) { return Open(c); }
bool HidDev::OpenFeatureOnly(const HidColl& c) { return Open(c); }
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() {}
bool HidDev::Write(const Bytes& d, int) { ++sent; lastRequest = d; if (device) device(d); return true; }
bool HidDev::SetFeature(const Bytes& d) { return Write(d, 0); }
int HidDev::Read(Bytes& r, int) {
    if (inputs.empty()) return -1;
    r = inputs.front();
    inputs.pop_front();
    return (int)r.size();
}
int HidDev::WriteAndRead(const Bytes& d, Bytes& r, int t, bool* written) {
    if (written) *written = true;
    Write(d, 0);
    return Read(r, t);
}
BYTE declaredReport = 0;  // the one report id the simulated descriptor has
bool HidDev::HasInputOutputReport(BYTE id) const { return id == declaredReport; }
int HidDev::SetOutputAndRead(const Bytes& d, Bytes& r, int t) { Write(d, 0); return Read(r, t); }
bool HidDev::GetFeature(BYTE, Bytes& r) { r = feature; return !r.empty(); }
bool HidDev::GetInputReport(BYTE, Bytes& r) {
    if (getInputs.empty()) return false;
    r = getInputs.front();
    getInputs.pop_front();
    return true;
}
std::wstring HidProduct(const HidColl&) { return product; }
std::vector<HidColl> EnumHid() { return {}; }
std::wstring Hex4(USHORT v) { wchar_t b[5]; swprintf(b, 5, L"%04X", v); return b; }
int Clamp100(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
DeviceKind KindFromCollections(const std::vector<HidColl>&, USHORT, USHORT) { return DeviceKind::Mouse; }
int Interpolate(int, const int*, const int*, int) { return 0; }
DeviceKind GuessKind(const std::wstring&) { return DeviceKind::Other; }

namespace {

HidColl Coll(USHORT vid, USHORT pid, USHORT page, USHORT usage, USHORT in, USHORT out, USHORT feat = 0, int iface = 1) {
    HidColl c;
    c.path = L"test#" + Hex4(vid) + Hex4(pid);
    c.vid = vid;
    c.pid = pid;
    c.iface = iface;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = in;
    c.caps.OutputReportByteLength = out;
    c.caps.FeatureReportByteLength = feat;
    return c;
}

std::vector<DeviceStatus> Poll(void (*poll)(PollContext&), const HidColl& c, std::function<void(const Bytes&)> onRequest) {
    device = std::move(onRequest);
    inputs.clear();
    getInputs.clear();
    feature.clear();
    sent = 0;
    PollContext ctx;
    ctx.colls = { c };
    poll(ctx);
    return ctx.out;
}

void Unplug(void (*poll)(PollContext&)) {
    PollContext ctx;
    poll(ctx);
}

BYTE Sum(const Bytes& b, size_t from, size_t to) {
    unsigned s = 0;
    for (size_t i = from; i < to; i++) s += b[i];
    return (BYTE)s;
}

Bytes Padded(Bytes b, size_t n) { b.resize(n, 0); return b; }

// Compx mouse: linked, 64 %, 4000 mV.
void CompxMouse(const Bytes& q) {
    Bytes r(17, 0);
    r[0] = 0x08;
    r[1] = q[1];
    r[6] = q[1] == 0x03 ? 1 : 64;
    if (q[1] == 0x04) r[8] = 0x0F, r[9] = 0xA0;
    r[16] = (BYTE)(0x55 - Sum(r, 0, 16));
    inputs.push_back(r);
}

void TestCompx() {
    const HidColl hator = Coll(0x379A, 0x3904, 0xFF02, 2, 17, 17);
    auto out = Poll(PollKnownReceivers, hator, CompxMouse);
    CHECK(out.size() == 1 && out[0].percent == 64 && out[0].millivolts == 4000 && !out[0].charging);
    CHECK(out[0].name == L"HATOR Pulsar 3 PRO" && out[0].key == L"known:379A:3904");
    CHECK(out[0].kind == DeviceKind::Mouse && out[0].via == L"2.4 GHz receiver");
    // The mouse is off: the receiver says so and nothing is shown.
    out = Poll(PollKnownReceivers, hator, [](const Bytes& q) {
        Bytes r(17, 0);
        r[0] = 0x08;
        r[1] = q[1];
        r[16] = (BYTE)(0x55 - Sum(r, 0, 16));
        inputs.push_back(r);
    });
    CHECK(out.empty() && sent == 1);
    // Another layout or another id gets no request at all.
    CHECK(Poll(PollKnownReceivers, Coll(0x379A, 0x3904, 0xFF02, 2, 64, 64), CompxMouse).empty() && sent == 0);
    CHECK(Poll(PollKnownReceivers, Coll(0x379A, 0x1234, 0xFF02, 2, 17, 17), CompxMouse).empty() && sent == 0);
    Unplug(PollKnownReceivers);
}

void TestSilentDeviceIsLeftAlone() {
    const HidColl c = Coll(0x260D, 0x1175, 0xFF02, 2, 17, 17);
    for (int i = 0; i < 5; i++) {
        CHECK(Poll(PollKnownReceivers, c, nullptr).empty());
        CHECK(sent == 2);  // link and battery
    }
    CHECK(Poll(PollKnownReceivers, c, nullptr).empty() && sent == 0);  // now every 10 minutes
    Unplug(PollKnownReceivers);
    CHECK(Poll(PollKnownReceivers, c, CompxMouse).size() == 1);  // reconnected: asked at once
    Unplug(PollKnownReceivers);
}

void TestEvision() {
    const HidColl c = Coll(0x320F, 0x5048, 0xFF1C, 0x92, 64, 64);
    // Captured (#4854): id not echoed, byte 7 = 01, 58 %, byte 9 is not a charging flag.
    auto iqunix = [](const Bytes&) { inputs.push_back(Padded({ 0x04, 0, 0, 0x1A, 0, 0, 0, 0x01, 0x3A, 0x01 }, 64)); };
    auto out = Poll(PollKnownReceivers, c, iqunix);
    CHECK(out.size() == 1 && out[0].percent == 58 && !out[0].charging && out[0].kind == DeviceKind::Keyboard);
    // Asked again only after 10 minutes, and shown in between.
    out = Poll(PollKnownReceivers, c, iqunix);
    CHECK(out.size() == 1 && out[0].percent == 58 && sent == 0);
    Unplug(PollKnownReceivers);

    const HidColl thock = Coll(0x3738, 0x00C1, 0xFF1C, 0x92, 64, 64);
    out = Poll(PollKnownReceivers, thock, [](const Bytes& q) {
        inputs.push_back(Padded({ 0x04, q[1], q[2], 0x1A, 0, 0, 0, 0, 77, 1 }, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 77 && out[0].charging);
    Unplug(PollKnownReceivers);
}

void TestOtherFamilies() {
    auto hecate = Poll(PollKnownReceivers, Coll(0x320F, 0x706E, 0xFF1C, 0x92, 64, 64), [](const Bytes& q) {
        CHECK(q[4] == 0x02);
        inputs.push_back(Padded({ 0x04, q[1], q[2], 0x1A, 2, 0, 0, 0, 0x61, 0 }, 64));
    });
    CHECK(hecate.size() == 1 && hecate[0].percent == 97 && hecate[0].kind == DeviceKind::Mouse);
    // Raigor: an empty status page is not a flat battery.
    const HidColl raigor = Coll(0x32C2, 0x0018, 0xFFB5, 1, 8, 8);
    CHECK(Poll(PollKnownReceivers, raigor, [](const Bytes&) { inputs.push_back({ 0xB5, 5, 0x94, 4, 0, 0, 0, 0 }); }).empty());
    auto out = Poll(PollKnownReceivers, raigor, [](const Bytes&) { inputs.push_back({ 0xB5, 5, 0x94, 4, 0x35, 9, 64, 0x38 }); });
    CHECK(out.size() == 1 && out[0].percent == 64);
    // DriverCore: 0 is a dongle without its mouse.
    const HidColl pwnage = Coll(0x3662, 0x2006, 0xFFFF, 0, 0, 0, 65);
    BYTE level = 0;
    auto core = [&level](const Bytes&) { feature = Padded({ 0, 0xA1, 0, 2, 2, 0, 0x83, 1, level }, 65); };
    CHECK(Poll(PollKnownReceivers, pwnage, core).empty());
    level = 91;
    out = Poll(PollKnownReceivers, pwnage, core);
    CHECK(out.size() == 1 && out[0].percent == 91 && out[0].charging);
    // BitMouse on the cable.
    out = Poll(PollKnownReceivers, Coll(0x373B, 0x12DC, 0xFF05, 1, 64, 64), [](const Bytes& q) {
        inputs.push_back(Padded({ 0x08, 0x72, 0, 0, 0, q[6], 1, (BYTE)(q[6] == 7 ? 83 : 1) }, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 83 && out[0].charging && out[0].via == L"USB cable");
}

void TestFeature09() {
    const HidColl c = Coll(0x258A, 0x0138, 0xFF02, 2, 8, 0, 520);
    const Bytes request = { 0x09, 0x0C, 0x09, 0x01, 0x01, 0x00, 0x01, 0x00 };
    // Captured (#5110): the EWEADN app's request and the receiver's reply, 100 %.
    auto out = Poll(PollKnownReceivers, c, [&](const Bytes& q) {
        CHECK(q == request && Sum(q, 2, 8) == q[1]);
        feature = Padded({ 0x09, 0x0C, 0x09, 0x01, 0x01, 0x00, 0x01, 0x00, 0x64 }, 520);
    });
    CHECK(out.size() == 1 && sent == 1 && out[0].percent == 100 && !out[0].charging);
    CHECK(out[0].key == L"known:258A:0138" && out[0].kind == DeviceKind::Mouse && out[0].via == L"2.4 GHz receiver");
    // The request read back, a level over 100, another command's reply, a short reply: nothing is shown.
    for (const Bytes& bad : { Padded(request, 520), Padded({ 0x09, 0x0C, 0x09, 0x01, 0x01, 0x00, 0x01, 0x00, 101 }, 520),
                              Padded({ 0x09, 0x09, 0x07, 0x00, 0x01, 0x00, 0x01, 0x00, 0x01 }, 520), request }) {
        Unplug(PollKnownReceivers);
        CHECK(Poll(PollKnownReceivers, c, [&](const Bytes&) { feature = bad; }).empty() && sent == 1);
    }
    Unplug(PollKnownReceivers);
    // The receiver's other collections get no request.
    CHECK(Poll(PollKnownReceivers, Coll(0x258A, 0x0138, 0xFF00, 1, 0, 0, 8), nullptr).empty() && sent == 0);
    CHECK(Poll(PollKnownReceivers, Coll(0x258A, 0x0138, 0xFF00, 1, 0, 0, 1032), nullptr).empty() && sent == 0);
}

Bytes NrfReply(BYTE type, BYTE percent) {
    Bytes r = Padded({ 0x41, 0, type, 1, 0, 0, percent }, 64);
    r[63] = (BYTE)(0xA1 - Sum(r, 0, 63));
    return r;
}

void TestDarmoshark() {
    const HidColl c = Coll(0x1915, 0x0723, 0xFF0A, 1, 65, 65, 0, 3);
    auto out = Poll(PollDarmosharkNrf, c, [](const Bytes&) { inputs.push_back(NrfReply(0x8E, 66)); });
    CHECK(out.size() == 1 && out[0].percent == 66 && out[0].name == L"Darmoshark M3 Pro Max");
    out = Poll(PollDarmosharkNrf, c, [](const Bytes&) { inputs.push_back(NrfReply(0x8C, 66)); });
    CHECK(out.size() == 1 && out[0].name == L"Darmoshark M3S Pro");
    CHECK(Poll(PollDarmosharkNrf, c, [](const Bytes&) { inputs.push_back(NrfReply(0x8D, 66)); }).empty());
    out = Poll(PollKnownReceivers, Coll(0x1915, 0x0728, 0xFF0A, 1, 65, 65, 0, 3),
               [](const Bytes&) { inputs.push_back(NrfReply(0x8C, 42)); });
    CHECK(out.size() == 1 && out[0].percent == 42 && out[0].name == L"WAIZOWL OGM 8K");
}

void TestMojhonBlitz2() {
    auto pad = [](const Bytes& q) {
        CHECK((q == Bytes{ 0, 0xA5, 0x04, 0x04, 0xAD }));
        Bytes r = Padded({ 0xA5, 6, 4, 80, 1 }, 64);
        r[5] = Sum(r, 0, 5);
        inputs.push_back(r);
    };
    auto out = Poll(PollMojhon, Coll(0x413D, 0x2104, 0xFF7A, 1, 65, 65), pad);
    CHECK(out.size() == 1 && out[0].percent == 80 && out[0].charging && out[0].name == L"MOJHON BLITZ 2");
    out = Poll(PollMojhon, Coll(0xE2B7, 0x122C, 0xFFAB, 1, 65, 65), pad);
    CHECK(out.size() == 1 && out[0].key == L"mojhon:122c" && out[0].vid == 0xE2B7);
}

void TestDeluxFamily() {
    auto mouse = [](const Bytes& q) {
        if (q[0] != 0x0C) return;
        feature = Padded({ 0x0C, 1, 0x20 }, 33);
        feature[6] = 1;
        feature[18] = 71;
    };
    auto out = Poll(PollMiscMice, Coll(0x248D, 0x5B5F, 0xFF00, 1, 0, 0, 33), mouse);
    CHECK(out.size() == 1 && out[0].percent == 71 && out[0].name == L"AULA SC580 SE" && out[0].via == L"2.4 GHz receiver");
    out = Poll(PollMiscMice, Coll(0x17EF, 0x61AF, 0xFF00, 1, 0, 0, 33), mouse);
    CHECK(out.size() == 1 && out[0].key == L"legion:m6x");
    out = Poll(PollMiscMice, Coll(0x248A, 0x5B2E, 0xFF00, 1, 0, 0, 33), mouse);
    CHECK(out.size() == 1 && out[0].key == L"delux:m800" && out[0].via == L"USB cable");
}

void TestSonix65() {
    // AULA F87S: 20 01 is answered with level 0, device info carries mode 2 and 95 %.
    auto out = Poll(PollSonix, Coll(0x0C45, 0xFEF9, 0xFF60, 0x61, 65, 65, 0, 3), [](const Bytes& q) {
        Bytes r(64, 0);
        if (q[1] == 0x20) {
            r[0] = 0x20, r[1] = 0x01;
        } else {
            r[0] = 0x55, r[1] = 0x10, r[2] = 24, r[3] = q[4], r[4] = q[5];
            if (!q[4]) r[8 + 16] = 2, r[8 + 17] = 95;
        }
        inputs.push_back(r);
    });
    CHECK(out.size() == 1 && out[0].percent == 95 && !out[0].charging);
    CHECK(Poll(PollSonix, Coll(0x0C45, 0xFEFE, 0xFF60, 0x61, 65, 65, 0, 3), nullptr).empty() && sent == 0);
}

void TestCherry() {
    auto out = Poll(PollCherry, Coll(0x046A, 0x01E4, 0xFF1C, 0x92, 64, 64), [](const Bytes& q) {
        CHECK(q[1] == 0x72 && q[3] == 0x1A);
        inputs.push_back(Padded({ 0x04, 0, 0, 0x1A, 3, 0, 0, 0, 88, 0 }, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 88 && out[0].name == L"CHERRY PIXIU 75");
}

void TestNearLink() {
    auto out = Poll(PollPressPlayIcarus, Coll(0x7768, 0x6426, 0xFFB2, 1, 64, 64), [](const Bytes& q) {
        CHECK(q[0] == 0x06);
        if (q[1] == 0x07) inputs.push_back(Padded({ 0x06, 0xFA, 3, 0, 0, 3, 57, 1 }, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 57 && out[0].charging && out[0].name == L"AJAZZ AJ159 NearLink");
    Unplug(PollPressPlayIcarus);
}

void TestKoneXpAirTurtleBeach() {
    // Captured (#4984): the feature report first holds an older reply, then the answer (40 %).
    static int reads;
    auto out = Poll(PollRoccat, Coll(0x10F5, 0x5017, 0xFF03, 0xFF00, 64, 30, 30, 2), [](const Bytes& q) {
        feature = Padded({ 0x06, q[1], q[2], 0x08, 0x11, 0x02, 0x01, 0x28 }, 30);
        ++reads;
    });
    CHECK(out.size() == 1 && out[0].percent == 40 && !out[0].charging && reads == 3);
    CHECK(out[0].name == L"Turtle Beach Kone XP Air");
}

void TestStealth600() {
    auto fragment = [](const std::string& s) {
        Bytes r(62, 0);
        r[0] = 0x07;
        r[1] = (BYTE)s.size();
        for (size_t i = 0; i < s.size(); i++) r[3 + i] = (BYTE)s[i];
        getInputs.push_back(r);
    };
    // Captured JSON (#243), split across reports as the dongle does.
    auto headset = [&](const Bytes& q) {
        CHECK(q[0] == 0x06 && q[1] == 0x16 && q[3] == 0x05 && q[4] == 0x5A && q[5] == 0x12 && q[9] == 0x48);
        fragment("{\"OR\":\"GSI\",\"KVP\":{\"200\":\"1\",\"210\":\"0\",");
        fragment("\"240\":\"7");
        fragment("1\",\"250\":\"1\",\"260\":\"50\"}}");
    };
    auto out = Poll(PollTurtleBeach, Coll(0x10F5, 0x2232, 0xFF13, 1, 62, 62), headset);
    CHECK(out.size() == 1 && out[0].percent == 71 && out[0].charging && out[0].key == L"turtlebeach:stealth600");
    // Off: no answer, so no level is made up.
    out = Poll(PollTurtleBeach, Coll(0x10F5, 0x2232, 0xFF13, 1, 62, 62), nullptr);
    CHECK(out.size() == 1 && out[0].percent == -1 && out[0].asleep);
}

Bytes Checked(Bytes r) {  // 17-byte frame that sums to 55
    r.resize(17, 0);
    r[16] = (BYTE)(0x55 - Sum(r, 0, 16));
    return r;
}

void TestGameboosterFamily() {
    auto mouse = [](const Bytes& q) {
        CHECK(q.size() == 41 && q[0] == 0x06 && q[3] == 0x81);
        feature = Padded({ 0x06, 0, 0, 0x81, q[4], 0, 0, 0, 3, 1, 0xE4, 3 }, 41);
    };
    auto out = Poll(PollGamebooster, Coll(0xB6A4, 0x40C1, 0xFF01, 1, 0, 0, 41, 2), mouse);
    CHECK(out.size() == 1 && out[0].percent == 100 && out[0].charging && out[0].name == L"AULA SC580 EVO");
    out = Poll(PollGamebooster, Coll(0x36A4, 0x4080, 0xFF01, 1, 0, 0, 41, 2), mouse);
    CHECK(out.size() == 1 && out[0].via == L"USB cable");
    // Captured (#4588): FURYCUBE G11, 10 in byte 2, 31 %. A reply without it is not taken.
    const HidColl g11 = Coll(0xB832, 0x0011, 0xFF01, 1, 0, 0, 41, 2);
    out = Poll(PollGamebooster, g11, [](const Bytes& q) {
        CHECK(q.size() == 41 && q[0] == 0x06 && q[1] == 0 && q[2] == 0x10 && q[3] == 0x81 && q[8] == 3);
        feature = Padded({ 0x06, 0, 0x10, 0x81, q[4], 0, 0, 0, 3, 1, 0x1F, 8 }, 41);
    });
    CHECK(out.size() == 1 && out[0].percent == 31 && !out[0].charging && out[0].via == L"2.4 GHz receiver");
    CHECK(Poll(PollGamebooster, g11, mouse).empty());
    CHECK(Poll(PollGamebooster, Coll(0xB6A4, 0x40C1, 0xFF01, 1, 0, 0, 65, 2), mouse).empty() && sent == 0);
}

void TestScyroxV12() {
    auto frame = [](BYTE stages) {
        Bytes r(64, 0);
        r[0] = 0x08, r[1] = 0x01, r[3] = 1, r[4] = r[5] = 2, r[7] = stages, r[20] = 73;
        return r;
    };
    const HidColl c = Coll(0x395A, 0x000A, 0xFF00, 2, 64, 64, 0, 2);
    auto out = Poll(PollScyrox, c, [&](const Bytes&) { inputs.push_back(frame(4)); });
    CHECK(out.size() == 1 && out[0].percent == 73 && out[0].name == L"Scyrox V12M Ultra");
    CHECK(Poll(PollScyrox, c, [&](const Bytes&) { inputs.push_back(frame(9)); }).empty());  // not a profile frame
    CHECK(Poll(PollScyrox, Coll(0x395A, 0x000E, 0xFF00, 2, 64, 64, 0, 2), nullptr).empty() && sent == 0);
}

void TestMchoseHeadsets() {
    auto out = Poll(PollMchoseHeadset, Coll(0x3837, 0x6013, 0xFF07, 0x222, 64, 64), [](const Bytes&) {
        inputs.push_back(Padded({ 0x55, 0xAA, 1, 0, 3, 0, 1, 0x0B, 1, 0xB2, 0 }, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 50 && out[0].charging && out[0].key == L"mchose:r9");
    const HidColl v9 = Coll(0x0D8C, 0x0343, 0xFF90, 1, 64, 64, 0, 0);
    out = Poll(PollKnownReceivers, v9, [](const Bytes&) { inputs.push_back(Padded({ 0x55, 0x65, 40, 2 }, 64)); });
    CHECK(out.size() == 1 && out[0].percent == 40 && out[0].kind == DeviceKind::Headset);
    CHECK(Poll(PollKnownReceivers, v9, [](const Bytes&) { inputs.push_back(Padded({ 0x55, 0x65, 40, 26 }, 64)); }).empty());
    Unplug(PollKnownReceivers);
}

std::vector<DeviceStatus> PollTwo(void (*poll)(PollContext&), const HidColl& a, const HidColl& b,
                                  std::function<void(const Bytes&)> onRequest) {
    device = std::move(onRequest);
    inputs.clear();
    PollContext ctx;
    ctx.colls = { a, b };
    poll(ctx);
    return ctx.out;
}

void TestCompxFeatureMice() {
    BYTE level = 64;
    auto mouse = [&level](const Bytes&) { inputs.push_back(Checked({ 0x09, 0x04, 0, 0, 0, 2, level, 1 })); };
    auto poll = [&](USHORT vid, USHORT pid, int iface) {
        return PollTwo(PollDareu, Coll(vid, pid, 0xFF02, 2, 0, 0, 17, iface), Coll(vid, pid, 0xFF01, 0, 17, 0, 0, iface), mouse);
    };
    auto out = poll(0x33E4, 0x00AA, 1);
    CHECK(out.size() == 1 && out[0].percent == 64 && out[0].charging && out[0].name == L"G-Wolves Hati S");
    CHECK(poll(0x3554, 0xFD01, 3).size() == 1);
    CHECK(poll(0x25A7, 0xFA92, 1).size() == 1);
    level = 8;  // 8 % or 80 %: not shown on the Areson vendor id
    CHECK(poll(0x25A7, 0xFA92, 1).empty());
    CHECK(poll(0x33E4, 0x00AA, 1).size() == 1);
}

void TestRapooAsked() {
    auto out = PollTwo(PollRapoo, Coll(0x24AE, 0x189E, 0xFF01, 1, 8, 0), Coll(0x24AE, 0x189E, 0xFF02, 1, 65, 65, 9, 2),
                       [](const Bytes& q) {
                           CHECK((q == Bytes{ 0, 0x80, 1, 0, 0, 0, 0, 0, 0x7E }));
                           inputs.push_back({ 0x06, 0x56, 81, 0, 0, 0, 0, 0 });
                       });
    CHECK(out.size() == 1 && out[0].percent == 81 && out[0].name == L"Rapoo VT9SE PLUS");
}

void TestLegionM5() {
    auto out = Poll(PollKnownReceivers, Coll(0x17EF, 0x617E, 0xFF00, 1, 0, 0, 8), [](const Bytes& q) {
        feature = Padded({ 5, q[1], (BYTE)(q[1] == 0x80 ? 1 : 0x11), 66 }, 8);
    });
    CHECK(out.size() == 1 && out[0].percent == 66 && out[0].name == L"Lenovo Legion M5");
    Unplug(PollKnownReceivers);
}

void TestGamepads() {
    auto g7 = [](const Bytes& q) {
        CHECK(q[0] == 0x0F && q[1] == 0xF2);
        Bytes r(64, 0);
        r[0] = 0x12, r[35] = 1, r[36] = 90;
        inputs.push_back(r);
    };
    auto out = Poll(PollGameSirCyclone, Coll(0x3537, 0x1022, 0xFFF0, 0x40, 64, 64), g7);
    CHECK(out.size() == 1 && out[0].percent == 90 && out[0].charging && out[0].name == L"GameSir G7 Pro");
    // A pad with the BLITZ 2 layout that never answers is not claimed.
    CHECK(Poll(PollMojhon, Coll(0x413D, 0x2204, 0xFF7A, 1, 65, 65), nullptr).empty() && sent == 1);
}

// ---- fourth batch ----

void TestZhuAudio() {
    // Requests as captured (issue #5026); the level push as captured at 20 %.
    const Bytes hellos[] = {
        { 0xCD, 7, 0xAA, 0x5A, 0xCC, 0x80, 0x51, 1, 2 }, { 0xCD, 7, 0xAA, 0x5A, 0xCC, 0x41, 0x91, 1, 3 },
        { 0xCD, 7, 0xAA, 0x5A, 0xCC, 0x00, 0x53, 1, 4 }, { 0xCD, 7, 0xAA, 0x5A, 0xCC, 0xC1, 0x93, 1, 5 },
        { 0xCD, 7, 0xAA, 0x5A, 0xCC, 0x81, 0x92, 1, 6 }, { 0xCD, 7, 0xAA, 0x5A, 0xCC, 0x40, 0x52, 1, 7 },
    };
    const Bytes subscribe = { 0xCD, 0xEE, 0x80, 0, 0x13, 0, 0xFF, 7, 0x0F, 0xFE, 5, 7, 4, 6, 0x24,
                              0x1B, 0x22, 0x2C, 0x1C, 0x2D, 0x26, 0x27, 0x1F, 0x2E, 0xAA };
    const Bytes level = { 0xCE, 0xEE, 0x80, 0, 8, 0, 0xFF, 7, 4, 7, 20, 0, 0, 0xAA };
    const Bytes other = { 0xCE, 0xEE, 0x80, 0, 8, 0, 0xFF, 7, 4, 0, 0, 7, 0, 0xAA };  // not decoded
    const HidColl c = Coll(0x3654, 0x5055, 0xFF05, 1, 64, 64, 0, 4);
    int n = 0;
    auto headset = [&](const Bytes& q) {
        CHECK(q == Padded(n < 6 ? hellos[n] : subscribe, 64));
        if (n++ == 6) inputs = { Padded(other, 64), Padded(level, 64) };
    };
    // The undecoded frame answers the first subscribe, the level is read while the second one is sent.
    auto out = Poll(PollZhuAudio, c, [&](const Bytes& q) { if (n < 7) headset(q); });
    CHECK(out.size() == 1 && out[0].percent == 20 && !out[0].charging && out[0].kind == DeviceKind::Headset);
    CHECK(Poll(PollZhuAudio, c, nullptr).size() == 1 && sent == 0);  // not asked again right away
    Unplug(PollZhuAudio);
    CHECK(Poll(PollZhuAudio, c, [&](const Bytes&) { inputs.push_back(Padded(other, 64)); }).empty());
    Unplug(PollZhuAudio);
    CHECK(Poll(PollZhuAudio, Coll(0x3654, 0x4255, 0xFF05, 1, 64, 64, 0, 4), nullptr).empty() && sent == 0);
}

void TestXiberiaAndCMedia() {
    const HidColl k06 = Coll(0x36F9, 0xF002, 0xFF90, 1, 64, 64, 0, 0);
    auto out = Poll(PollKnownReceivers, k06, [](const Bytes& q) {
        if (q[1] == 0x65 && q[2] == 0) inputs.push_back(Padded({ 0x55, 0x65, 0, 77 }, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 77 && out[0].kind == DeviceKind::Headset);
    // A receiver that only echoes every request (issue #4309) shows nothing.
    CHECK(Poll(PollKnownReceivers, k06, [](const Bytes& q) { inputs.push_back(Padded(q, 64)); }).empty());
    Unplug(PollKnownReceivers);
    // The BLK shape comes last.
    out = Poll(PollKnownReceivers, Coll(0x36F9, 0xC009, 0xFF90, 1, 64, 64, 0, 0), [](const Bytes& q) {
        inputs.push_back(Padded(q[2] == 1 && q[1] == 0x65 ? Bytes{ 0x55, 0x65, 45, 2 } : q, 64));
    });
    CHECK(out.size() == 1 && out[0].percent == 45 && out[0].name == L"XIBERIA K03S");
    Unplug(PollKnownReceivers);
    out = Poll(PollKnownReceivers, Coll(0x0D8C, 0x033B, 0xFF90, 1, 64, 64, 0, 0),
               [](const Bytes&) { inputs.push_back(Padded({ 0x55, 0x65, 60, 3 }, 64)); });
    CHECK(out.size() == 1 && out[0].percent == 60 && out[0].charging && out[0].name == L"Lunacy Louder");
    Unplug(PollKnownReceivers);
    // Dongles whose owners got no reply are never asked.
    for (auto [vid, pid] : { std::pair<USHORT, USHORT>{ 0x39A5, 0x3D21 }, { 0x10D6, 0x4801 }, { 0x10D6, 0x4802 } })
        CHECK(Poll(PollKnownReceivers, Coll(vid, pid, 0xFF90, 1, 64, 64, 0, 0), nullptr).empty() && sent == 0);
}

void TestHecate() {
    const HidColl g3 = Coll(0x35BB, 0xA226, 0xFF02, 2, 64, 64, 0, 3);
    auto headset = [](const Bytes& q) {
        CHECK((q == Bytes{ declaredReport, 0x35, 0xBB, 1 }));
        inputs.push_back(Padded({ q[0], 0x35, 0xBB, (BYTE)(q[0] == 0xD0 ? 0x0A : 0x07), 0, 1, 83, 1 }, 64));
    };
    for (BYTE report : { (BYTE)0xD0, (BYTE)0xE0 }) {
        declaredReport = report;
        auto out = Poll(PollKnownReceivers, g3, headset);
        CHECK(out.size() == 1 && out[0].percent == 83 && out[0].charging && sent == 1);
        CHECK(out[0].kind == DeviceKind::Headset);
        Unplug(PollKnownReceivers);
    }
    declaredReport = 0;  // a collection without these reports gets no request
    CHECK(Poll(PollKnownReceivers, g3, headset).empty() && sent == 0);
    Unplug(PollKnownReceivers);
    declaredReport = 0xD0;
    CHECK(Poll(PollKnownReceivers, Coll(0x35BB, 0xA209, 0xFF02, 2, 64, 64, 0, 3), headset).empty() && sent == 0);
    declaredReport = 0;
}

void TestNearLinkMice() {
    auto mouse = [](const Bytes& q) {
        CHECK(q[0] == 0xA0 && q[1] == 2 && q[2] == 0);
        Bytes r = Padded({ 0xA1, 2 }, 64);
        inputs.push_back(r);  // no level marker: skipped
        r[20] = 2, r[21] = 0x25, r[22] = 73;
        inputs.push_back(r);
    };
    auto out = Poll(PollKnownReceivers, Coll(0x363C, 0xFF9D, 0xFFA0, 2, 64, 256), mouse);
    CHECK(out.size() == 1 && out[0].percent == 73 && lastRequest.size() == 256 && out[0].kind == DeviceKind::Mouse);
    out = Poll(PollKnownReceivers, Coll(0x369B, 0x0044, 0xFFA0, 2, 64, 64), mouse);
    CHECK(out.size() == 1 && lastRequest.size() == 64);
    Unplug(PollKnownReceivers);
}

void TestBeiYingMice() {
    // Answers only the RK variant (sequence number 2); an unlinked receiver's zero level is not shown.
    BYTE level = 0x80 | 52, sn = 2;
    auto mouse = [&](const Bytes& q) {
        CHECK(q[0] == 3 && q[5] == 0x4F && q[6] == 0x81);
        feature = q[4] == sn ? Padded({ 3, 0x50, 0, 0x0B, sn, 1, level }, 64) : Bytes(64, 0);
    };
    const HidColl vk = Coll(0x374A, 0xA308, 0xFF00, 1, 0, 0, 64, 2);
    auto out = Poll(PollEweadn, vk, mouse);
    CHECK(out.size() == 1 && out[0].percent == 52 && out[0].charging && out[0].name == L"Valkyrie M2 Pro");
    sn = 0;
    out = Poll(PollEweadn, vk, mouse);
    CHECK(out.size() == 1 && out[0].key == L"beiying:374A:A308");
    level = 0;
    CHECK(Poll(PollEweadn, vk, mouse).empty());
    CHECK(Poll(PollEweadn, Coll(0x41E4, 0x2001, 0xFF00, 1, 0, 0, 64, 2), mouse).empty() && sent == 0);
}

void TestRazerHeadsets() {
    bool coversId = false;
    auto kraken = [&](const Bytes& q) {
        CHECK(q[0] == 2 && (q[10] == 0x21 || q[10] == 0x2A));
        Bytes r = Padded({ 2, 2, q[2], 0, 0, 0, 5, 0, 0x80, q[9], q[10], 1, 1, (BYTE)(q[10] == 0x21 ? 64 : 1) }, 64);
        for (int i = coversId ? 0 : 1; i < 62; i++) r[62] ^= r[i];
        inputs.push_back(r);
    };
    auto out = Poll(PollRazerHeadsets, Coll(0x1532, 0x056C, 0xFF14, 1, 64, 64, 9, 5), kraken);
    CHECK(out.size() == 1 && out[0].percent == 64 && out[0].charging && out[0].name == L"Razer Kraken V4");
    coversId = true;
    out = Poll(PollRazerHeadsets, Coll(0x1532, 0x0568, 0xFF00, 1, 64, 64, 0, 4), kraken);
    CHECK(out.size() == 1 && out[0].percent == 64 && out[0].name == L"Razer Kraken V4 Pro");
    out = Poll(PollRazerHeadsets, Coll(0x1532, 0x056E, 0xFF14, 1, 64, 64, 9, 3), [&](const Bytes& q) {
        CHECK(q[9] == 0);  // on its cable the headset itself is asked
        kraken(q);
    });
    CHECK(out.size() == 1 && out[0].via == L"USB cable");
    // A damaged reply is not a level.
    CHECK(Poll(PollRazerHeadsets, Coll(0x1532, 0x0588, 0xFF14, 1, 64, 64, 9, 5), [&](const Bytes& q) {
              kraken(q);
              inputs.back()[62] ^= 0x40;
          }).empty());
}

void TestSmallTables() {
    auto out = Poll(PollMchoseKeyboard, Coll(0x3837, 0x2020, 1, 0, 65, 65), [](const Bytes&) {
        Bytes r = Padded({ 0xAA, 5, 0, 0, 56 }, 64);
        r[40] = 85;
        r[3] = Sum(r, 4, 64);
        inputs.push_back(r);
    });
    CHECK(out.size() == 1 && out[0].percent == 85 && out[0].via == L"USB cable" && out[0].name == L"MCHOSE K99 V3");
    // Rapoo receivers that push the 7-byte status; nothing is sent.
    device = nullptr;
    inputs = { { 0xBB, 0xB0, 0x41, 0x40, 0x06, 0x01, 0x28 } };
    PollContext ctx;
    ctx.colls = { Coll(0x24AE, 0x1870, 0xFF00, 2, 7, 0) };
    sent = 0;
    PollRapoo(ctx);
    CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 40 && sent == 0);
    // HyperX Cloud Flight 2
    out = Poll(PollHyperX, Coll(0x03F0, 0x0AC1, 0xFF13, 1, 62, 62, 0, 3), [](const Bytes& q) {
        Bytes r = Padded({ 0x66, q[1], (BYTE)(q[1] == 0x82) }, 62);
        if (q[1] == 0x89) r[2] = 0x0F, r[3] = 0xA0, r[4] = 91;
        inputs.push_back(r);
    });
    CHECK(out.size() == 1 && out[0].percent == 91 && out[0].name == L"HyperX Cloud Flight 2 Wireless");
}

}  // namespace

int main() {
    TestCompx();
    TestSilentDeviceIsLeftAlone();
    TestEvision();
    TestOtherFamilies();
    TestFeature09();
    TestDarmoshark();
    TestMojhonBlitz2();
    TestDeluxFamily();
    TestSonix65();
    TestCherry();
    TestNearLink();
    TestKoneXpAirTurtleBeach();
    TestStealth600();
    TestGameboosterFamily();
    TestScyroxV12();
    TestMchoseHeadsets();
    TestCompxFeatureMice();
    TestRapooAsked();
    TestLegionM5();
    TestGamepads();
    TestZhuAudio();
    TestXiberiaAndCMedia();
    TestHecate();
    TestNearLinkMice();
    TestBeiYingMice();
    TestRazerHeadsets();
    TestSmallTables();
    std::puts("requested devices tests passed");
}
