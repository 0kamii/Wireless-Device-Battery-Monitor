// SCUF Nemesis Pro / Nemesis Pro 8K controllers (Corsair vendor id 1B1C).
//   3A42  PC Wireless Performance Dongle, no controller linked
//   3A41  the same dongle while a controller is linked to it
//   3A3F  Nemesis Pro on its USB cable (untested)
//   3A40  "Gambit" controller on its USB cable (untested)
// All of them carry SCUF's "Blitzwave" transport (see scuf_protocol.h) on collection FF42:0001
// (65-byte reports, written with report ID 02). A battery read is:
//   request session (cmd 0, random token) -> session id; read battery status (cmd 29) -> level %, charge
//   state (0 none, 1 charging, 2 charged); release session (cmd 1). Over the dongle the host addresses the
//   controller as device 4 from host 3; on the cable from host 2. All three commands are reads: they
//   change no setting, profile or firmware, exactly as the SCUF app polls the battery.
// Runs before PollCorsair, whose generic Bragi probe would otherwise try the same collection.
#include "drivers.h"
#include "scuf_protocol.h"

#include <algorithm>
#include <random>

namespace {

const USHORT kVid = 0x1B1C;
const USHORT kDongleUnlinked = 0x3A42, kDongleLinked = 0x3A41, kRogueCable = 0x3A3F, kGambitCable = 0x3A40;

constexpr uint16_t kCmdRequestSession = 0, kCmdReleaseSession = 1, kCmdBattery = 29;
constexpr uint8_t kStatusOk = 0, kStatusNotConnected = 5;

class Blitzwave {
public:
    Blitzwave(HidDev& d, uint8_t host) : d_(d), host_(host) {}
    // Sends one command to the controller and waits for its reply. Returns false on timeout.
    bool Command(uint8_t session, uint16_t cmd, const std::vector<uint8_t>& payload, scuf::Reply& reply, int timeoutMs) {
        auto frame = scuf::BuildFrame(host_, scuf::kController, scuf::kPipeCommand, session, cmd, payload);
        std::vector<BYTE> report{ 0x02 };
        report.insert(report.end(), frame.begin(), frame.end());
        d_.Flush();
        if (!d_.Write(report)) return false;
        ULONGLONG end = GetTickCount64() + timeoutMs;
        std::vector<BYTE> r;
        for (;;) {
            int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
            if (left <= 0) return false;
            int n = d_.Read(r, left);
            if (n < 0) return false;
            scuf::Reply p;
            if (!scuf::ParseFrame(r.data(), (size_t)n, p)) continue;
            // Skip notifications (pipe 3) and replies meant for another app's session.
            if (p.pipe != scuf::kPipeReply || p.cmd != cmd || p.source != scuf::kController) continue;
            reply = p;
            return true;
        }
    }
private:
    HidDev& d_;
    uint8_t host_;
};

enum class Read { NoAnswer, NotConnected, Ok };

Read ReadBattery(HidDev& d, uint8_t host, int timeoutMs, int& level, int& charge) {
    Blitzwave b(d, host);
    static std::mt19937 rng{ std::random_device{}() };
    uint32_t token = rng();
    std::vector<uint8_t> tok{ (uint8_t)token, (uint8_t)(token >> 8), (uint8_t)(token >> 16), (uint8_t)(token >> 24) };
    scuf::Reply r;
    if (!b.Command(0, kCmdRequestSession, tok, r, timeoutMs)) return Read::NoAnswer;
    if (r.status == kStatusNotConnected) return Read::NotConnected;
    if (r.status != kStatusOk || r.data.size() < 5 || !std::equal(tok.begin(), tok.end(), r.data.begin() + 1)) return Read::NoAnswer;
    uint8_t session = r.data[0];
    Read result = Read::NoAnswer;
    if (b.Command(session, kCmdBattery, {}, r, timeoutMs) && r.status == kStatusOk && r.data.size() >= 2 && r.data[0] <= 100) {
        level = r.data[0];
        charge = r.data[1];
        result = Read::Ok;
    }
    // Always hand the session back so the SCUF app and later polls are not short of sessions.
    scuf::Reply rel;
    for (int i = 0; i < 2; i++)
        if (b.Command(session, kCmdReleaseSession, { session }, rel, timeoutMs) && rel.status != 4 && rel.status != 6) break;
    return result;
}

}  // namespace

void PollScuf(PollContext& ctx) {
    for (auto [vid, pid] : ctx.Products(kVid)) {
        bool dongle = pid == kDongleLinked || pid == kDongleUnlinked;
        bool cable = pid == kRogueCable || pid == kGambitCable;
        if (!dongle && !cable) continue;
        // The dongle without a linked controller has nothing to report.
        if (pid == kDongleUnlinked) { ctx.Claim(vid, pid); continue; }
        auto colls = ctx.Find(vid, pid, [](const HidColl& c) {
            return c.page() == 0xFF42 && c.usage() == 0x0001 && c.outLen() >= 64 && c.inLen() >= 64;
        });
        for (const HidColl* c : colls) {
            HidDev d;
            if (!d.Open(*c)) continue;
            int level = -1, charge = 0;
            Read res = ReadBattery(d, dongle ? scuf::kHostDongle : scuf::kHostCable, dongle ? 3000 : 1000, level, charge);
            std::wstring key = L"scuf:" + Hex4(pid == kGambitCable ? kGambitCable : kRogueCable);  // same pad on dongle or cable
            // Not linked, or silent and never read before: nothing worth listing.
            if (res == Read::NotConnected || (res == Read::NoAnswer && !ctx.SeenBefore(key))) { ctx.Claim(vid, pid); break; }
            DeviceStatus s;
            s.key = key;
            s.name = L"SCUF Nemesis Pro";
            s.kind = DeviceKind::Gamepad;
            s.via = dongle ? L"2.4 GHz receiver" : L"USB cable";
            s.graceSec = 1800;
            if (res == Read::Ok) {
                s.percent = Clamp100(level);
                s.charging = charge == 1 || charge == 2;
                s.full = charge == 2;
            } else {
                s.asleep = true;  // linked but silent: keep the last value
            }
            ctx.Add(s, vid, pid);
            break;
        }
    }
}
