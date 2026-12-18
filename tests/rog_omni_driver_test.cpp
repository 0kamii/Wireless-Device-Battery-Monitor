#include "../src/drivers/drivers.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <map>

namespace {
struct Device {
    bool open = true;
    std::vector<BYTE> reply;
};
std::map<std::wstring, Device> devices;
std::vector<std::wstring> writes;
const std::wstring a = L"9&133dadb&0", b = L"9&31efc85e&0";

HidColl Collection(const std::wstring& instance, int col, std::vector<BYTE> reply,
                   bool open = true, bool uppercase = false) {
    HidColl c;
    c.vid = 0x0B05; c.pid = 0x1ACE; c.iface = 2;
    c.caps.UsagePage = (USHORT)(0xFF00 + col - 1);
    c.caps.Usage = 1;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 64;
    c.path = L"\\\\?\\hid#vid_0b05&pid_1ace&mi_02&col0" + std::to_wstring(col) +
             L"#" + instance + L"&000" + std::to_wstring(col - 1) +
             L"#{4d1e55b2-f16f-11cf-88cb-001111000030}";
    if (uppercase) for (auto& ch : c.path) ch = towupper(ch);
    devices[c.path] = {open, std::move(reply)};
    return c;
}
std::vector<BYTE> Pair(std::initializer_list<USHORT> pids) {
    std::vector<BYTE> r(64, 0);
    r[0] = 1; r[1] = 0xA0;
    size_t i = 5;
    for (USHORT pid : pids) {
        r[i] = (BYTE)pid; r[i + 1] = (BYTE)(pid >> 8); i += 4;
    }
    return r;
}
std::vector<BYTE> Battery(bool keyboard, BYTE value, bool asleep = false) {
    std::vector<BYTE> r(64, 0);
    r[0] = keyboard ? 2 : 3;
    r[1] = asleep ? 0xFF : 0x12;
    r[2] = asleep ? 0xAA : keyboard ? 1 : 7;
    r[keyboard ? 6 : 5] = value;
    return r;
}
PollContext Poll(std::initializer_list<HidColl> colls, bool claimed = false) {
    writes.clear();
    PollContext ctx;
    ctx.colls = colls;
    if (claimed) ctx.Claim(0x0B05, 0x1ACE);
    PollRog(ctx);
    return ctx;
}
const DeviceStatus& Status(const PollContext& ctx, const std::wstring& key) {
    for (const auto& s : ctx.out) if (s.key == key) return s;
    assert(false && "expected device missing");
    std::abort();
}
bool Wrote(const HidColl& c) {
    for (const auto& path : writes) if (path == c.path) return true;
    return false;
}
}

bool HidDev::Open(const HidColl& c) {
    c_ = c;
    return devices.at(c.path).open;
}
void HidDev::Close() {}
void HidDev::Flush() {}
bool HidDev::Write(const std::vector<BYTE>& r, int timeout) {
    assert(timeout > 0 && timeout <= 500);
    assert(r.size() == 3);
    assert((r == std::vector<BYTE>{1, 0xA0, 0}) ||
           (r == std::vector<BYTE>{0, 0x12, 1}) ||
           (r == std::vector<BYTE>{2, 0x12, 1}) ||
           (r == std::vector<BYTE>{3, 0x12, 7}));
    writes.push_back(c_.path);
    return true;
}
int HidDev::Read(std::vector<BYTE>& r, int timeout) {
    assert(timeout > 0 && timeout <= 500);
    r = devices.at(c_.path).reply;
    return r.empty() ? -1 : (int)r.size();
}
int HidDev::SetOutputAndRead(const std::vector<BYTE>&, std::vector<BYTE>&, int) {
    assert(false && "unexpected headset query");
    return -1;
}
std::wstring Hex4(USHORT v) {
    wchar_t buf[5];
    std::swprintf(buf, 5, L"%04X", (unsigned)v);
    return buf;
}

int main() {
    const auto a1 = Collection(a, 1, Pair({0x1A85}));
    const auto a2 = Collection(a, 2, Battery(true, 81), true, true);
    const auto a3 = Collection(a, 3, Battery(false, 12));
    const auto b1 = Collection(b, 1, Pair({0x1C0E}));
    const auto b2 = Collection(b, 2, Battery(true, 23));
    const auto b3 = Collection(b, 3, Battery(false, 54));

    // Central regression: the old driver reads only the first pairing list.
    auto ctx = Poll({a1, a2, a3, b1, b2, b3});
    assert(ctx.out.size() == 2);
    assert(Status(ctx, L"rog:1A85:kb").percent == 81);
    assert(Status(ctx, L"rog:1C0E:ms").percent == 54);
    assert(Wrote(a1) && Wrote(b1) && Wrote(a2) && Wrote(b3));
    assert(!Wrote(a3) && !Wrote(b2));
    assert(ctx.IsClaimed(0x0B05, 0x1ACE));

    ctx = Poll({b3, b2, a3, b1, a2, a1});
    assert(ctx.out.size() == 2);
    assert(Status(ctx, L"rog:1A85:kb").percent == 81);
    assert(Status(ctx, L"rog:1C0E:ms").percent == 54);
    assert(!Wrote(a3) && !Wrote(b2));

    ctx = Poll({a1, a2, a3});
    assert(ctx.out.size() == 1 && Status(ctx, L"rog:1A85:kb").percent == 81);
    devices[a1.path].reply = Pair({0x1A85, 0x1C0E});
    ctx = Poll({a1, a2, a3});
    assert(ctx.out.size() == 2 && Status(ctx, L"rog:1C0E:ms").percent == 12);
    devices[a1.path].reply = Pair({0x1A85});

    devices[a1.path].open = false;
    ctx = Poll({a1, a2, b1, b3});
    assert(ctx.out.size() == 1 && Status(ctx, L"rog:1C0E:ms").percent == 54);
    devices[a1.path].open = true;
    devices[a1.path].reply.clear();
    ctx = Poll({a1, a2, b1, b3});
    assert(ctx.out.size() == 1 && Status(ctx, L"rog:1C0E:ms").percent == 54);
    devices[a1.path].reply = Pair({0x1A85});
    devices[b1.path].reply.clear();
    ctx = Poll({a1, a2, b1, b3});
    assert(ctx.out.size() == 1 && Status(ctx, L"rog:1A85:kb").percent == 81);
    devices[b1.path].reply = Pair({0x1C0E});

    // A missing keyboard channel must not be substituted by another receiver.
    ctx = Poll({a1, b1, b2, b3});
    assert(ctx.out.size() == 1 && !Wrote(b2));
    devices[a2.path].reply = Battery(true, 0, true);
    ctx = Poll({a1, a2, b1, b3});
    assert(ctx.out.size() == 2 && Status(ctx, L"rog:1A85:kb").asleep);
    devices[a2.path].reply = Battery(true, 81);

    devices[a1.path].reply = Pair({0xFFFF});
    ctx = Poll({a1, a2, b1, b3});
    assert(ctx.out.size() == 1 && !Wrote(a2));
    devices[a1.path].reply = {1, 0xA0, 0};
    ctx = Poll({a1, a2, b1, b3});
    assert(ctx.out.size() == 1 && !Wrote(a2));
    ctx = Poll({a1, a2});
    assert(ctx.out.empty() && !ctx.IsClaimed(0x0B05, 0x1ACE));
    ctx = Poll({a1, a2, b1, b3}, true);
    assert(ctx.out.empty() && writes.empty());

    // Regression: when a keyboard is plugged in over USB while its Omni Receiver stays connected,
    // the Omni Receiver reports asleep first; the live wired reading must override asleep instead
    // of being dropped as a duplicate.
    {
        HidColl wired;
        wired.vid = 0x0B05; wired.pid = 0x1AAE; wired.iface = 1;
        wired.caps.UsagePage = 0xFF00; wired.caps.Usage = 1;
        wired.caps.InputReportByteLength = wired.caps.OutputReportByteLength = 65;
        wired.path = L"\\\\?\\hid#vid_0b05&pid_1aae&mi_01#b&337d9d0&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}";
        std::vector<BYTE> wiredReply(64, 0);
        wiredReply[0] = 0x12; wiredReply[1] = 0x01; wiredReply[5] = 100; wiredReply[8] = 1;
        devices[wired.path] = {true, wiredReply};
        devices[a1.path].reply = Pair({0x1AB0});
        devices[a2.path].reply = Battery(true, 0, true);
        ctx = Poll({a1, a2, wired});
        assert(ctx.out.size() == 1);
        const auto& kb = Status(ctx, L"rog:1AB0:kb");
        assert(!kb.asleep && kb.percent == 100 && kb.charging);
        assert(kb.via == L"2.4 GHz receiver / USB");
        assert(ctx.IsClaimed(0x0B05, 0x1AAE));

        // When both links answer awake, keep one entry and merge the charging flag.
        devices[a2.path].reply = Battery(true, 85);
        ctx = Poll({a1, a2, wired});
        assert(ctx.out.size() == 1);
        const auto& kb2 = Status(ctx, L"rog:1AB0:kb");
        assert(!kb2.asleep && kb2.percent == 85 && kb2.charging);
        assert(kb2.via == L"ROG Omni Receiver");
    }

    std::puts("rog_omni_driver_test: ok");
}
