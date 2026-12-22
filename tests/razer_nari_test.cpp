// Razer Nari family: exercise the production headset poller with simulated feature reports.
#include "../src/drivers/drivers.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
std::vector<BYTE> reply;
int sets = 0;

// Real reply of a Nari (051C) on battery: 3552 mV, level 30 (Modzeleczek/RazerNariBatteryLevel).
std::vector<BYTE> Capture() {
    std::vector<BYTE> r = { 0xFF, 0x0F, 0x05, 0xFE, 0x12, 0x04, 0x1F, 0x08, 0x05, 0x03, 0x05, 0x02, 0x0D, 0xE0, 0x1E };
    r.resize(64, 0);
    return r;
}

HidColl Collection(USHORT pid, int iface = 5, USHORT page = 0xFF00, USHORT feature = 64) {
    HidColl c;
    c.vid = 0x1532; c.pid = pid; c.iface = iface;
    c.caps.UsagePage = page; c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = 64;
    c.caps.OutputReportByteLength = 64;
    c.caps.FeatureReportByteLength = feature;
    return c;
}

PollContext Poll(const HidColl& c) {
    sets = 0;
    PollContext ctx;
    ctx.colls = { c };
    PollRazerHeadsets(ctx);
    return ctx;
}

DeviceStatus One(const HidColl& c) {
    auto ctx = Poll(c);
    CHECK(ctx.out.size() == 1 && ctx.IsClaimed(c.vid, c.pid) && sets == 1);
    return ctx.out.front();
}
} // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; return true; }
bool HidDev::OpenFeatureOnly(const HidColl& c) { return Open(c); }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>&, int) { CHECK(!"no output report may be sent"); return false; }
int HidDev::Read(std::vector<BYTE>&, int) { return -1; }
bool HidDev::SetFeature(const std::vector<BYTE>& b) {
    const std::vector<BYTE> request = { 0xFF, 0x0A, 0x00, 0xFD, 0x04, 0x12, 0xF1, 0x02, 0x05 };
    CHECK(b.size() >= request.size() && std::equal(request.begin(), request.end(), b.begin()));
    ++sets;
    return true;
}
bool HidDev::GetFeature(BYTE id, std::vector<BYTE>& r) { CHECK(id == 0xFF); r = reply; return true; }
bool HidDev::GetInputReport(BYTE, std::vector<BYTE>&) { return false; }
std::wstring Hex4(USHORT v) { wchar_t b[8]; swprintf(b, 8, L"%04X", v); return b; }
int Clamp100(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
int MapTo100(int v, int lo, int hi) { return Clamp100((v - lo) * 100 / (hi - lo)); }

int main() {
    const struct { USHORT pid; const wchar_t* name; } models[] = {
        { 0x051C, L"Razer Nari" }, { 0x051A, L"Razer Nari Ultimate" }, { 0x051E, L"Razer Nari Essential" } };
    for (const auto& m : models) {
        reply = Capture();
        DeviceStatus s = One(Collection(m.pid));
        CHECK(s.name == m.name && s.kind == DeviceKind::Headset && s.connected);
        CHECK(s.percent == 30 && s.millivolts == 3552 && !s.charging && !s.full);

        reply[9] = 0x05;  // charging: the level byte is not trusted
        s = One(Collection(m.pid));
        CHECK(s.connected && s.charging && !s.full && s.percent < 0);

        reply[9] = 0x06; reply[14] = 100;
        s = One(Collection(m.pid));
        CHECK(s.connected && !s.charging && s.full && s.percent == 100);

        reply = Capture(); reply[1] = 0x01; reply[2] = 0x00;  // headset off: the receiver repeats an old answer
        CHECK(!One(Collection(m.pid)).connected);

        reply = Capture(); reply[7] = 0x00;  // some other reply
        CHECK(Poll(Collection(m.pid)).out.empty());

        reply = Capture();
        CHECK(Poll(Collection(m.pid, 3)).out.empty() && sets == 0);
        CHECK(Poll(Collection(m.pid, 5, 0xFFC0)).out.empty() && sets == 0);
        CHECK(Poll(Collection(m.pid, 5, 0xFF00, 0)).out.empty() && sets == 0);
    }

    // The BlackShark V2 Pro (2020) shares the reply but keeps its power state in byte 11 only.
    reply = Capture(); reply[9] = 0x05;
    CHECK(!One(Collection(0x0528, 3)).charging);
    reply[11] = 0x09;
    CHECK(One(Collection(0x0528, 3)).charging);
    std::puts("Razer Nari tests passed.");
}
