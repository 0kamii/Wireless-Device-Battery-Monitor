// iKF headsets on their 2.4 GHz receivers (VID 38B1): read-only battery query on the vendor
// collection FF00:0001 (64-byte reports), the same command iKF Hub sends to every model.
// PIDs and names come from iKF Hub's public product list (pcGameProduct/list, hasDongle=1) and
// its HIDManager, which uses one battery query and reply parser for all models.
// Only 0x3411 (iKF-V11 Pro) is hardware-tested; the other models share the same protocol stack
// in iKF Hub. Protocol and confirmed frames: ikf_protocol.h.
#include "drivers.h"
#include "ikf_protocol.h"

namespace {

constexpr USHORT kVid = 0x38B1;
constexpr USHORT kPage = 0xFF00;
constexpr USHORT kUsage = 0x0001;

struct Model {
    USHORT pid;
    const wchar_t* name;
    const wchar_t* key;
};

constexpr Model kModels[] = {
    { 0x3411, L"iKF-V11 Pro", L"ikf:38b1:3411" },
    { 0x3412, L"iKF-King G", L"ikf:38b1:3412" },
    { 0x3418, L"iKF-影刺 Pro", L"ikf:38b1:3418" },
    { 0x3419, L"iKF-V11 Pro 2.0", L"ikf:38b1:3419" },
    { 0x341A, L"iKF-V11 Turbo", L"ikf:38b1:341a" },
};

int QueryBattery(const HidColl& c) {
    HidDev d;
    if (!d.Open(c)) return -1;
    static BYTE seq = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        d.Flush();
        BYTE q[Ikf::kReportLen];
        Ikf::BuildBatteryQuery(q, sizeof(q), seq++);
        if (!d.Write(std::vector<BYTE>(q, q + sizeof(q)), 300)) return -1;
        const ULONGLONG end = GetTickCount64() + 800;
        for (;;) {
            const LONGLONG left = (LONGLONG)end - (LONGLONG)GetTickCount64();
            if (left <= 0) break;
            std::vector<BYTE> r;
            if (d.Read(r, (int)left) < 0) break;
            int percent = -1;
            if (Ikf::DecodeBattery(r.data(), r.size(), percent)) return percent;
        }
    }
    return -1;
}

}  // namespace

void PollIkf(PollContext& ctx) {
    for (const Model& model : kModels) {
        if (ctx.IsClaimed(kVid, model.pid)) continue;
        for (const HidColl* c : ctx.Find(kVid, model.pid, [](const HidColl& c) {
                 return c.page() == kPage && c.usage() == kUsage && c.inLen() == Ikf::kReportLen && c.outLen() == Ikf::kReportLen;
             })) {
            const int percent = QueryBattery(*c);
            if (percent < 0) continue;
            DeviceStatus s;
            s.key = model.key;
            s.name = model.name;
            s.kind = DeviceKind::Headset;
            s.via = L"2.4 GHz receiver";
            s.percent = percent;
            s.graceSec = 1800;
            ctx.Add(s, kVid, model.pid);
            break;
        }
    }
}
