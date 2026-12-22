// ZhuAudio ZG4 / DaiLing G3 headsets on the 2.4 GHz receiver 3654:5055 (issue #5026).
//
// Protocol from an owner's USB capture of the maker's app (qian-sts, issue 516 of
// github.com/ferloom/Wireless-Device-Battery-Monitor). Interface 4, 64-byte reports, output report CD, input report CE:
//   hello      CD 07 AA 5A CC <crc lo> <crc hi> 01 0k     k = 2..7
//   subscribe  CD EE 80 00 13 00 FF 07 0F FE <items> AA   and the same with FF 08
//   level      CE EE 80 00 08 00 FF 07 04 07 LL 00 00 AA  LL = percent (repeated with FF 08), 20 % checked twice
// The two bytes after CC are CRC-16/ARC over "01 0k"; that matches all six captured frames.
// The app sends these through the control pipe (SetOutputReport). No charging flag is known. A frame with other item
// bytes (04 00 00 07) is not decoded and is ignored. Which of the interface's two vendor collections carries the
// reports is not settled, so both are tried. This reader itself has not been run on the hardware: nothing is listed
// until a level frame arrives.
#include "drivers.h"

namespace {

constexpr USHORT kVid = 0x3654, kPid = 0x5055;
constexpr ULONGLONG kAskIntervalMs = 5 * 60 * 1000, kSilentIntervalMs = 10 * 60 * 1000;
constexpr int kFirstTries = 5;

USHORT Crc16Arc(const BYTE* data, size_t size) {
    USHORT crc = 0;
    for (size_t i = 0; i < size; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) crc = (USHORT)((crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1);
    }
    return crc;
}

std::vector<BYTE> Hello(BYTE step) {
    const BYTE tail[] = { 0x01, step };
    const USHORT crc = Crc16Arc(tail, sizeof(tail));
    std::vector<BYTE> f = { 0xCD, 0x07, 0xAA, 0x5A, 0xCC, (BYTE)crc, (BYTE)(crc >> 8), 0x01, step };
    f.resize(64, 0);
    return f;
}

std::vector<BYTE> Subscribe(BYTE side) {
    std::vector<BYTE> f = { 0xCD, 0xEE, 0x80, 0x00, 0x13, 0x00, 0xFF, side, 0x0F, 0xFE, 0x05, 0x07, 0x04,
                            0x06, 0x24, 0x1B, 0x22, 0x2C, 0x1C, 0x2D, 0x26, 0x27, 0x1F, 0x2E, 0xAA };
    f.resize(64, 0);
    return f;
}

bool ParseLevel(const std::vector<BYTE>& r, int& percent) {
    if (r.size() < 14 || r[0] != 0xCE || r[1] != 0xEE || r[2] != 0x80 || r[3] != 0x00 || r[4] != 0x08 || r[5] != 0x00 ||
        r[6] != 0xFF || (r[7] != 0x07 && r[7] != 0x08) || r[8] != 0x04 || r[9] != 0x07 || r[13] != 0xAA)
        return false;
    if (r[10] < 1 || r[10] > 100) return false;
    percent = r[10];
    return true;
}

bool ReadLevel(const HidColl& c, int& percent) {
    HidDev d;
    if (!d.Open(c)) return false;
    d.Flush();
    std::vector<BYTE> r;
    auto send = [&](const std::vector<BYTE>& frame) {
        return d.SetOutputAndRead(frame, r, 60) > 0 && ParseLevel(r, percent);
    };
    for (BYTE step = 2; step <= 7; step++)
        if (send(Hello(step))) return true;
    for (BYTE side : { (BYTE)0x07, (BYTE)0x08 })
        if (send(Subscribe(side))) return true;
    const ULONGLONG end = GetTickCount64() + 1200;
    for (;;) {
        const LONGLONG left = (LONGLONG)end - (LONGLONG)GetTickCount64();
        if (left <= 0 || d.Read(r, (int)left) < 0) return false;
        if (ParseLevel(r, percent)) return true;
    }
}

struct State {
    ULONGLONG nextAsk = 0;
    int misses = 0;
    bool answered = false;
    DeviceStatus last;
};

}  // namespace

void PollZhuAudio(PollContext& ctx) {
    static State state;
    if (ctx.IsClaimed(kVid, kPid)) return;
    const auto colls = ctx.Find(kVid, kPid, [](const HidColl& c) {
        return c.iface == 4 && c.inLen() == 64 && c.outLen() == 64 &&
               ((c.page() == 0xFF05 && c.usage() == 0x0001) || (c.page() == 0xFF02 && c.usage() == 0x0002));
    });
    if (colls.empty()) {
        state = State();  // unplugged: ask at once when it comes back
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (now < state.nextAsk) {
        if (state.answered) ctx.Add(state.last, kVid, kPid);
        return;
    }
    int percent = -1;
    for (const HidColl* c : colls)
        if (ReadLevel(*c, percent)) break;
    if (percent < 0) {
        // Silent: off, asleep, or a receiver that wants something else. A known headset stays listed without a level.
        if (++state.misses >= kFirstTries) state.nextAsk = now + kSilentIntervalMs;
        if (!state.answered) return;
        DeviceStatus s = state.last;
        s.percent = -1;
        s.asleep = true;
        ctx.Add(s, kVid, kPid);
        return;
    }
    DeviceStatus s;
    s.key = L"zhuaudio:3654:5055";
    s.name = HidProduct(*colls.front());
    if (s.name.empty()) s.name = L"ZhuAudio headset";
    s.kind = DeviceKind::Headset;
    s.via = L"2.4 GHz receiver";
    s.graceSec = 1800;
    s.percent = percent;
    state.misses = 0;
    state.answered = true;
    state.nextAsk = now + kAskIntervalMs;
    state.last = s;
    ctx.Add(s, kVid, kPid);
}
