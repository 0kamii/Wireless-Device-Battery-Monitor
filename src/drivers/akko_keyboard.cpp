// Akko "2.4G Wireless Keyboard" receiver (25A7:2420, product string "2.4G Wireless Device") and the
// keyboards behind it on 2.4 GHz (御斧 / ROYALAXE R87, R100, Y98; device request #4606). It is a generic
// ODM receiver without a vendor collection: the battery is asked for through the keyboard collection of
// interface 0 (0001:0006), which carries one unnumbered 64-byte feature report. Windows keeps keyboard
// collections for the system, so the handle is opened without read/write access (HidDev::OpenFeatureOnly):
// feature reports work on such a handle, and no key report is ever read.
//
// Two firmware families answer on this id, so two read-only exchanges are tried in turn. Nothing else is
// ever sent: no output report, no setting, no mode change. Frames and timings: docs/akko_keyboard_receiver.md.
//
//  1. Status query 0x83, for the "yc300" keyboard behind a ROYALAXE R87 (s0ng1v/Octans, GPL-3.0:
//     engine/prototable.h, "single-shot 0x83 BIT7-checked query"; reply layout as ported in
//     wushuai0802/myfinder-device-battery, engine/providers/akko_yzw.py). Not seen on the hardware the
//     frames below come from: there it answered all zeros, which is what lets query 2 run.
//       SET_FEATURE report 0: [83][00 x6][7C][00 ...]              7C = ~83
//       GET_FEATURE report 0: [00][level][charging][01][00][01]    keyboard linked
//                            all zeros                            not linked, or another family
//
//  2. Akko's own web driver (web.akkogear.com, device type "DeviceYZW", class ZF; read through
//     battery-hub/battery-hub src/main/hid/drivers/table.js, MIT). Read on a keyboard behind a
//     25A7:2420 receiver, after the report id byte:
//       SET_FEATURE report 0: [FD][00 ...]   GET_FEATURE: [AA][55][01]            a keyboard is on 2.4 GHz
//       SET_FEATURE report 0: [FB][00 ...]   GET_FEATURE: [01][level][00][01]     awake
//                                                 [01][level][01][01]     idle: the level is kept
//                                                 [00][level][01][00]     asleep or away: the level is kept
//     The web driver sends FB every 2 s. These frames carry no charging flag.
#include "drivers.h"

#include <algorithm>
#include <cwctype>

namespace {

constexpr USHORT kVid = 0x25A7;
constexpr USHORT kPid = 0x2420;
constexpr USHORT kPage = 0x0001;
constexpr USHORT kUsage = 0x0006;
constexpr size_t kLen = 65;  // report id 0 + 64-byte payload
constexpr BYTE kCmdStatus = 0x83;
constexpr BYTE kCmdLink = 0xFD;
constexpr BYTE kCmdBattery = 0xFB;
constexpr int kReads = 4;
constexpr int kReadWaitMs = 20;

// Whether a device answered a query.
enum class Result { Answered, Silent, Failed };
// What an answer means for the keyboard behind the receiver.
enum class Answer { Level, Asleep, None };

struct Outcome {
    Result result = Result::Failed;
    Answer answer = Answer::None;
};

struct Reading {
    int percent = -1;       // the receiver's level; while the keyboard is idle, asleep or away, the one it keeps
    bool charging = false;  // only the 0x83 reply has a charging flag
};

bool IsChannel(const HidColl& c) {
    return c.iface == 0 && c.page() == kPage && c.usage() == kUsage && c.featLen() == kLen;
}

bool IsLevel(int v) { return v >= 1 && v <= 100; }

// Sets feature report 0 to `payload` (zero-padded) and reads the report back, up to kReads times
// kReadWaitMs apart. `reply` gets the 64-byte payload after the report id byte. Answered: the first read
// that was neither all zeros nor an echo of the request. Silent: every read was. Failed: the report
// could not be set or read.
Result Exchange(HidDev& d, const std::vector<BYTE>& payload, std::vector<BYTE>& reply) {
    std::vector<BYTE> req(kLen, 0);
    std::copy(payload.begin(), payload.end(), req.begin() + 1);
    if (!d.SetFeature(req)) return Result::Failed;
    for (int i = 0; i < kReads; ++i) {
        Sleep(kReadWaitMs);
        std::vector<BYTE> r;
        if (!d.GetFeature(0x00, r) || r.size() != kLen) return Result::Failed;
        reply.assign(r.begin() + 1, r.end());
        if (std::any_of(reply.begin(), reply.end(), [](BYTE b) { return b != 0; }) && reply != payload)
            return Result::Answered;
    }
    return Result::Silent;
}

// Query 1. An answer of another shape is reported as Answered with Answer::None, so that nothing more
// is sent to a keyboard that did not react as this family does.
Outcome ReadStatus(HidDev& d, Reading& out) {
    std::vector<BYTE> p(kLen - 1, 0);
    p[0] = kCmdStatus;
    p[7] = (BYTE)~kCmdStatus;
    std::vector<BYTE> r;
    Result result = Exchange(d, p, r);
    if (result != Result::Answered) return { result, Answer::None };
    if (!IsLevel(r[1])) return { result, Answer::None };
    if (r[3] == 0x01 && r[4] == 0x00 && r[5] == 0x01) {
        out.percent = r[1];
        out.charging = r[2] != 0;
        return { result, Answer::Level };
    }
    if (r[0] == 0x00 && r[3] == 0x00 && r[4] == 0x00 && r[5] == 0x00) return { result, Answer::Asleep };
    return { result, Answer::None };
}

// Query 2, Akko's web driver's reads: FD first, which the receiver answers AA 55 while a keyboard is on
// 2.4 GHz, then FB for the level. `linked` is true only after that answer, so a receiver that does not
// speak this protocol is never asked for a battery.
Outcome ReadBattery(HidDev& d, bool& linked, Reading& out) {
    linked = false;
    std::vector<BYTE> p(kLen - 1, 0);
    std::vector<BYTE> r;
    p[0] = kCmdLink;
    if (Exchange(d, p, r) != Result::Answered || r[0] != 0xAA || r[1] != 0x55) return {};
    linked = true;
    std::fill(p.begin(), p.end(), 0);
    p[0] = kCmdBattery;
    Result result = Exchange(d, p, r);
    if (result == Result::Failed) return {};
    if (result == Result::Silent) return { result, Answer::Asleep };  // linked, but no frame this time
    if (r[0] > 1 || r[2] > 1 || r[3] > 1 || !IsLevel(r[1])) return { result, Answer::None };
    out.percent = r[1];
    if (r[0] == 1 && r[2] == 0) return { result, Answer::Level };  // readable, and awake
    return { result, Answer::Asleep };
}

// The receiver's own string is the generic "2.4G Wireless Device".
std::wstring DisplayName(const HidColl& c) {
    std::wstring name = HidProduct(c);
    std::wstring low = name;
    std::transform(low.begin(), low.end(), low.begin(), [](wchar_t ch) { return (wchar_t)towlower(ch); });
    return low.find(L"keyboard") != std::wstring::npos ? name : std::wstring(L"Akko wireless keyboard");
}

// True once FD / FB gave a frame: the 0x83 query is then left out until the receiver stops answering
// FD, for example after another keyboard was paired to it.
bool sAkkoReads = false;

}  // namespace

void PollAkkoKeyboard(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kPid)) return;
    for (const HidColl* c : ctx.Find(kVid, kPid, IsChannel)) {
        HidDev d;
        if (!d.OpenFeatureOnly(*c)) continue;
        Reading rd;
        Outcome o = sAkkoReads ? Outcome{} : ReadStatus(d, rd);
        if (o.result != Result::Answered) {  // not this family, or the report could not be exchanged
            bool linked = false;
            o = ReadBattery(d, linked, rd);
            if (!linked) {
                sAkkoReads = false;
                break;  // neither query is answered: not reported, so the menu keeps it as unsupported
            }
            sAkkoReads = true;
        }
        if (o.answer == Answer::None) break;  // linked, but no reply that reads as a battery: not reported

        DeviceStatus s;
        s.key = L"akko:25a7:2420";
        s.name = DisplayName(*c);
        s.kind = DeviceKind::Keyboard;
        s.via = L"2.4 GHz receiver";
        s.charging = rd.charging;
        s.asleep = o.answer != Answer::Level;  // idle, asleep, away or linked elsewhere: shown dimmed
        s.graceSec = 1800;
        if (rd.percent >= 0) s.percent = rd.percent;
        ctx.Add(s, kVid, kPid);
        break;
    }
}
