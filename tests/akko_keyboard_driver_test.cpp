// Exercise the Akko 2.4G keyboard receiver driver (25A7:2420) without HID hardware. Unless a comment says
// otherwise, every frame below was read from a real receiver (docs/akko_keyboard_receiver.md).
#include "../src/drivers/drivers.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <deque>
#include <map>

namespace {

constexpr BYTE kStatus = 0x83, kLinkQuery = 0xFD, kBattery = 0xFB;

// What GetFeature returns for each command, in order; all zeros once a command's frames are used up.
using Script = std::map<BYTE, std::vector<std::vector<BYTE>>>;

std::map<BYTE, std::deque<std::vector<BYTE>>> frames;
std::vector<std::vector<BYTE>> writes;  // every SetFeature request
BYTE command = 0;                       // the command of the last request
bool openOk = true, setOk = true, getOk = true;
int opens = 0;

HidColl Collection() {
    HidColl c;
    c.vid = 0x25A7;
    c.pid = 0x2420;
    c.iface = 0;
    c.caps.UsagePage = 0x0001;
    c.caps.Usage = 0x0006;
    c.caps.InputReportByteLength = 9;
    c.caps.OutputReportByteLength = 2;
    c.caps.FeatureReportByteLength = 65;
    c.product = L"2.4G Wireless Device";
    return c;
}

// A 64-byte payload as the receiver sent it, after the report id byte.
std::vector<BYTE> Payload(std::initializer_list<BYTE> head) {
    std::vector<BYTE> r(64, 0);
    std::copy(head.begin(), head.end(), r.begin());
    return r;
}

// A 65-byte request as the driver must send it: report id 0, the command, zeros.
std::vector<BYTE> Request(BYTE command) {
    std::vector<BYTE> r(65, 0);
    r[1] = command;
    return r;
}

std::vector<BYTE> StatusRequest() {
    std::vector<BYTE> r = Request(kStatus);
    r[8] = 0x7C;
    return r;
}

const std::vector<BYTE> kLinked = Payload({ 0xAA, 0x55, 0x01 });
const std::vector<BYTE> kStatusEcho = Payload({ 0x83, 0, 0, 0, 0, 0, 0, 0x7C });

PollContext Run(Script script, HidColl c = Collection(), bool open = true, bool set = true, bool get = true) {
    frames.clear();
    for (auto& [cmd, list] : script) frames[cmd].assign(list.begin(), list.end());
    writes.clear();
    opens = 0;
    openOk = open;
    setOk = set;
    getOk = get;
    PollContext ctx;
    ctx.colls = { c };
    PollAkkoKeyboard(ctx);
    return ctx;
}

void Reported(const PollContext& ctx, int percent, bool asleep, bool charging = false) {
    assert(ctx.out.size() == 1);
    const DeviceStatus& s = ctx.out[0];
    assert(s.key == L"akko:25a7:2420");
    assert(s.name == L"Akko wireless keyboard");
    assert(s.kind == DeviceKind::Keyboard);
    assert(s.via == L"2.4 GHz receiver");
    assert(s.percent == percent && s.asleep == asleep && s.charging == charging && s.connected);
    assert(ctx.IsClaimed(0x25A7, 0x2420));
}

void Sent(std::vector<std::vector<BYTE>> expected) { assert(writes == expected); }

void NotReported(const PollContext& ctx) { assert(ctx.out.empty() && !ctx.IsClaimed(0x25A7, 0x2420)); }

}  // namespace

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    c_ = c;
    ++opens;
    return openOk;
}
void HidDev::Close() {}
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    writes.push_back(data);
    command = data[1];
    return setOk;
}
bool HidDev::GetFeature(BYTE reportId, std::vector<BYTE>& out) {
    assert(reportId == 0);
    if (!getOk) return false;
    out.assign(65, 0);
    auto& list = frames[command];
    if (!list.empty()) {
        std::copy(list.front().begin(), list.front().end(), out.begin() + 1);
        list.pop_front();
    }
    return true;
}
std::wstring HidProduct(const HidColl& c) { return c.product; }

int main() {
    // First poll on the captured keyboard: 0x83 answers all zeros (four reads), then FD and FB.
    Reported(Run({ { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x01, 0x3A, 0x00, 0x01 }) } } }), 58, false);
    Sent({ StatusRequest(), Request(kLinkQuery), Request(kBattery) });

    // Idle, about two minutes after the last keypress: the level is kept and shown dimmed. 0x83 is left out.
    Reported(Run({ { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x01, 0x3D, 0x01, 0x01 }) } } }), 61, true);
    Sent({ Request(kLinkQuery), Request(kBattery) });

    // Asleep or away: the receiver cannot read the keyboard and keeps its level.
    Reported(Run({ { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x00, 0x3D, 0x01, 0x00 }) } } }), 61, true);

    // Linked, but no frame this time: shown dimmed, without a new level.
    Reported(Run({ { kLinkQuery, { kLinked } } }), -1, true);

    // A frame that is no battery reply is not taken as one: nothing is reported.
    NotReported(Run({ { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x07, 0x3A, 0x00, 0x01 }) } } }));

    // No keyboard on 2.4 GHz, or another protocol: FD is not answered as this one does, so FB is never
    // sent, nothing is reported, and the next poll asks 0x83 again.
    NotReported(Run({ { kLinkQuery, { Payload({ 0x55, 0xAA, 0x01 }) } } }));
    Sent({ Request(kLinkQuery) });

    // The ROYALAXE R87 family: level and charging flag from 0x83 (layout from s0ng1v/Octans; not seen on
    // the hardware the frames above come from).
    Reported(Run({ { kStatus, { Payload({ 0x00, 0x3C, 0x01, 0x01, 0x00, 0x01 }) } } }), 60, false, true);
    Sent({ StatusRequest() });
    Reported(Run({ { kStatus, { Payload({ 0x00, 0x3C, 0x00, 0x01, 0x00, 0x01 }) } } }), 60, false);

    // Not linked: shown dimmed, without a new level.
    Reported(Run({ { kStatus, { Payload({ 0x00, 0x3C, 0x00, 0x00, 0x00, 0x00 }) } } }), -1, true);

    // An answer of another shape ends the poll; no other query is sent.
    NotReported(Run({ { kStatus, { Payload({ 0x00, 0x33, 0x00, 0x01, 0x01, 0x01 }) } } }));
    Sent({ StatusRequest() });

    // All zeros to 0x83: on to FD and FB.
    Reported(Run({ { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x01, 0x50, 0x00, 0x01 }) } } }), 80, false);
    Sent({ StatusRequest(), Request(kLinkQuery), Request(kBattery) });

    // An echo of the request is not an answer either.
    NotReported(Run({}));
    Reported(Run({ { kStatus, { kStatusEcho, kStatusEcho, kStatusEcho, kStatusEcho } },
                   { kLinkQuery, { kLinked } },
                   { kBattery, { Payload({ 0x01, 0x4B, 0x00, 0x01 }) } } }),
              75, false);
    Sent({ StatusRequest(), Request(kLinkQuery), Request(kBattery) });

    // Only this receiver's keyboard collection is opened.
    for (int field = 0; field < 6; ++field) {
        HidColl c = Collection();
        if (field == 0) ++c.vid;
        if (field == 1) ++c.pid;
        if (field == 2) ++c.iface;
        if (field == 3) ++c.caps.UsagePage;
        if (field == 4) ++c.caps.Usage;
        if (field == 5) --c.caps.FeatureReportByteLength;
        NotReported(Run({ { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x01, 0x50, 0x00, 0x01 }) } } }, c));
        assert(opens == 0 && writes.empty());
    }

    PollContext claimed;
    claimed.colls = { Collection() };
    claimed.Claim(0x25A7, 0x2420);
    opens = 0;
    PollAkkoKeyboard(claimed);
    assert(opens == 0);

    // A receiver that cannot be opened, written or read is not reported.
    const Script linked = { { kLinkQuery, { kLinked } }, { kBattery, { Payload({ 0x01, 0x50, 0x00, 0x01 }) } } };
    NotReported(Run(linked, Collection(), false));
    NotReported(Run(linked, Collection(), true, false));
    NotReported(Run(linked, Collection(), true, true, false));

    // A receiver that names its keyboard keeps that name.
    HidColl named = Collection();
    named.product = L"Akko 2.4G Wireless Keyboard";
    auto ctx = Run(linked, named);
    assert(ctx.out.size() == 1 && ctx.out[0].name == L"Akko 2.4G Wireless Keyboard");

    std::puts("akko_keyboard_driver_test: ok");
}
