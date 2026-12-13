// Hub "55 65" headset poller with a simulated HID transport: the confirmed MCHOSE X9 entry and the
// reply-gated VXE V1 / Havit H2039BG dongles (10D6:0016 / 10D6:B011).
#include "../src/drivers/drivers.h"

#include <cstdio>

namespace {
int failures = 0, writes = 0;
std::vector<std::vector<BYTE>> replies;
const char* current = "";
std::wstring product;

void Check(bool ok, const char* expression, int line) {
    if (!ok) { std::printf("FAIL %s:%d %s\n", current, line, expression); ++failures; }
}
#define CHECK(x) Check((x), #x, __LINE__)

HidColl Vendor(USHORT vid, USHORT pid, USHORT page = 0xFF90) {
    HidColl c;
    c.vid = vid; c.pid = pid; c.iface = 0;
    c.path = L"hub-5565";
    c.caps.UsagePage = page; c.caps.Usage = 0x0001;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    return c;
}
PollContext Context(USHORT vid, USHORT pid, std::vector<std::vector<BYTE>> r) {
    writes = 0;
    replies = std::move(r);
    PollContext ctx;
    ctx.colls = { Vendor(vid, pid), Vendor(vid, pid, 0xFF82) };
    return ctx;
}
std::vector<BYTE> Reply(std::initializer_list<BYTE> head) {
    std::vector<BYTE> r(head);
    r.resize(64, 0);
    return r;
}
}  // namespace

bool HidDev::Open(const HidColl& c) { c_ = c; return true; }
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    ++writes;
    CHECK(data == std::vector<BYTE>({ 0x55, 0x65, 0x01 }));  // only the battery read
    CHECK(c_.page() == 0xFF90);                              // never the FF82 update channel
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int) {
    if (replies.empty()) return -1;
    out = replies.front();
    replies.erase(replies.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl&) { return product; }

int main() {
    struct Dongle { USHORT pid; const wchar_t* key; const wchar_t* name; };
    for (const Dongle& d : { Dongle{ 0x0016, L"vxe:v1", L"VXE V1" }, Dongle{ 0xB011, L"havit:h2039bg", L"Havit H2039BG" } }) {
        current = "10D6 dongle on battery";
        auto ctx = Context(0x10D6, d.pid, { Reply({ 0x55, 0x65, 0x4B, 0x02 }) });
        PollHub5565Headsets(ctx);
        CHECK(ctx.out.size() == 1 && writes == 1);
        if (ctx.out.size() == 1) {
            const auto& s = ctx.out[0];
            CHECK(s.key == d.key && s.name == d.name && s.kind == DeviceKind::Headset);
            CHECK(s.connected && s.percent == 75 && !s.charging);
        }

        current = "10D6 dongle charging, then full";
        ctx = Context(0x10D6, d.pid, { Reply({ 0x55, 0x65, 0x30, 0x03 }) });
        PollHub5565Headsets(ctx);
        CHECK(ctx.out.size() == 1 && ctx.out[0].charging && ctx.out[0].percent == 48);
        ctx = Context(0x10D6, d.pid, { Reply({ 0x55, 0x65, 0x64, 0x04 }) });
        PollHub5565Headsets(ctx);
        CHECK(ctx.out.size() == 1 && ctx.out[0].full && ctx.out[0].percent == 100);

        current = "10D6 dongle answers headset off";
        ctx = Context(0x10D6, d.pid, { Reply({ 0x55, 0x0A }) });
        PollHub5565Headsets(ctx);
        CHECK(ctx.out.size() == 1 && !ctx.out[0].connected);

        current = "silent 10D6 dongle (like 4801 / 4802) is neither listed nor claimed";
        ctx = Context(0x10D6, d.pid, { Reply({ 0x01, 0x02 }) });
        PollHub5565Headsets(ctx);
        CHECK(ctx.out.empty() && !ctx.IsClaimed(0x10D6, d.pid) && writes == 1);
    }

    product = L"DP-HS-1015";
    current = "DP-HS-1015 reads the level after the echoed index";
    auto dp = Context(0x10D6, 0xB011, {
        Reply({ 0x55, 0x65, 0x01, 0x00 }), Reply({ 0x55, 0x65, 0x01, 0x1C }),
    });
    PollHub5565Headsets(dp);
    CHECK(dp.out.size() == 1 && writes == 1);
    if (dp.out.size() == 1) {
        const auto& s = dp.out[0];
        CHECK(s.name == L"Dark Project HS5 V2" && s.connected && s.percent == 28 && !s.charging);
    }

    current = "DP-HS-1015 stays listed when the receiver is silent";
    dp = Context(0x10D6, 0xB011, {});
    PollHub5565Headsets(dp);
    CHECK(dp.out.size() == 1 && dp.IsClaimed(0x10D6, 0xB011) && writes == 1);
    if (dp.out.size() == 1)
        CHECK(!dp.out[0].connected && dp.out[0].percent == -1 && dp.out[0].showLastBatteryOffline);
    product.clear();

    current = "other 10D6 dongles are not asked";
    auto ctx = Context(0x10D6, 0x4801, { Reply({ 0x55, 0x65, 0x4B, 0x02 }) });
    PollHub5565Headsets(ctx);
    CHECK(ctx.out.empty() && writes == 0);

    current = "confirmed MCHOSE X9 still listed while its headset is silent";
    ctx = Context(0x3837, 0x6045, {});
    PollHub5565Headsets(ctx);
    CHECK(ctx.out.size() == 1 && !ctx.out[0].connected && ctx.IsClaimed(0x3837, 0x6045));

    if (failures) { std::printf("hub 55 65: %d failed checks\n", failures); return 1; }
    std::puts("hub 55 65 headset tests passed (VXE V1, Havit H2039BG reply gate, MCHOSE X9).");
}
