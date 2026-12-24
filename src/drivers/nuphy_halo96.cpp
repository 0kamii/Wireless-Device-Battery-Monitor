// NuPhy Halo96 V2 and Halo75 V2 with custom battery firmware. Protocol and hardware evidence
// are in docs/nuphy-halo96-v2.md and docs/nuphy-halo75-v2.md. The stock receiver forwards the reports.
// Halo75 V2 frame from https://github.com/padronjosef/nuphy-air60-v2-firmware (battery_report.h).
#include "drivers.h"
#include "nuphy_protocol.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>

namespace {

constexpr USHORT kVendor = 0x19f5, kProduct = 0x3247;
constexpr DWORD kReadTimeoutMs = 250;

struct Model {
    const wchar_t* product;
    const wchar_t* name;
    ULONGLONG sampleLifetimeMs;
    bool singleReport;  // one 0x03xx / 0x04xx usage instead of the Halo96 burst
};

constexpr Model kModels[] = {
    { L"NuPhy Halo96 V2 Dongle", L"NuPhy Halo96 V2", 35000, false },         // frame about every 15 seconds
    { L"NuPhy Halo75 V2 Dongle", L"NuPhy Halo75 V2", 30 * 60 * 1000, true },  // on change and every 5 minutes, silent while asleep
};

class Receiver {
public:
    Receiver(const HidColl& collection, const Model& model) : collection_(collection), model_(model) {
        if (stop_) thread_ = CreateThread(nullptr, 0, Listen, this, 0, nullptr);
    }

    ~Receiver() {
        if (thread_) {
            SetEvent(stop_);
            WaitForSingleObject(thread_, INFINITE);
            CloseHandle(thread_);
        }
        if (stop_) CloseHandle(stop_);
    }

    bool Running() const { return thread_ != nullptr; }
    const wchar_t* Name() const { return model_.name; }
    bool SingleReport() const { return model_.singleReport; }

    nuphy::BatterySample Sample() {
        AcquireSRWLockShared(&lock_);
        const auto sample = GetTickCount64() - receivedMs_ <= model_.sampleLifetimeMs ? sample_ : nuphy::BatterySample{};
        ReleaseSRWLockShared(&lock_);
        return sample;
    }

private:
    static DWORD WINAPI Listen(LPVOID arg) {
        static_cast<Receiver*>(arg)->ReadReports();
        return 0;
    }

    void UpdateSample(nuphy::BatterySample sample, ULONGLONG now) {
        AcquireSRWLockExclusive(&lock_);
        sample_ = sample;
        receivedMs_ = now;
        ReleaseSRWLockExclusive(&lock_);
    }

    void ReadReports() {
        HidDev device;
        nuphy::BatteryFrame frame;
        std::vector<BYTE> report;
        while (WaitForSingleObject(stop_, 0) == WAIT_TIMEOUT) {
            if (!device.ok() && !device.OpenReadOnly(collection_)) {
                if (WaitForSingleObject(stop_, kReadTimeoutMs) != WAIT_TIMEOUT) break;
                continue;
            }

            const ULONGLONG started = GetTickCount64();
            const int count = device.Read(report, kReadTimeoutMs);
            const ULONGLONG now = GetTickCount64();
            if (count < 0) {
                // A rapid failure means the handle may have been invalidated by a USB reconnect.
                // An ordinary read timeout leaves the stream open.
                if (now - started < kReadTimeoutMs / 2) {
                    device.Close();
                    frame = {};
                    UpdateSample({}, now);
                    if (WaitForSingleObject(stop_, kReadTimeoutMs) != WAIT_TIMEOUT) break;
                }
                continue;
            }
            const auto sample = model_.singleReport ? nuphy::DecodeSingleReport(report.data(), report.size())
                                                    : frame.Consume(report.data(), report.size(), now);
            if (sample.percent >= 0) UpdateSample(sample, now);
        }
    }

    HidColl collection_;
    const Model& model_;
    HANDLE stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread_ = nullptr;
    SRWLOCK lock_ = SRWLOCK_INIT;
    nuphy::BatterySample sample_;
    ULONGLONG receivedMs_ = 0;
};

}  // namespace

void PollNuphyHalo96(PollContext& ctx) {
    // The receiving thread preserves the timing of the burst without making the
    // normal poll wait for the next 15-second broadcast, including on stock firmware.
    static std::map<std::wstring, std::unique_ptr<Receiver>> receivers;
    static std::set<std::wstring> answered;  // keys read since the app started
    std::set<std::wstring> present;
    for (const auto* c : ctx.Find(kVendor, kProduct, [](const HidColl& c) {
             return c.iface == 1 && c.page() == 0x000c && c.usage() == 0x0001 && c.inLen() == 3;
         })) {
        auto it = receivers.find(c->path);
        if (it == receivers.end()) {
            // Other NuPhy models share this receiver VID/PID.
            const std::wstring product = HidProduct(*c);
            const auto* model = std::find_if(std::begin(kModels), std::end(kModels),
                                             [&](const Model& m) { return product == m.product; });
            if (model == std::end(kModels)) continue;
            auto receiver = std::make_unique<Receiver>(*c, *model);
            if (!receiver->Running()) continue;
            it = receivers.emplace(c->path, std::move(receiver)).first;
        }
        present.insert(c->path);

        const auto sample = it->second->Sample();
        DeviceStatus status;
        status.key = L"nuphy:" + c->path;
        if (sample.percent >= 0) {
            answered.insert(status.key);
        } else {
            // The Halo75 V2 can stay silent for 5 minutes after the app starts, and longer while asleep. If it was
            // read before, list it so the app shows its last level (restored from the battery history after a restart).
            const bool read = answered.count(status.key) != 0;
            if (!it->second->SingleReport() || (!read && !ctx.SeenBefore(status.key))) continue;
            status.outcome = read ? BatteryOutcome::NoResponse : BatteryOutcome::NotYetRead;
        }
        status.name = it->second->Name();
        status.via = L"2.4 GHz receiver";
        status.kind = DeviceKind::Keyboard;
        status.charging = sample.charging;
        status.showLastBatteryOffline = it->second->SingleReport();
        // The Halo75 V2 firmware always says 100% while charging: keep showing the last real level instead.
        if (!sample.charging || !it->second->SingleReport()) status.percent = sample.percent;
        ctx.Add(status, kVendor, kProduct);
    }
    for (auto it = receivers.begin(); it != receivers.end();) {
        if (present.count(it->first)) ++it;
        else it = receivers.erase(it);
    }
}
