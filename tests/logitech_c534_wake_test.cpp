#include "../src/drivers/drivers.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <map>
#include <thread>

namespace {
using Clock = std::chrono::steady_clock;
enum class Mode { Wake, Awake, Silent, WriteFailure, Empty, Offline, Legacy };
struct Receiver {
    std::map<BYTE, Mode> modes;
    std::map<BYTE, int> pings;
};
std::map<std::wstring, Receiver> receivers;
std::vector<BYTE> pending;
Clock::time_point ready;

HidColl Collection(USHORT pid, const std::wstring& instance, bool direct = false) {
    HidColl c;
    c.vid = 0x046D; c.pid = pid;
    c.caps.UsagePage = 0xFF00; c.caps.Usage = 1;
    c.caps.InputReportByteLength = c.caps.OutputReportByteLength = 7;
    c.product = direct ? L"Logitech keyboard" : L"Logitech USB Receiver";
    c.path = L"\\\\?\\hid#vid_046d&pid_" + Hex4(pid) + L"&mi_02&col01#" + instance + L"&0000#" +
             (direct ? L"{00001812-0000-1000-8000-00805f9b34fb}" : L"{4d1e55b2-f16f-11cf-88cb-001111000030}");
    return c;
}
void Configure(const HidColl& c, std::map<BYTE, Mode> modes) {
    receivers[c.path] = {std::move(modes), {}};
}
int Pings(const HidColl& c, BYTE idx) { return receivers.at(c.path).pings[idx]; }
PollContext Poll(std::initializer_list<HidColl> colls) {
    PollContext ctx;
    ctx.colls = colls;
    PollLogitech(ctx);
    return ctx;
}
void Reply(const std::vector<BYTE>& req, BYTE a, BYTE b = 0, BYTE c = 0) {
    pending = {req[0], req[1], req[2], req[3], a, b, c};
}
void Error(const std::vector<BYTE>& req, BYTE code) {
    pending = {req[0], req[1], 0x8F, req[2], req[3], code, 0};
}
}

bool HidDev::Open(const HidColl& c) {
    c_ = c;
#ifdef _WIN32
    h_ = reinterpret_cast<HANDLE>(1);
#else
    fd_ = 1;
#endif
    return true;
}
void HidDev::Close() {
#ifdef _WIN32
    h_ = INVALID_HANDLE_VALUE;
#else
    fd_ = -1;
#endif
}
void HidDev::Flush() { if (ok()) pending.clear(); }
bool HidDev::Write(const std::vector<BYTE>& r, int timeout) {
    assert(ok() && timeout > 0 && timeout <= 500);
    assert(r.size() == 7 && r[0] == 0x10);
    auto& receiver = receivers.at(c_.path);
    const BYTE idx = r[1];
    const auto it = receiver.modes.find(idx);
    const Mode mode = it == receiver.modes.end() ? Mode::Empty : it->second;
    ready = Clock::now();
    pending.clear();
    if (r[2] == 0 && r[3] == 0x1D) {
        assert(r[4] == 0 && r[5] == 0 && r[6] == 0x5A);
        const int attempt = ++receiver.pings[idx];
        switch (mode) {
            case Mode::Wake:
                if (attempt > 1) {
                    Reply(r, 2, 0, 0x5A);
                    ready += std::chrono::milliseconds(187);
                }
                break;
            case Mode::Awake: Reply(r, 2, 0, 0x5A); break;
            case Mode::Silent: break;
            case Mode::WriteFailure: return false;
            case Mode::Empty: Error(r, 0x08); break;
            case Mode::Offline: Error(r, 0x09); break;
            case Mode::Legacy: Error(r, 0x01); break;
        }
    } else if (r[2] == 0 && r[3] == 0x0D) {
        // Expose only BATTERY_STATUS, so the real driver takes its normal HID++ 2.0 path.
        Reply(r, r[4] == 0x10 && r[5] == 0x00 ? 2 : 0);
    } else if (r[2] == 2 && r[3] == 0x0D) {
        Reply(r, 30, 0, 0);
    } else if (r[2] == 0x81 && r[3] == 0x0D && mode == Mode::Legacy) {
        Reply(r, 42, 0, 0);
    } else {
        assert(false && "unexpected HID++ request");
    }
    return true;
}
int HidDev::Read(std::vector<BYTE>& r, int timeout) {
    assert(ok() && timeout > 0 && timeout <= 15);
    if (!pending.empty() && Clock::now() >= ready) {
        r = std::move(pending);
        pending.clear();
        return (int)r.size();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout));
    if (!pending.empty() && Clock::now() >= ready) {
        r = std::move(pending);
        pending.clear();
        return (int)r.size();
    }
    return -1;
}
std::wstring HidProduct(const HidColl& c) { return c.product; }
std::wstring HidContainer(const std::wstring& path) { return path; }
std::wstring Hex4(USHORT v) {
    wchar_t buf[5];
    std::swprintf(buf, 5, L"%04X", (unsigned)v);
    return buf;
}
DeviceKind GuessKind(const std::wstring&) { return DeviceKind::Keyboard; }
int Interpolate(int, const int*, const int*, int) {
    assert(false && "unexpected voltage conversion");
    return 0;
}

int main() {
    auto c = Collection(0xC534, L"8&12345678&0");
    // The first ping gets no reply within 1000 ms; the second replies in 187 ms.
    // The original driver fails here because it never retries the sleeping slot.
    Configure(c, {{1, Mode::Wake}, {2, Mode::Offline}});
    auto ctx = Poll({c});
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 30);
    assert(ctx.out[0].key == L"logi:C534:1" && ctx.IsClaimed(0x046D, 0xC534));
    assert(Pings(c, 1) == 2);
    for (BYTE i = 2; i <= 6; ++i) assert(Pings(c, i) == 1);

    Configure(c, {{1, Mode::Awake}, {2, Mode::Offline}, {3, Mode::Legacy}});
    ctx = Poll({c});
    assert(ctx.out.size() == 2 && ctx.out[0].percent == 30 && ctx.out[1].percent == 42);
    for (BYTE i = 1; i <= 6; ++i) assert(Pings(c, i) == 1);

    Configure(c, {{1, Mode::WriteFailure}, {2, Mode::Wake}});
    ctx = Poll({c});
    assert(ctx.out.size() == 1 && ctx.out[0].key == L"logi:C534:2");
    assert(Pings(c, 1) == 1 && Pings(c, 2) == 2);

    // Fully silent slots must not each consume another second: one retry per receiver.
    Configure(c, {{1, Mode::Silent}, {2, Mode::Silent}, {3, Mode::Awake}});
    ctx = Poll({c});
    assert(ctx.out.size() == 1 && ctx.out[0].key == L"logi:C534:3");
    assert(Pings(c, 1) == 2 && Pings(c, 2) == 1 && Pings(c, 3) == 1);

    auto other = Collection(0xC548, L"8&87654321&0");
    Configure(other, {{1, Mode::Silent}});
    ctx = Poll({other});
    assert(ctx.out.empty() && Pings(other, 1) == 1 && !ctx.IsClaimed(0x046D, 0xC548));

    auto direct = Collection(0xC534, L"8&11111111&0", true);
    Configure(direct, {{0xFF, Mode::Silent}});
    ctx = Poll({direct});
    assert(ctx.out.empty() && Pings(direct, 0xFF) == 1);

    auto second = Collection(0xC534, L"8&22222222&0");
    Configure(c, {{1, Mode::Wake}});
    Configure(second, {{1, Mode::Wake}});
    ctx = Poll({c, second});
    assert(ctx.out.size() == 2 && Pings(c, 1) == 2 && Pings(second, 1) == 2);
    assert(ctx.out[0].key == L"logi:C534:1" && ctx.out[1].key == L"logi:C534#2:1");

    std::puts("logitech_c534_wake_test: ok");
}
