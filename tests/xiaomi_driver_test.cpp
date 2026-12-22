// Exercise the Xiaomi Mi Mouse 4 Pro driver with a simulated HID transport; no hardware needed.
// Frame captured from the owner's mouse via WebHID (receiver 2717:50FC, FF03:0000 collection):
// report id 0, then 00 16 02 01 4C ... with 0x4C = 76%, matching Xiaomi's web driver.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>
#include <map>

namespace {
std::map<std::wstring, std::vector<std::vector<BYTE>>> reports;
int opens = 0;
std::vector<BYTE> lastQuery;
int replyPercent = -1;  // when >= 0, Write() enqueues a battery reply, like the receiver

HidColl Collection(const wchar_t* path, USHORT pid = 0x50FC, USHORT page = 0xFF03, USHORT length = 33) {
    HidColl c;
    c.path = path;
    c.vid = 0x2717;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = 0;
    c.caps.InputReportByteLength = length;
    return c;
}

// The shape HidDev::Read returns on Windows: the zero report id is stripped, the payload's
// own leading 00 stays. On Linux hidraw the payload 00 is stripped instead; both are accepted.
std::vector<BYTE> Status(BYTE percent, bool linuxShape = false) {
    std::vector<BYTE> r(32, 0);
    size_t at = linuxShape ? 0 : 1;
    r[at] = 0x16;
    r[at + 1] = 0x02;
    r[at + 2] = 0x01;
    r[at + 3] = percent;
    return r;
}
}  // namespace

// Stand-ins for the HID transport. The production driver is linked unchanged.
bool HidDev::Open(const HidColl& c) {
    c_ = c;
#ifdef _WIN32
    h_ = reinterpret_cast<HANDLE>(1);
#else
    fd_ = 1;
#endif
    ++opens;
    return true;
}
bool HidDev::OpenReadOnly(const HidColl& c) {
    c_ = c;
#ifdef _WIN32
    h_ = reinterpret_cast<HANDLE>(1);
#else
    fd_ = 1;
#endif
    ++opens;
    return true;
}
void HidDev::Close() {
#ifdef _WIN32
    h_ = INVALID_HANDLE_VALUE;
#else
    fd_ = -1;
#endif
}
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    lastQuery = data;
    if (replyPercent >= 0) {
        std::vector<BYTE> r(32, 0);
        r[1] = 0x16; r[2] = 0x02; r[3] = 0x01; r[4] = (BYTE)replyPercent;
        reports[c_.path].push_back(r);
    }
    return true;
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 5000);
    auto& queue = reports[c_.path];
    if (queue.empty()) return -1;
    out = queue.front();
    queue.erase(queue.begin());
    return (int)out.size();
}

int main() {
    auto receiver = Collection(L"receiver");

    // Captured frame: 0x4C = 76%. An unrelated report first is skipped, not fatal.
    PollContext ctx;
    ctx.colls = { receiver };
    reports = { { L"receiver", { { 0x01, 0x00, 0x00 }, Status(0x4C) } } };
    PollXiaomi(ctx);
    assert(ctx.out.size() == 1 && ctx.IsClaimed(0x2717, 0x50FC));
    assert(ctx.out[0].name == L"Mi Mouse 4 Pro" && ctx.out[0].kind == DeviceKind::Mouse);
    assert(ctx.out[0].percent == 76 && !ctx.out[0].charging);
    assert(ctx.out[0].via == L"2.4 GHz receiver" && ctx.out[0].graceSec == 1800);
    // The poll actively queried, exactly as Xiaomi's web driver does.
    assert((lastQuery == std::vector<BYTE>{ 0x00, 0x00, 0x16 }));

    // Persistent handle: queued frames are drained and the newest wins, without reopening.
    opens = 0;
    ctx = {};
    ctx.colls = { receiver };
    reports = { { L"receiver", { Status(75), Status(74, true) } } };  // second in Linux shape
    PollXiaomi(ctx);
    assert(opens == 0 && ctx.out.size() == 1 && ctx.out[0].percent == 74);

    // Unplugged receiver: the cached handle is dropped and reopened when it comes back.
    ctx = {};
    PollXiaomi(ctx);
    ctx = {};
    ctx.colls = { receiver };
    reports = { { L"receiver", { Status(73) } } };
    PollXiaomi(ctx);
    assert(opens == 1 && ctx.out.size() == 1 && ctx.out[0].percent == 73);

    // Query answered by the receiver: fresh value without any pushed frame.
    replyPercent = 72;
    ctx = {};
    ctx.colls = { receiver };
    reports.clear();
    PollXiaomi(ctx);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 72);
    replyPercent = -1;

    // Silent receiver (mouse asleep, query unanswered): the cached reading is kept.
    ctx = {};
    ctx.colls = { receiver };
    reports.clear();
    PollXiaomi(ctx);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 72);

    // Malformed frames are rejected: level above 100, wrong marker bytes. The cached
    // reading stands; no invented value replaces it.
    auto badMarker = Status(50);
    badMarker[2] = 0x03;
    ctx = {};
    ctx.colls = { receiver };
    reports = { { L"receiver", { Status(0xFF), badMarker } } };
    PollXiaomi(ctx);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 72);

    // Receiver replugged with no cache and no reply: reported asleep, not unsupported.
    ctx = {};
    PollXiaomi(ctx);
    ctx = {};
    ctx.colls = { receiver };
    reports.clear();
    PollXiaomi(ctx);
    assert(ctx.out.size() == 1 && ctx.out[0].asleep && ctx.out[0].percent == -1);

    // Exact matching only: other Xiaomi products, other collections and short reports are
    // never opened. A claimed product is skipped.
    opens = 0;
    ctx = {};
    ctx.colls = { Collection(L"other-xiaomi", 0x1234), Collection(L"mouse-page", 0x50FC, 0x0001, 8),
                  Collection(L"short", 0x50FC, 0xFF03, 8) };
    PollXiaomi(ctx);
    assert(opens == 0 && ctx.out.empty());
    ctx.colls = { Collection(L"claimed") };
    ctx.Claim(0x2717, 0x50FC);
    PollXiaomi(ctx);
    assert(opens == 0 && ctx.out.empty());

    std::puts("Xiaomi Mi Mouse 4 Pro driver tests passed (query, capture, queue, cache, malformed, filtering).");
}
