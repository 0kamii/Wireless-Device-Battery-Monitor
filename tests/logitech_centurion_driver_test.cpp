// Production Logitech Centurion poller with a simulated HID transport (no hardware required).
#include "../src/drivers/drivers.h"

#include <cstdio>

namespace {
int failures = 0, opens = 0, writes = 0, reads = 0;
std::vector<std::vector<BYTE>> replies, sent;
const char* current = "";

void Check(bool ok, const char* expression, int line) {
    if (!ok) { std::printf("FAIL %s:%d %s\n", current, line, expression); ++failures; }
}
#define CHECK(x) Check((x), #x, __LINE__)

HidColl G325Collection(const wchar_t* path = L"g325-dongle") {
    HidColl c;
    c.vid = 0x046D; c.pid = 0x0B21; c.iface = 3;
    c.path = path;
    c.caps.UsagePage = 0xFFA0; c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    return c;
}

PollContext Context(const wchar_t* path = L"g325-dongle") {
    opens = writes = reads = 0;
    replies.clear(); sent.clear();
    PollContext ctx;
    ctx.colls = { G325Collection(path) };
    return ctx;
}

std::vector<BYTE> Frame5023(std::initializer_list<BYTE> payload) {
    std::vector<BYTE> f(64, 0);
    f[0] = 0x50;
    f[1] = 0x23;
    f[2] = (BYTE)(payload.size() + 1);
    f[3] = 0x00;
    size_t i = 4;
    for (BYTE b : payload) f[i++] = b;
    return f;
}

const DeviceStatus* Only(const PollContext& ctx) { return ctx.out.size() == 1 ? &ctx.out[0] : nullptr; }
}  // namespace

std::wstring Hex4(USHORT v) { wchar_t b[8]; swprintf(b, 8, L"%04X", v); return b; }
bool HidDev::Open(const HidColl& c) { ++opens; c_ = c; return true; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::SetFeature(const std::vector<BYTE>&) { return false; }
bool HidDev::Write(const std::vector<BYTE>& data, int timeoutMs) {
    ++writes;
    sent.push_back(data);
    CHECK(timeoutMs > 0 && timeoutMs <= 500);
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    ++reads;
    CHECK(timeoutMs > 0 && timeoutMs <= 1500);
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return static_cast<int>(out.size());
}

int main() {
    current = "G325 battery level + voltage as captured from real hardware (3674 mV -> 11 %, discharging)";
    auto ctx = Context(L"g325-case-1");
    replies = {
        Frame5023({ 0x00, 0x01, 0x03, 0x00, 0x01 }),                                                        // bridge = 0x03
        Frame5023({ 0x03, 0x11 }),                                                                          // receiver ACK
        Frame5023({ 0x03, 0x10, 0x00, 0x06, 0x00, 0x00, 0x01, 0x07, 0x00, 0x03 }),                          // battery = 0x07
        Frame5023({ 0x03, 0x11 }),                                                                          // receiver ACK
        Frame5023({ 0x03, 0x10, 0x00, 0x06, 0x00, 0x07, 0x01, 0x0A, 0x0A, 0x00 }),                          // fn 0: 10 %, discharging
        Frame5023({ 0x03, 0x11 }),                                                                          // receiver ACK
        Frame5023({ 0x03, 0x10, 0x00, 0x0B, 0x00, 0x07, 0x11, 0x0E, 0x5A, 0x00, 0x1A, 0x00, 0x1B, 0xFF, 0xFF }),  // fn 1: 3674 mV
    };
    PollLogitechCenturion(ctx);
    CHECK(writes == 4 && ctx.IsClaimed(0x046D, 0x0B21));
    CHECK(sent.size() == 4);
    CHECK(sent[0] == Frame5023({ 0x00, 0x01, 0x00, 0x03 }));
    CHECK(sent[1] == Frame5023({ 0x03, 0x11, 0x00, 0x05, 0x00, 0x00, 0x01, 0x01, 0x04 }));
    CHECK(sent[2] == Frame5023({ 0x03, 0x11, 0x00, 0x03, 0x00, 0x07, 0x01 }));
    CHECK(sent[3] == Frame5023({ 0x03, 0x11, 0x00, 0x03, 0x00, 0x07, 0x11 }));
    if (auto s = Only(ctx)) {
        CHECK(s->percent == 11 && s->millivolts == 3674 && s->connected && !s->charging && !s->full);
        CHECK(s->vid == 0x046D && s->key == L"logi-centurion:0B21");
        CHECK(s->name == L"Logitech G325 LIGHTSPEED" && s->kind == DeviceKind::Headset);
        CHECK(s->via == L"2.4 GHz receiver");
    } else CHECK(false);

    current = "G325 discharging interpolates 1 % resolution from millivolts even when fn 0 stays coarse";
    ctx = Context(L"g325-case-1");
    replies = {
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x06, 0x00, 0x07, 0x01, 0x0A, 0x0A, 0x00 }),                                // fn 0 still 10 %
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x0B, 0x00, 0x07, 0x11, 0x0E, 0x48, 0x00, 0x1A, 0x00, 0x1B, 0xFF, 0xFF }),  // 3656 mV -> 7 %
    };
    PollLogitechCenturion(ctx);
    CHECK(writes == 2);  // reuses cached bridge and battery indexes
    if (auto s = Only(ctx)) {
        CHECK(s->percent == 7 && s->millivolts == 3656 && s->connected && !s->charging);
    } else CHECK(false);

    current = "G325 while charging keeps firmware fn 0 percentage (avoids charging voltage spike)";
    ctx = Context(L"g325-case-1");
    replies = {
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x06, 0x00, 0x07, 0x01, 0x32, 0x32, 0x01 }),                                // 50 %, charging
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x0B, 0x00, 0x07, 0x11, 0x0F, 0xF0, 0x00, 0x1D, 0x00, 0x1E, 0xFF, 0xFF }),  // 4080 mV on charger
    };
    PollLogitechCenturion(ctx);
    if (auto s = Only(ctx)) {
        CHECK(s->percent == 50 && s->millivolts == 4080 && s->connected && s->charging && !s->full);
    } else CHECK(false);

    current = "G325 full state 3 keeps firmware fn 0 percentage";
    ctx = Context(L"g325-case-1");
    replies = {
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x06, 0x00, 0x07, 0x01, 0x64, 0x64, 0x03 }),  // 100 %, charged
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x0B, 0x00, 0x07, 0x11, 0x10, 0x5E, 0x00, 0x1B, 0x00, 0x1C, 0xFF, 0xFF }),  // 4190 mV
    };
    PollLogitechCenturion(ctx);
    if (auto s = Only(ctx)) {
        CHECK(s->percent == 100 && s->millivolts == 4190 && s->connected && !s->charging && s->full);
    } else CHECK(false);

    current = "G325 falls back to fn 0 cleanly if fn 1 does not answer";
    ctx = Context(L"g325-case-1");
    replies = {
        Frame5023({ 0x03, 0x11 }),
        Frame5023({ 0x03, 0x10, 0x00, 0x06, 0x00, 0x07, 0x01, 0x28, 0x28, 0x00 }),  // 40 %, discharging
    };
    PollLogitechCenturion(ctx);
    if (auto s = Only(ctx)) {
        CHECK(s->percent == 40 && s->millivolts == 0 && s->connected && !s->charging);
    } else CHECK(false);

    current = "G325 offline: receiver returns bridged error";
    ctx = Context(L"g325-case-offline");
    replies = {
        Frame5023({ 0x00, 0x01, 0x03, 0x00, 0x01 }),
        Frame5023({ 0xFF, 0x03, 0x11, 0x05 }),
    };
    PollLogitechCenturion(ctx);
    if (auto s = Only(ctx)) {
        CHECK(!s->connected && s->percent == -1);
        CHECK(s->key == L"logi-centurion:0B21" && s->name == L"Logitech G325 LIGHTSPEED");
    } else CHECK(false);

    current = "G325 ignores non-FFA0 collections (such as FF13 RACE or 000C consumer)";
    ctx = Context(L"g325-wrong-page");
    ctx.colls[0].caps.UsagePage = 0xFF13;
    ctx.colls[0].caps.InputReportByteLength = ctx.colls[0].caps.OutputReportByteLength = 62;
    PollLogitechCenturion(ctx);
    CHECK(ctx.out.empty() && opens == 0);

    current = "claimed device is skipped";
    ctx = Context(L"g325-claimed");
    ctx.Claim(0x046D, 0x0B21);
    PollLogitechCenturion(ctx);
    CHECK(ctx.out.empty() && opens == 0);

    if (failures) { std::printf("Logitech Centurion: %d failed checks\n", failures); return 1; }
    std::puts("Logitech Centurion tests passed (G325 battery, live mV interpolation, charging, full, fallback, offline, strict matching).");
}
