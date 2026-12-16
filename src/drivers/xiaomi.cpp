// Xiaomi Mi Mouse 4 Pro on its 2.4 GHz receiver (2717:50FC, "Mi Mouse 4 Pro Receiver"),
// FF03:0000 collection, unnumbered 32-byte reports. Captured from the owner's mouse via
// WebHID on 2026-12-16, percent confirmed against Xiaomi's web driver (0x4C = 76%).
// The receiver does not push on a cadence (frames arrive on wake / state changes, and a
// passive-only build showed "asleep" at boot and minutes after each frame), but Xiaomi's
// web driver queries it, and that exchange was captured the same day:
//     OUT  00 16 00 00 ...        (report ID 0, then this 32-byte payload)
//     IN   00 16 02 01 PP 00 ...  PP = battery percent
// So each poll sends that one read-only query and waits for the reply, ignoring the other
// configuration replies the web driver may be eliciting at the same time. Charging state
// is not known yet, so it is reported as not charging.
// The Windows HID layer strips a leading zero report ID, so the buffer seen here starts at
// 16 02 01 PP; both shapes are accepted in case a firmware numbers the report differently.
// Exact product id only: vendor 2717 is Xiaomi, which ships many unrelated HID devices.
#include "drivers.h"

#include <map>
#include <memory>
#include <set>

namespace {

bool Decode(const std::vector<BYTE>& r, int& percent) {
    size_t at = 0;
    if (r.size() >= 5 && r[0] == 0x00 && r[1] == 0x16) at = 1;  // zero report ID not stripped
    if (r.size() < at + 4) return false;
    if (r[at] != 0x16 || r[at + 1] != 0x02 || r[at + 2] != 0x01) return false;
    if (r[at + 3] > 100) return false;
    percent = r[at + 3];
    return true;
}

// Keep the handle open between polls so pushed frames queue up, and cache the last reading:
// if a query goes unanswered (mouse asleep/off, receiver busy) the cached value is reported
// while reasonably fresh, and after half an hour without a frame the mouse is reported
// asleep instead of dropping to "unsupported".
struct MiMouse {
    std::unique_ptr<HidDev> dev;
    int percent = -1;
    ULONGLONG lastFrame = 0;
};
std::map<std::wstring, MiMouse> g_miMouse;  // by collection path
const ULONGLONG kFreshMs = 30ULL * 60 * 1000;

bool DrainQueued(HidDev& d, int& percent) {
    bool got = false;
    for (int i = 0; i < 64; i++) {
        std::vector<BYTE> r;
        if (d.Read(r, 30) < 0) break;
        if (Decode(r, percent)) got = true;  // keep the newest frame
    }
    return got;
}

bool WaitFrame(HidDev& d, int& percent, ULONGLONG end) {
    do {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        std::vector<BYTE> r;
        if (left <= 0 || d.Read(r, left) < 0) return false;
        if (Decode(r, percent)) return true;
    } while (GetTickCount64() < end);
    return false;
}

bool OpenDev(MiMouse& slot, const HidColl& c) {
    // Read/write for the query; if another app holds the collection exclusively, fall back
    // to read-only and rely on pushed frames plus the cache.
    return slot.dev->Open(c) || slot.dev->OpenReadOnly(c);
}

bool ReadFrame(MiMouse& slot, const HidColl& c, int& percent, bool fresh) {
    if (!fresh && DrainQueued(*slot.dev, percent)) return true;
    // Query exactly as Xiaomi's web driver does: report ID 0, payload 00 16 00...
    // (Write() zero-pads to the output report length.) Then wait for the 16 02 01 PP
    // reply, skipping any other configuration replies in flight.
    std::vector<BYTE> query = { 0x00, 0x00, 0x16 };
    ULONGLONG start = GetTickCount64();
    if (slot.dev->Write(query) && WaitFrame(*slot.dev, percent, start + 2000)) return true;
    if (!fresh && GetTickCount64() - start < 50) {  // stale handle after a replug: reopen once
        slot.dev->Close();
        if (OpenDev(slot, c) && slot.dev->Write(query))
            return WaitFrame(*slot.dev, percent, GetTickCount64() + 2000);
    }
    // No reply (or read-only handle): give a pushed frame a brief chance on first open.
    if (fresh) return WaitFrame(*slot.dev, percent, start + 5000);
    return false;
}

}  // namespace

void PollXiaomi(PollContext& ctx) {
    std::set<std::wstring> present;
    if (!ctx.IsClaimed(0x2717, 0x50FC)) {
        for (const HidColl* c : ctx.Find(0x2717, 0x50FC, [](const HidColl& c) {
                 return c.page() == 0xFF03 && c.usage() == 0x0000 && c.inLen() >= 32;
             })) {
            present.insert(c->path);
            auto& slot = g_miMouse[c->path];
            bool fresh = !slot.dev;
            if (fresh) {
                slot.dev = std::make_unique<HidDev>();
                if (!OpenDev(slot, *c)) {
                    g_miMouse.erase(c->path);
                    continue;
                }
            }
            int percent = -1;
            if (ReadFrame(slot, *c, percent, fresh)) {
                slot.percent = percent;  // Decode() accepts 0..100 only
                slot.lastFrame = GetTickCount64();
            }

            DeviceStatus s;
            s.key = ctx.StableKey(L"xiaomi:2717:50fc");
            s.name = L"Mi Mouse 4 Pro";
            s.kind = DeviceKind::Mouse;
            s.via = L"2.4 GHz receiver";
            s.graceSec = 1800;  // keep the last reading, dimmed, while the mouse sleeps
            if (slot.percent >= 0 && GetTickCount64() - slot.lastFrame < kFreshMs)
                s.percent = slot.percent;
            else
                s.asleep = true;  // receiver present but no frame for a while: mouse off/asleep
            ctx.Add(s, 0x2717, 0x50FC);
            break;
        }
    }
    for (auto it = g_miMouse.begin(); it != g_miMouse.end();)
        it = present.count(it->first) ? std::next(it) : g_miMouse.erase(it);
}
