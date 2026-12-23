#include "battery_history.h"
#include "history_model.h"
#include "demo_history.h"
#include "runtime_estimate.h"
#include "i18n.h"
#include "krispy_win.h"
#include "strip_view.h"
#include "memory_trim.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace battery_history {
namespace {

Store g_store;
std::set<std::wstring> g_keysAtStartup;  // see KeysAtStartup()
bool g_demo = false;
std::wstring g_file;
class View;
View* g_view = nullptr;
std::wstring g_key, g_name;
std::string g_icon = "device";
void (*g_openDashboard)(const std::wstring& key) = nullptr;
int g_days = 7;
constexpr int64_t kSecondsPerDay = 86400;
constexpr DWORD kMaxFileBytes = 4 * 1024 * 1024;
constexpr DWORD kCompactAfterBytes = 1024 * 1024;

int64_t UtcNow() { return static_cast<int64_t>(std::time(nullptr)); }

// Plain ASCII rows only, with a hex-encoded device key. No telemetry is uploaded.
std::wstring HistoryPath() {
    wchar_t appdata[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata, MAX_PATH);
    if (!n || n >= MAX_PATH) return {};
    std::wstring folder = std::wstring(appdata) + L"\\WirelessBattery";
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return {};
    return folder + L"\\battery_history.tsv";
}

bool WriteAll(HANDLE file, const std::string& data) {
    size_t offset = 0;
    while (offset < data.size()) {
        DWORD written = 0;
        DWORD count = static_cast<DWORD>(std::min<size_t>(data.size() - offset, 1 << 20));
        if (!WriteFile(file, data.data() + offset, count, &written, nullptr) || !written) return false;
        offset += written;
    }
    return true;
}

bool Rewrite() {
    if (g_file.empty()) return false;
    // Bound the on-disk file even if device keys are unusually long.
    std::string bytes = g_store.Serialize();
    while (bytes.size() > 2 * 1024 * 1024 && !g_store.samples.empty()) {
        const size_t drop = std::max<size_t>(1, g_store.samples.size() / 8);
        g_store.samples.erase(g_store.samples.begin(), g_store.samples.begin() + drop);
        bytes = g_store.Serialize();
    }
    const std::wstring temp = g_file + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool ok = WriteAll(file, bytes) && FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok || !MoveFileExW(temp.c_str(), g_file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

// Applies `change` to the store and saves it; undone if the file could not be saved.
template <class Change>
bool ChangeAndSave(Change change) {
    Store before = g_store;
    change(g_store);
    if (Rewrite()) return true;
    g_store = std::move(before);
    return false;
}

void Append(const Sample& s) {
    if (g_file.empty()) return;
    const std::string line = Encode(s);
    HANDLE file = CreateFileW(g_file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    const bool ok = WriteAll(file, line);
    LARGE_INTEGER size{};
    const bool compact = ok && GetFileSizeEx(file, &size) && size.QuadPart > kCompactAfterBytes;
    CloseHandle(file);
    if (compact) Rewrite();
}

void Load() {
    if (g_file.empty()) return;
    HANDLE file = CreateFileW(g_file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return; // first run
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length) || length.QuadPart < 0 || length.QuadPart > kMaxFileBytes) {
        CloseHandle(file); g_file.clear(); return; // leave an unexpectedly large file untouched
    }
    std::string data(static_cast<size_t>(length.QuadPart), '\0');
    size_t offset = 0;
    bool ok = true;
    while (offset < data.size()) {
        DWORD got = 0;
        DWORD count = static_cast<DWORD>(std::min<size_t>(data.size()-offset, 1 << 20));
        if (!ReadFile(file, &data[offset], count, &got, nullptr) || !got) { ok = false; break; }
        offset += got;
    }
    CloseHandle(file);
    if (!ok) return;
    g_store.Load(data, UtcNow());
    if (data != g_store.Serialize()) Rewrite(); // remove expired/malformed/incomplete records at startup
}

std::vector<Sample> Visible(int64_t now) {
    const int64_t since = now - static_cast<int64_t>(g_days) * kSecondsPerDay;
    if (!g_demo) return g_store.For(g_key, since, now);
    auto points = DemoSamples(g_key, now);
    points.erase(std::remove_if(points.begin(), points.end(), [since](const Sample& s) {
        return s.timestamp < since;
    }), points.end());
    return points;
}

constexpr int64_t kMaxConnectedGap = 4 * 3600;

std::wstring FormatRemaining(double hours) {
    // Rounded whole hours. Avoid giving a minute-accurate forecast from integer battery percentages.
    const int total = static_cast<int>(std::round(hours));
    const int days = total / 24;
    const int hrs = total % 24;
    if (days > 0) return TF(L"~{days} d {hours} h", {
        {L"days", std::to_wstring(days)}, {L"hours", std::to_wstring(hrs)}});
    return TF(L"~{hours} h", {{L"hours", std::to_wstring(total)}});
}

// "Battery history - <device>": the period, five numbers, the time left and the chart.
class View : public kwin::Window {
public:
    bool Start() {
        MinSize(880, 620);
        if (!Open(nullptr, std::wstring(T(L"Battery history")) + L" - " + g_name, 960, 680, true)) return false;
        ShowWindow(wnd, SW_SHOWNORMAL);
        SetForegroundWindow(wnd);
        return true;
    }

private:
    enum : int { ID_DAYS = 1, ID_CLEAR = 5, ID_DASHBOARD = 6 };

    void Panel(kui::Canvas& c, float x, float y, float w, float h) { c.Card(x, y, w, h, pixel() ? 16.0f : 14.0f, t(), t().panel); }

    void Paint(kui::Canvas& c) override {
        using namespace kui;
        const int64_t now = UtcNow();
        const auto points = Visible(now);
        const Stats stats = Summarize(points);
        const RuntimeEstimate forecast = EstimateRuntime(g_demo ? DemoSamples(g_key, now) : g_store.For(g_key, now - kRetentionSeconds, now), now);
        const wchar_t* spans[] = { T(L"Last 24 hours"), T(L"Last 7 days"), T(L"Last 30 days") };
        const int days[] = { 1, 7, 30 };
        float x = 24, y = y0 + 4;
        for (int i = 0; i < 3; ++i) x += Tab(c, ID_DAYS + i, x, y, spans[i], g_days == days[i]) + 6;
        const std::wstring clear = T(L"Clear device history");
        const float cw = ButtonWidth(c, clear);
        Button(c, ID_CLEAR, W - 24 - cw, y, clear, kwin::Look::Danger, !g_demo && stats.count > 0);
        y += 50;

        const std::wstring head = std::wstring(T(L"Battery history")) + L"  •  " + g_name;
        if (pixel()) gear::Sprite(c, (std::string("m_") + g_icon).c_str(), 24, y + 1, 26, { { 'a', t().fg }, { 'b', t().sub }, { 'k', t().sub }, { 'w', t().sub }, { 'g', t().badF } });
        else c.Icon(g_icon.c_str(), 24, y + 1, 26, t().fg);
        float room = W - 86;  // the title is shortened to leave room for the button
        if (g_openDashboard) {
            const std::wstring back = T(L"Return to dashboard");
            const float bw = ButtonWidth(c, back);
            Button(c, ID_DASHBOARD, W - 24 - bw, y - 3, back, kwin::Look::Plain);
            room -= bw + 14;
        }
        const float hw = c.Text(head, 62, y, room - (g_demo ? 220 : 0), 28, 22, 700, t().fg);
        if (g_demo) c.Text(T(L"Demo readings (not saved)"), 62 + hw + 14, y + 3, 0, 24, 13, 400, t().sub);
        Hot(900, 24, y, room, 28, head, kwin::Role::Text);
        y += 42;

        std::wstring delta = L"\u2013";
        Col deltaInk = t().fg;
        if (stats.count >= 2) {
            const int change = stats.last - stats.first;
            delta = (change > 0 ? L"+" : L"") + std::to_wstring(change) + L" " + T(L"pp");
            deltaInk = change < 0 ? t().bad : change > 0 ? t().good : t().fg;
        }
        const auto pct = [&](int v) { return stats.count ? std::to_wstring(v) + L"%" : std::wstring(L"\u2013"); };
        const struct { const wchar_t* name; std::wstring value; Col ink; } cells[] = {
            { T(L"Latest"), pct(stats.last), t().sky }, { T(L"Lowest"), pct(stats.lowest), t().fg }, { T(L"Highest"), pct(stats.highest), t().fg },
            { T(L"Change"), delta, deltaInk }, { T(L"Readings"), std::to_wstring(stats.count), t().fg } };
        const float sw = (W - 48 - 40) / 5;
        for (int i = 0; i < 5; ++i) {
            const float sx = 24 + i * (sw + 10);
            Panel(c, sx, y, sw, 76);
            c.Text(cells[i].name, sx + 16, y + 14, sw - 32, 18, 12, 400, t().sub);
            c.Text(cells[i].value, sx + 16, y + 34, sw - 32, 28, 24, 700, cells[i].ink);
            Hot(910 + i, sx, y, sw, 76, std::wstring(cells[i].name) + L": " + cells[i].value, kwin::Role::Text);
        }
        y += 90;

        std::wstring value, details;
        Col ink = t().sky;
        switch (forecast.state) {
            case RuntimeState::Ready: {
                const int rate = static_cast<int>(std::round(forecast.percentPerHour * 240.0));
                value = FormatRemaining(forecast.hoursRemaining);
                details = TF(L"Recent discharge: {rate} pp/day · {count} readings", {
                    {L"rate", std::to_wstring(rate / 10) + L"." + std::to_wstring(rate % 10)}, {L"count", std::to_wstring(forecast.sampleCount)}});
                break;
            }
            case RuntimeState::Charging:
                value = T(L"Currently charging");
                details = T(L"No remaining-time estimate while charging.");
                ink = t().good;
                break;
            case RuntimeState::Stale:
                value = T(L"No recent readings");
                details = T(L"Connect the device to resume forecasting.");
                break;
            case RuntimeState::Flat:
                value = T(L"Insufficient decline");
                details = T(L"A measurable discharge trend is required.");
                break;
            default:
                value = T(L"Collecting data");
                details = T(L"Requires 4 readings, 2 hours and 3 percentage points of decline.");
                break;
        }
        Panel(c, 24, y, W - 48, 74);
        const std::wstring left = T(L"Estimated time to empty");
        c.Text(left, 40, y + 14, 420, 18, 13, 400, t().sub);
        c.Text(value, 40, y + 32, 420, 28, 22, 700, ink);
        const float dh = c.Para(details, 0, 0, 420, 13, 18, 400, 0);
        c.Para(details, W - 40 - 420, y + 37 - dh / 2, 420, 13, 18, 400, t().sub, Right);
        Hot(920, 24, y, W - 48, 74, left + L": " + value + L". " + details, kwin::Role::Text);
        y += 88;

        // The chart.
        const float h = H - 24 - y;
        Panel(c, 24, y, W - 48, h);
        const Col rec = !pixel() ? t().skyF : style == kXmas ? X(0x8fd0ee) : X(0x2a8be0);
        float kx = 40;
        const auto legend = [&](Col col, const std::wstring& s) {
            c.Box(kx, y + 21, 14, 4, 2, col);
            kx += 20 + c.Text(s, kx + 20, y + 14, 0, 18, 12, 400, t().sub) + 16;
        };
        legend(rec, T(L"recorded battery"));
        legend(t().good, T(L"measured increase"));
        c.Text(T(L"Trend estimates are approximate; missing samples are not inferred."), W - 40, y + 14, W - 80 - (kx - 40), 18, 12, 400, t().sub, Right);
        const float px = 40 + 44, py = y + 38, pw = W - 40 - px, ph = h - 38 - 6 - 18 - 14;
        const float in = pixel() ? 14.0f : 0.0f;
        for (int i = 0; i <= 4; ++i) {
            const float gy = py + in + (ph - in - 12) * i / 4;
            c.Text(std::to_wstring(100 - i * 25) + L"%", px - 8, gy, 0, 12, 12, 400, t().sub, Right);
        }
        const int64_t span = (int64_t)g_days * kSecondsPerDay, since = now - span;
        if (pixel()) {
            gear::Cfg g;
            g.scene = gear::Scene::Chart, g.id = "mouse", g.w = pw, g.h = ph, g.c = 6, g.r = 12, g.noValue = g.live = true, g.seed = g_days;
            g.hist = strip_view::Levels(points, since, now, 60);
            Scene(c, 1, px, py, 1, g);
        } else {
            c.Box(px, py, pw, ph, 8, t().well);
            for (int i = 0; i <= 4; ++i) c.Box(px, py + 4 + (ph - 8) * i / 4, pw, 1, 0, t().line);
            const auto at = [&](const Sample& s) {
                return POINTFLOAT{ px + 4 + (pw - 8) * std::min(1.0f, std::max(0.0f, (float)((double)(s.timestamp - since) / span))), py + 4 + (ph - 8) * (100 - s.percent) / 100 };
            };
            // One line for each stretch without a gap; the parts that go up are green.
            std::vector<POINTFLOAT> run;
            bool up = false;
            const auto flush = [&] { if (run.size() > 1) c.Polyline(run, 2.5f, up ? t().goodF : t().skyF); run.clear(); };
            for (size_t i = 0; i < points.size(); ++i) {
                const POINTFLOAT p = at(points[i]);
                if (i) {
                    const Sample &a = points[i - 1], &b = points[i];
                    const bool joined = b.timestamp > a.timestamp && b.timestamp - a.timestamp <= kMaxConnectedGap && std::abs(b.percent - a.percent) <= 25;
                    const bool rise = b.percent > a.percent;
                    if (!joined || rise != up) flush(), up = rise;
                    if (joined && run.empty()) run.push_back(at(a));
                    if (!joined) continue;
                }
                if (i) run.push_back(p);
            }
            flush();
            for (size_t i = 0; i < points.size(); ++i)  // few enough to stay apart
                if (i + 1 == points.size() || points.size() <= 70 || i % 10 == 0) {
                    const POINTFLOAT p = at(points[i]);
                    c.Disc(p.x, p.y, i + 1 == points.size() ? 4.0f : 3.0f, i && points[i].percent > points[i - 1].percent ? t().goodF : t().skyF);
                }
        }
        if (points.empty()) c.Text(T(L"No readings in this period"), px, py, pw, ph, 13, pixel() ? 700 : 600, pixel() ? t().fg : t().sub, Center);
        const std::wstring from = g_days == 1 ? std::wstring(T(L"24h ago")) : TF(L"{days} days ago", {{L"days", std::to_wstring(g_days)}});
        c.Text(from, px, y + h - 32, 0, 18, 12, 400, t().sub);
        c.Text(T(L"Now"), W - 40, y + h - 32, 0, 18, 12, 400, t().sub, Right);
    }

    void Click(int id) override {
        if (id >= ID_DAYS && id < ID_DAYS + 3) {
            const int days[] = { 1, 7, 30 };
            g_days = days[id - ID_DAYS];
            Repaint();
        } else if (id == ID_CLEAR && !g_demo &&
                   kwin::Ask(wnd, T(L"Clear device history"), T(L"Clear battery history for this device?"), "trash")) {
            if (!ChangeAndSave([](Store& s) { s.Clear(g_key); })) kwin::Say(wnd, T(L"Battery history"), T(L"Could not save history changes."));
            Repaint();
        } else if (id == ID_DASHBOARD && g_openDashboard) {
            const std::wstring key = g_key;
            const auto open = g_openDashboard;
            DestroyWindow(wnd);  // deletes this
            open(key);
        }
    }
    void Closed() override {
        g_view = nullptr;
        kui::Trim();
        memory_trim::Soon();
        delete this;
    }
};

} // namespace

void Initialize(bool demo) {
    g_demo = demo;
    g_store = Store{};
    g_file.clear();
    if (!demo) {
        g_file = HistoryPath();
        Load();
    }
    g_keysAtStartup.clear();
    for (const auto& s : g_store.samples) g_keysAtStartup.insert(s.key);
}

const std::set<std::wstring>& KeysAtStartup() { return g_keysAtStartup; }

bool ClearDevice(const std::wstring& key) {
    if (g_demo) return true;
    bool any = false;
    for (const auto& s : g_store.samples) any |= s.key == key;
    if (!any) return true;
    if (!ChangeAndSave([&key](Store& s) { s.Clear(key); })) return false;
    if (g_view && key == g_key) g_view->Repaint();
    return true;
}

std::set<std::wstring> Keys() {
    std::set<std::wstring> out;
    for (const auto& s : g_store.samples) out.insert(s.key);
    return out;
}

long long LastReadingTime(const std::wstring& key) {
    long long t = 0;
    for (const auto& s : g_store.samples)
        if (s.key == key && s.timestamp > t) t = s.timestamp;
    return t;
}

void Observe(const std::wstring& key, int percent, bool charging, int64_t receivedAt) {
    if (g_demo) return;
    Sample s{key, receivedAt > 0 ? receivedAt : UtcNow(), percent, charging};
    if (g_store.Record(s)) {
        Append(s);
        if (g_view && key == g_key) g_view->Repaint();
    }
}

double HoursRemaining(const std::wstring& key) {
    if (key.empty()) return -1;
    const int64_t now = UtcNow();
    const auto points = g_demo ? DemoSamples(key, now) : g_store.For(key, now - kRetentionSeconds, now);
    const RuntimeEstimate forecast = EstimateRuntime(points, now);
    return forecast.state == RuntimeState::Ready ? forecast.hoursRemaining : -1;
}

std::wstring RemainingText(const std::wstring& key) {
    const double hours = HoursRemaining(key);
    return hours >= 0 ? FormatRemaining(hours) : L"";
}

std::wstring FormatHours(double hours) { return FormatRemaining(hours); }

double RoughHoursRemaining(const std::wstring& key) {
    if (key.empty()) return -1;
    const int64_t now = UtcNow();
    auto points = g_demo ? DemoSamples(key, now) : g_store.For(key, now - kRetentionSeconds, now);
    if (points.size() < 2) return -1;
    std::stable_sort(points.begin(), points.end(), [](const Sample& a, const Sample& b) { return a.timestamp < b.timestamp; });
    const Sample& latest = points.back();
    if (latest.charging || latest.percent <= 0 || now - latest.timestamp > 24 * 3600) return -1;
    // the current discharge: back from the latest reading while not charging and not rising
    size_t start = points.size() - 1;
    while (start > 0 && !points[start - 1].charging && points[start - 1].percent >= points[start].percent) --start;
    const double hours = (latest.timestamp - points[start].timestamp) / 3600.0;
    const int drop = points[start].percent - latest.percent;
    if (hours < 1.0 || drop < 1) return -1;
    const double perHour = drop / hours;
    const double left = latest.percent / perHour;
    return std::isfinite(left) && left <= 90.0 * 24.0 ? left : -1;
}

std::vector<Point> Recent(const std::wstring& key, int hours) {
    std::vector<Point> out;
    if (key.empty() || hours <= 0) return out;
    const int64_t now = UtcNow();
    const auto points = g_demo ? DemoSamples(key, now) : g_store.For(key, now - (int64_t)hours * 3600, now);
    for (const auto& s : points)
        if (s.timestamp >= now - (int64_t)hours * 3600) out.push_back({ s.timestamp - now, s.percent, s.charging });
    std::sort(out.begin(), out.end(), [](const Point& a, const Point& b) { return a.secondsAgo < b.secondsAgo; });
    return out;
}

std::wstring TimeToEmpty(const std::wstring& key) {
    if (g_demo) return {};
    const int64_t now = UtcNow();
    const RuntimeEstimate forecast = EstimateRuntime(g_store.For(key, now - kRetentionSeconds, now), now);
    if (forecast.state != RuntimeState::Ready || forecast.hoursRemaining <= 0) return {};
    return FormatRemaining(forecast.hoursRemaining);
}

std::wstring EstimatedRuntimeText(const std::wstring& key) {
    if (key.empty()) return {};
    const int64_t now = UtcNow();
    const auto samples = g_demo ? DemoSamples(key, now) : g_store.For(key, now - kRetentionSeconds, now);
    return CompactRuntimeText(EstimateRuntime(samples, now));
}

void Show(HWND, const std::wstring& key, const std::wstring& displayName, const char* icon) {
    if (key.empty()) return;
    g_key = key;
    g_name = displayName;
    g_icon = icon;
    if (g_view) {
        g_view->Title(std::wstring(T(L"Battery history")) + L" - " + displayName);
        if (IsIconic(g_view->wnd)) ShowWindow(g_view->wnd, SW_RESTORE);
        SetForegroundWindow(g_view->wnd);
        return;
    }
    g_days = 7;
    g_view = new View;
    if (!g_view->Start()) delete g_view, g_view = nullptr;
}
void Restyle() { if (g_view) g_view->Restyle(); }
void Close() { if (g_view) DestroyWindow(g_view->wnd); }
std::vector<Sample> Readings(const Store& store, const std::wstring& key, int64_t since, int64_t now) {
    if (!g_demo) return store.For(key, since, now);
    auto points = DemoSamples(key, now);
    points.erase(std::remove_if(points.begin(), points.end(), [since](const Sample& s) { return s.timestamp < since; }), points.end());
    return points;
}
void SetDashboardOpener(void (*open)(const std::wstring& key)) { g_openDashboard = open; }
const Store& GetStore() { return g_store; }

bool ClearAll() {
    if (g_demo) return true;
    if (!ChangeAndSave([](Store& s) { s.samples.clear(); })) return false;
    if (g_view) g_view->Repaint();
    return true;
}
} // namespace battery_history
