// Production GAMEBOOSTER GB-WM18W poller with a simulated HID transport. The reply bytes are the ones
// a GB-WM18W on its 36A4:4001 receiver answered (issue #4261); no hardware access.
#include "../src/drivers/drivers.h"

#include <cstdio>
#include <deque>

namespace {
int failures = 0, opens = 0, sets = 0, reads = 0;
bool openOk = true, setOk = true;
std::vector<std::vector<BYTE>> requests;
// Each reply is a function of the last request's sequence byte, so stale or mismatched replies can be
// simulated; an empty vector makes GetFeature fail.
std::deque<std::vector<BYTE>> replies;
bool echoSeq = true;

void Check(bool result, const char* expression, int line) {
    if (!result) { std::printf("FAIL line %d: %s\n", line, expression); ++failures; }
}
#define CHECK(x) Check((x), #x, __LINE__)

HidColl Collection(USHORT vid = 0x36A4, USHORT pid = 0x4001) {
    HidColl c;
    c.vid = vid;
    c.pid = pid;
    c.iface = 2;
    c.path = L"test";
    c.caps.UsagePage = 0xFF01;
    c.caps.Usage = 1;
    c.caps.FeatureReportByteLength = 41;
    return c;
}

// Captured: 06 00 00 81 01 00 00 00 03 01 64 03 00 ..
std::vector<BYTE> Status(BYTE link, BYTE level, BYTE len = 3) {
    std::vector<BYTE> r(41, 0);
    r[0] = 0x06;
    r[3] = 0x81;
    r[8] = len;
    r[9] = link;
    r[10] = level;
    r[11] = 0x03;
    return r;
}

PollContext Run(std::deque<std::vector<BYTE>> data, std::vector<HidColl> colls = { Collection() }) {
    replies = std::move(data);
    requests.clear();
    opens = sets = reads = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollGamebooster(ctx);
    return ctx;
}
}  // namespace

bool HidDev::OpenFeatureOnly(const HidColl& c) {
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    ++opens;
    return openOk;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
bool HidDev::SetFeature(const std::vector<BYTE>& data) {
    // Only the documented status read may ever be sent.
    CHECK(data.size() == 41);
    CHECK(data[0] == 0x06 && data[1] == 0 && data[2] == 0 && data[3] == 0x81 && data[4] != 0);
    CHECK(data[5] == 0 && data[6] == 0 && data[7] == 0 && data[8] == 3);
    for (size_t i = 9; i < data.size(); ++i) CHECK(data[i] == 0);
    requests.push_back(data);
    ++sets;
    return setOk;
}
bool HidDev::GetFeature(BYTE id, std::vector<BYTE>& out) {
    CHECK(id == 0x06);
    ++reads;
    if (replies.empty()) return false;
    out = replies.front();
    replies.pop_front();
    if (out.empty()) return false;
    if (echoSeq && out.size() > 4 && out[3] != 0 && !requests.empty()) out[4] = requests.back()[4];
    return true;
}
std::wstring HidProduct(const HidColl&) { return L"G75"; }
std::wstring Hex4(USHORT value) {
    wchar_t s[8];
    swprintf(s, 8, L"%04X", value);
    return s;
}
int Clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }

int main() {
    // Captured reply: linked, 100%, not charging.
    auto ctx = Run({ Status(1, 0x64) });
    CHECK(ctx.out.size() == 1 && ctx.IsClaimed(0x36A4, 0x4001));
    CHECK(ctx.out[0].percent == 100 && !ctx.out[0].charging && ctx.out[0].connected);
    CHECK(ctx.out[0].name == L"GAMEBOOSTER GB-WM18W" && ctx.out[0].kind == DeviceKind::Mouse);
    CHECK(ctx.out[0].via == L"2.4 GHz receiver" && ctx.out[0].key == L"gamebooster:36A4:4001");
    CHECK(sets == 1 && reads == 1);

    // Charging flag in bit 7; levels above 100 are clamped like the vendor app does.
    ctx = Run({ Status(1, 0x80 | 42) });
    CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 42 && ctx.out[0].charging);
    ctx = Run({ Status(1, 0xE4) });  // captured on the receiver with the mouse on a USB charger
    CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 100 && ctx.out[0].charging && ctx.out[0].connected);
    ctx = Run({ Status(1, 0x7F) });
    CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 100);

    // Mouse not linked to the receiver: listed, but without a level.
    ctx = Run({ Status(0, 0) });
    CHECK(ctx.out.size() == 1 && !ctx.out[0].connected && ctx.out[0].percent == -1 && !ctx.out[0].charging);

    // Mouse asleep or off: the receiver only returns an empty report 06 (seen on hardware). Listed as
    // asleep so the last level stays; a real answer on a later attempt still wins.
    std::vector<BYTE> silent(41, 0);
    silent[0] = 0x06;
    ctx = Run({ silent, silent, silent, silent, silent });
    CHECK(ctx.out.size() == 1 && ctx.out[0].asleep && ctx.out[0].connected && ctx.out[0].percent == -1);
    CHECK(sets == 5 && ctx.IsClaimed(0x36A4, 0x4001));
    ctx = Run({ silent, silent, Status(1, 33) });
    CHECK(ctx.out.size() == 1 && !ctx.out[0].asleep && ctx.out[0].percent == 33 && sets == 3);

    // Answer not ready yet (len 0), a failed read and a stale sequence are retried.
    auto stale = Status(1, 50);
    ctx = Run({ Status(0, 0, 0), {}, Status(1, 77) });
    CHECK(ctx.out.size() == 1 && ctx.out[0].percent == 77 && sets == 3);
    CHECK(requests[0][4] != requests[1][4] && requests[1][4] != requests[2][4]);
    echoSeq = false;
    stale[4] = 0;  // never matches: the sequence counter skips 0
    ctx = Run({ stale, stale, stale, stale, stale });
    CHECK(ctx.out.empty() && ctx.claimed.empty() && sets == 5);
    echoSeq = true;

    // Wrong report id or command echo, short replies, or no answer at all: nothing is reported.
    auto wrongId = Status(1, 50), wrongCmd = Status(1, 50);
    wrongId[0] = 0x05;
    wrongCmd[3] = 0x82;
    ctx = Run({ wrongId, wrongCmd, std::vector<BYTE>(11, 0), Status(1, 50, 0), {} });
    CHECK(ctx.out.empty() && ctx.claimed.empty() && sets == 5);
    ctx = Run({});
    CHECK(ctx.out.empty() && ctx.claimed.empty() && sets == 5);
    setOk = false;
    ctx = Run({ Status(1, 50) });
    CHECK(ctx.out.empty() && sets == 1 && reads == 0);
    setOk = true;
    openOk = false;
    ctx = Run({ Status(1, 50) });
    CHECK(ctx.out.empty() && sets == 0);
    openOk = true;

    // USB cable, captured on B6A4:4000 while charging at 100%: byte 9 is 0 there, which must not read
    // as "not linked".
    ctx = Run({ Status(0, 0xE4) }, { Collection(0xB6A4, 0x4000) });
    CHECK(ctx.out.size() == 1 && ctx.out[0].connected && ctx.out[0].percent == 100 && ctx.out[0].charging);
    CHECK(ctx.out[0].via == L"USB cable" && ctx.out[0].key == L"gamebooster:B6A4:4000");
    CHECK(ctx.IsClaimed(0xB6A4, 0x4000));

    // The same cable pid under 36A4 (listed by the vendor app, untested).
    ctx = Run({ Status(0, 0x80 | 90) }, { Collection(0x36A4, 0x4000) });
    CHECK(ctx.out.size() == 1 && ctx.out[0].connected && ctx.out[0].percent == 90 && ctx.out[0].charging);
    CHECK(ctx.out[0].via == L"USB cable" && ctx.IsClaimed(0x36A4, 0x4000));
    ctx = Run({ Status(1, 60) }, { Collection(0xB6A4, 0x4001) });
    CHECK(ctx.out.size() == 1 && ctx.out[0].key == L"gamebooster:B6A4:4001");

    // Only the exact collection of the listed products is opened.
    for (int variant = 0; variant < 6; ++variant) {
        auto c = Collection();
        if (variant == 0) c.vid = 0x36A5;
        if (variant == 1) c.pid = 0x4002;
        if (variant == 2) c.caps.UsagePage = 0xFF00;
        if (variant == 3) c.caps.Usage = 2;
        if (variant == 4) c.caps.FeatureReportByteLength = 65;
        if (variant == 5) c.caps.FeatureReportByteLength = 0;
        ctx = Run({ Status(1, 50) }, { c });
        CHECK(opens == 0 && sets == 0 && ctx.out.empty() && ctx.claimed.empty());
    }

    // Already claimed by an earlier driver: left alone.
    replies.clear();
    requests.clear();
    opens = sets = 0;
    ctx = {};
    ctx.colls = { Collection() };
    ctx.Claim(0x36A4, 0x4001);
    PollGamebooster(ctx);
    CHECK(opens == 0 && ctx.out.empty());

    if (failures) return 1;
    std::puts("GAMEBOOSTER driver tests passed");
    return 0;
}
