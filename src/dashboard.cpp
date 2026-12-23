#include "dashboard.h"
#include "alert_rules.h"
#include "battery_history.h"
#include "battery_intelligence.h"
#include "i18n.h"
#include "krispy_win.h"
#include "strip_view.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

namespace dashboard {
namespace {

using battery_history::Sample;
using kui::Canvas;
using kui::Col;

constexpr int64_t kDay = 86400;

const wchar_t* KindName(const DeviceStatus& d, const char* icon) {
    if (std::string(icon) == "buds") return T(L"Earbuds");
    switch (d.kind) {
        case DeviceKind::Mouse: return T(L"Mouse");
        case DeviceKind::Headset: return T(L"Headset");
        case DeviceKind::Keyboard: return T(L"Keyboard");
        case DeviceKind::Gamepad: return T(L"Controller");
        case DeviceKind::Phone: return T(L"Phone");
        case DeviceKind::Microphone: return T(L"Microphone");
        case DeviceKind::Speaker: return T(L"Speaker");
        case DeviceKind::Touchpad: return T(L"Touchpad");
        default: return T(L"Device");
    }
}

std::wstring When(int64_t time, const wchar_t* format) {
    const std::time_t t = (std::time_t)time;
    std::tm tm{};
    localtime_s(&tm, &t);
    wchar_t buf[64]{};
    wcsftime(buf, 64, format, &tm);
    return buf;
}

std::wstring Percent(int v) { return v >= 0 ? std::to_wstring(v) + L"%" : L"\u2013"; }

class Dash;
Dash* g_dash = nullptr;
std::vector<Device> g_devices;
battery_history::Store g_store;
int g_tab = 0;       // Overview, Device Details, Battery Comparison, Charging History
int g_selected = 0;

class Dash : public kwin::Window {
public:
    bool Start(HWND owner) {
        MinSize(880, 620);
        if (!Open(owner, T(L"BatteryHub Dashboard"), 960, 680, true)) return false;
        ShowWindow(wnd, SW_SHOWNORMAL);
        SetForegroundWindow(wnd);
        return true;
    }
    void Fresh() { ++version_; Repaint(); }
    void Go(int tab) { g_tab = tab, scroll_ = 0; Repaint(); }

private:
    enum : int { ID_TAB = 1, ID_PREV = 10, ID_NEXT, ID_CARD = 100 };

    // What is worked out from the readings, kept until new ones arrive: a hover only repaints.
    struct Sums {
        std::vector<Sample> week;
        battery_intelligence::DrainRateResult drain;
        std::vector<float> levels;
    };
    std::vector<Sums> sums_;
    battery_history::Store weeks_;  // the same readings, for the comparison
    battery_intelligence::FullChargeRuntimeResult full_;
    int version_ = 1, sumsAt_ = 0, fullFor_ = -1;
    float scroll_ = 0, tall_ = 0;

    void Work() {
        const int64_t now = (int64_t)std::time(nullptr);
        if (sumsAt_ != version_ || sums_.size() != g_devices.size()) {
            sums_.clear();
            weeks_.samples.clear();
            for (const Device& device : g_devices) {
                const DeviceStatus& d = device.sample;
                Sums s;
                s.week = battery_history::Readings(g_store, d.key, now - 7 * kDay, now);
                if (Current(d) && !d.PowerPending() && !d.full)
                    s.drain = battery_intelligence::CalculateDrainRate(d.key, d.name, s.week, d.percent, d.charging, now);
                if (s.drain.statusReason.empty() && !s.drain.hasData)
                    s.drain.statusReason = T(Current(d) && d.FullyCharged() ? L"Fully charged" : L"Reading unavailable");
                s.levels = strip_view::Levels(s.week, now - 7 * kDay, now, 48);
                weeks_.samples.insert(weeks_.samples.end(), s.week.begin(), s.week.end());
                sums_.push_back(std::move(s));
            }
            sumsAt_ = version_, fullFor_ = -1;
        }
        if (g_selected < (int)g_devices.size() && fullFor_ != g_selected) {
            const std::wstring& key = g_devices[(size_t)g_selected].sample.key;
            full_ = battery_intelligence::EstimateFullChargeRuntime(key, battery_history::Readings(g_store, key, now - 30 * kDay, now), now);
            fullFor_ = g_selected;
        }
    }

    // ---- one device ----
    struct State { std::wstring text; Col ink, fill, value; gear::St st; };
    static bool Current(const DeviceStatus& d) { return d.connected && !d.asleep && d.percent >= 0; }
    State Of(const Device& device) const {
        const DeviceStatus& d = device.sample;
        const auto& c = t();
        using gear::St;
        const Col value = device.dim ? c.off : c.fg;
        if (!d.connected) return { T(L"Disconnected"), c.sub, c.off, c.off, St::Off };
        if (d.percent < 0 && d.charging) return { T(L"Charging"), c.sky, c.skyF, value, St::Charging };  // answered without a level
        if (d.percent < 0 && device.displayedPercent >= 0) return { T(L"Last known"), c.sub, c.off, c.off, St::Asleep };
        if (d.asleep) return { T(L"Sleeping"), c.sub, c.off, c.off, St::Asleep };
        if (d.percent < 0) return { T(L"Reading unavailable"), c.sub, c.off, c.off, St::Unknown };
        if (d.FullyCharged()) return { T(L"Fully charged"), c.good, c.goodF, value, St::Full };
        if (d.charging) return { T(L"Charging"), c.sky, c.skyF, value, St::Charging };
        if (const auto* warning = d.BatteryWarning()) return { T(warning), c.bad, c.badF, c.bad, St::Low };
        if (d.PowerPending()) return { T(L"Power status unknown"), c.sub, c.goodF, value, St::Ok };
        if (d.percent <= 20) return { T(L"Low battery"), c.bad, c.badF, c.bad, St::Low };
        return { T(L"Connected"), c.good, d.percent <= 35 ? c.warnF : c.goodF, value, St::Ok };
    }
    std::wstring Stats(const Device& device, const Sums& s) const {
        const DeviceStatus& d = device.sample;
        if (s.drain.hasData)
            return TF(L"Drain: {rate} · Remaining: ~{hrs} h", { { L"rate", s.drain.rateLabel }, { L"hrs", std::to_wstring((int)std::round(s.drain.hoursRemaining)) } });
        if (!Current(d) && !device.age.empty()) return device.age;
        if (!Current(d) || d.PowerPending()) return T(L"Reading unavailable");
        if (d.FullyCharged()) return T(L"Fully charged");
        if (d.charging) return T(L"Currently charging · Runtime estimate paused");
        return TF(L"Drain: {reason}", { { L"reason", s.drain.statusReason } });
    }
    // Beside the name: why there is no level, or how it is connected.
    static std::wstring About(const Device& device) { return device.reason.empty() ? Via(device.sample) : device.reason; }
    static std::wstring Via(const DeviceStatus& d) { return d.via.empty() || d.via == L"demo" ? std::wstring() : std::wstring(T(d.via)); }

    float Plate(Canvas& c, float x, float y, float w, float h, float r = 0) {
        if (!r) r = pixel() ? 16.0f : 14.0f;
        c.Card(x, y, w, h, r, t(), t().panel);
        return h;
    }
    void Level(Canvas& c, float x, float y, float w, float h, int percent, Col fill) {
        c.Box(x, y, w, h, h / 2, t().track);
        if (percent > 0) c.Box(x, y, std::max(h, w * std::min(100, percent) / 100), h, h / 2, fill);
    }
    void Big(Canvas& c, const std::wstring& v, float x, float base, float size, Col ink, kui::Align a) {
        // The number and a small %, on one baseline.
        const float u = size * 0.375f, uw = v == L"\u2013" ? 0 : c.Width(L" %", u, 600), w = c.Width(v, size, 700, kui::Display) * 0.98f;
        const float left = a == kui::Right ? x - w - uw : x;
        c.Edged(v, left, base, size, 700, ink, 0, 0, kui::Left, -0.02f * size);
        if (uw > 0) c.Edged(L"%", left + w + c.Width(L" ", u, 600), base, u, 600, t().sub, 0, 0);
    }

    // ---- pages ----
    void Overview(Canvas& c, float y) {
        if (g_devices.empty()) { Empty(c, y, "device", T(L"No devices connected or previously detected."), T(L"Turn a wireless device on, or plug its receiver in.")); return; }
        const float area = H - y - 24, gap = 14;
        const int cols = std::max(2, (int)((W - 48 + gap) / (290 + gap)));
        const float cw = (W - 48 - gap * (cols - 1)) / cols, ch = std::max(230.0f, std::min(300.0f, (area - gap) / 2));
        const int rows = ((int)g_devices.size() + cols - 1) / cols;
        tall_ = rows * (ch + gap) - gap;
        scroll_ = std::max(0.0f, std::min(scroll_, tall_ - area));
        // Whole rows move, so the scenes need no clipping of their own.
        const float at = pixel() ? std::round(scroll_ / (ch + gap)) * (ch + gap) : scroll_;
        c.Clip(0, y - 4, W, H - y + 4);
        for (size_t i = 0; i < g_devices.size(); ++i) {
            const float x = 24 + (float)(i % (size_t)cols) * (cw + gap), top = y + (float)(i / (size_t)cols) * (ch + gap) - at;
            if (top + ch <= y || top >= H || (pixel() && (top < y - 1 || top + ch > H + 1))) continue;
            const Device& device = g_devices[i];
            const DeviceStatus& d = device.sample;
            const int level = device.displayedPercent;
            const State s = Of(device);
            const std::wstring via = About(device), stats = Stats(device, sums_[i]);
            const int id = ID_CARD + (int)i;
            const char* icon = strip_view::DeviceIcon(d);
            if (pixel()) {
                gear::Cfg g;
                g.id = icon, g.v = (float)std::max(0, level), g.st = s.st, g.w = cw, g.h = ch, g.c = 6, g.r = 20, g.pad = 16, g.titleSize = 18, g.subSize = 12;
                g.fs = 48, g.vx = 16, g.vy = 114, g.noteRight = 16, g.top = 0.6f, g.title = d.name, g.sub = via.empty() ? s.text : via + L" · " + s.text;
                if (level < 0) g.ownValue = true, g.value = d.connected ? L"?" : L"\u2013";
                if (sums_[i].drain.hasData)
                    g.note = TF(L"{time} left", { { L"time", L"~" + std::to_wstring((int)std::round(sums_[i].drain.hoursRemaining)) + L" h" } });
                g.seed = (int)d.name.size() + std::max(0, level);
                Scene(c, 100 + (int)i, x, top, 1, g);
            } else {
                Plate(c, x, top, cw, ch);
                if (hover == id) c.Box(x, top, cw, ch, 14, kui::Fade(t().fg, 0.04f));
                c.Icon(icon, x + 16, top + 16, 20, t().fg);
                c.Text(d.name, x + 45, top + 16, cw - 61, 20, 14, 700, t().fg);
                c.Text(via, x + 16, top + 46, cw / 2, 18, 12, 400, t().sub);
                c.Text(s.text, x + cw - 16, top + 46, 0, 18, 12, 700, s.ink, kui::Right);
                Big(c, level >= 0 ? std::to_wstring(level) : L"\u2013", x + 16, top + ch - 66, 40, s.value, kui::Left);
                Level(c, x + 16, top + ch - 50, cw - 32, 6, level, s.fill);
                c.Text(stats, x + 16, top + ch - 34, cw - 32, 18, 12, 400, t().sub);
            }
            FocusRing(c, id, x, top, cw, ch, pixel() ? 20.0f : 14.0f);
            Hot(id, x, std::max(y, top), cw, std::min(ch, H - top), d.name + L", " + Percent(level) + L", " + s.text + L", " + stats);
        }
        c.Unclip();
        if (tall_ > area + 1) {
            const float bar = std::max(24.0f, area * area / tall_);
            c.Box(W - 12, y + (area - bar) * at / (tall_ - area), 4, bar, 2, t().track);
        }
    }

    void Empty(Canvas& c, float y, const char* icon, const std::wstring& head, const std::wstring& say) {
        const float art = pixel() ? 240.0f : 44.0f, all = art + 16 + 22 + 14 + 18, top = y + std::max(0.0f, (H - 24 - y - all) / 2);
        if (pixel()) {
            gear::Cfg g;
            g.scene = gear::Scene::Radar, g.id = "mouse", g.w = g.h = 240, g.c = 6, g.r = 24, g.noValue = g.live = true;
            Scene(c, 90, W / 2 - 120, top, 1, g);
        } else c.Icon(icon, W / 2 - 22, top, 44, t().sub);
        c.Text(head, 24, top + art + 16, W - 48, 22, pixel() ? 18.0f : 16.0f, pixel() ? 800 : 700, t().fg, kui::Center);
        c.Text(say, 24, top + art + 52, W - 48, 18, 13, 400, t().sub, kui::Center);
        Hot(900, 24, top + art + 16, W - 48, 54, head + L" " + say, kwin::Role::Text);
    }

    // A titled panel whose lines are given; measured first, then drawn. Returns its height.
    struct Row { std::wstring text; float size; int weight; Col ink; float line; };
    float Panel(Canvas& c, float x, float y, float w, const std::wstring& head, const std::vector<Row>& rows, float extra = 0) {
        float h = 14 + 18;
        for (const Row& r : rows) h += 6 + c.Para(r.text, 0, 0, w - 32, r.size, r.line, r.weight, 0);
        h += extra + 14;
        Plate(c, x, y, w, h);
        c.Text(head, x + 16, y + 14, w - 32, 18, 13, 700, t().sub);
        float at = y + 32;
        std::wstring say = head;
        for (const Row& r : rows) at += 6 + c.Para(r.text, x + 16, at + 6, w - 32, r.size, r.line, r.weight, r.ink), say += L". " + r.text;
        Hot(910 + texts_++, x, y, w, h, say, kwin::Role::Text);
        return h;
    }

    void Outcome(Canvas& c, float x, float y, float h, bool done) {
        if (!done) { c.Text(T(L"Interrupted"), x, y, 0, h, 13, 600, t().warn); return; }
        if (pixel()) gear::Sprite(c, "check", x, y + h / 2 - 6, 13, { { 'a', t().good } });
        else c.Icon("check", x, y + h / 2 - 6.5f, 13, t().good, 3);
        c.Text(T(L"Completed"), x + 18, y, 0, h, 13, 600, t().good);
    }

    void Details(Canvas& c, float y) {
        if (g_selected >= (int)g_devices.size()) {
            Empty(c, y, "device", T(L"No device selected."), T(L"Turn a wireless device on, or plug its receiver in."));
            return;
        }
        const Device& device = g_devices[(size_t)g_selected];
        const DeviceStatus& d = device.sample;
        const int level = device.displayedPercent;
        const Sums& sum = sums_[(size_t)g_selected];
        const State s = Of(device);
        const char* icon = strip_view::DeviceIcon(d);
        const std::wstring via = Via(d);
        std::wstring sub = via.empty() || d.percent < 0 ? s.text : via + L"  •  " + s.text;
        if (d.percent < 0)
            for (const std::wstring* more : { &device.reason, &device.age })
                if (!more->empty()) sub += L"  •  " + *more;
        const bool several = g_devices.size() > 1;
        if (pixel()) {
            gear::Cfg g;
            g.id = icon, g.v = (float)std::max(0, level), g.st = s.st, g.w = W - 48, g.h = 88, g.c = 4, g.r = 16, g.pad = 18, g.titleSize = 22, g.fs = 44;
            g.vx = W - 48 - 272, g.vy = 58, g.top = 0.15f, g.title = d.name, g.sub = sub, g.seed = (int)d.name.size() + std::max(0, level);
            g.sx = 95, g.x0 = 64, g.live = true, g.quiet = 260;
            if (level < 0) g.ownValue = true, g.value = d.connected ? L"?" : L"\u2013";
            const float by = y;
            Scene(c, 50, 24, y, 1, g, [this, by, several](Canvas& cv) { if (several) Arrows(cv, by); });
            if (several) Hot(ID_PREV, W - 24 - 112, y + 24, 40, 40, T(L"Previous device")), Hot(ID_NEXT, W - 24 - 60, y + 24, 40, 40, T(L"Next device"));
        } else {
            Plate(c, 24, y, W - 48, 88);
            c.Icon(icon, 42, y + 27, 34, t().fg);
            c.Text(d.name, 90, y + 22, W - 400, 26, 20, 700, t().fg);
            c.Text(sub, 90, y + 48, W - 400, 18, 13, 400, t().sub);
            Big(c, level >= 0 ? std::to_wstring(level) : L"\u2013", W - 42, y + 60, 44, s.value, kui::Right);
            if (several) Arrows(c, y), Hot(ID_PREV, W - 252, y + 26, 36, 36, T(L"Previous device")), Hot(ID_NEXT, W - 202, y + 26, 36, 36, T(L"Next device"));
        }
        Hot(901, 24, y, W - 320, 88, d.name + L", " + KindName(d, icon) + L", " + Percent(level) + L", " + sub, kwin::Role::Text);
        y += 88 + 14;
        const float cw = (W - 48 - 14) / 2, lx = 24, rx = 24 + cw + 14;
        float ly = y, ry = y;

        // Left: drain, runtime and health, parts.
        const std::wstring reason = sum.drain.statusReason.empty() ? std::wstring(T(L"Insufficient reliable history.")) : sum.drain.statusReason;
        std::vector<Row> rows{ { sum.drain.hasData ? sum.drain.rateLabel : reason, 20, 700, t().sky, 26 } };
        if (sum.drain.hasData) rows.push_back({ sum.drain.summaryMessage, 13, 400, t().fg, 18 });
        ly += Panel(c, lx, ly, cw, T(L"Battery Drain Rate"), rows) + 14;
        const auto health = battery_intelligence::GetBatteryHealth(d.key, d);
        std::wstring ht = TF(L"Battery Health: {status}", { { L"status", health.displayText } });
        if (health.supported && health.designCapacityMwh > 0)
            ht += L" " + TF(L"({full}/{design} mWh)", { { L"full", std::to_wstring(health.fullChargeCapacityMwh) }, { L"design", std::to_wstring(health.designCapacityMwh) } });
        rows = { { full_.hasEstimate ? full_.displayLabel : TF(L"Estimated full-charge runtime: {runtime}", { { L"runtime", T(L"Collecting data") } }), 13, 600, t().fg, 18 } };
        if (full_.hasEstimate) rows.push_back({ full_.recentLabel + L"  •  " + full_.averageLabel, 12, 400, t().sub, 18 });
        rows.push_back({ ht, 13, 600, health.supported ? t().good : t().sub, 18 });
        rows.push_back({ T(L"* Health tracking applies only when hardware reports valid capacity data."), 12, 400, t().sub, 18 });
        ly += Panel(c, lx, ly, cw, T(L"Full-Charge Runtime & Battery Health"), rows) + 14;
        if (!d.batteries.empty()) Parts(c, lx, ly, cw, d);

        // Right: the week and the last charges.
        const float chart = 108;
        const std::wstring trend = T(L"Battery History Trend (Last 7 Days)");
        Plate(c, rx, ry, cw, 14 + 18 + 6 + chart + 6 + 18 + 14);
        c.Text(trend, rx + 16, ry + 14, cw - 32, 18, 13, 700, t().sub);
        Week(c, rx + 16, ry + 38, cw - 32, chart, icon, device, sum, s.st);
        c.Text(T(L"7 days ago"), rx + 16, ry + 38 + chart + 6, 0, 18, 12, 400, t().sub);
        c.Text(T(L"Now"), rx + cw - 16, ry + 38 + chart + 6, 0, 18, 12, 400, t().sub, kui::Right);
        ry += 184 + 14;
        auto list = battery_intelligence::GetChargingHistory(d.key);
        const size_t most = std::max<size_t>(1, (size_t)std::max(1.0f, std::min(8.0f, (H - 24 - ry - 74) / 23)));
        const size_t n = std::min(list.size(), most);
        Plate(c, rx, ry, cw, list.empty() ? 74 : 14 + 18 + 6 + 18 + n * 23 + 14);
        c.Text(T(L"Recent Charging Sessions"), rx + 16, ry + 14, cw - 32, 18, 13, 700, t().sub);
        if (list.empty()) {
            const std::wstring no = T(L"No charging sessions recorded yet.");
            c.Text(no, rx + 16, ry + 40, cw - 32, 18, 13, 400, t().sub);
            Hot(902, rx, ry, cw, 74, no, kwin::Role::Text);
            return;
        }
        const float at[] = { rx + 16, rx + 90, rx + cw - 16 - 174, rx + cw - 16 - 100 };
        const wchar_t* heads[] = { T(L"Date"), T(L"Start → End"), T(L"Duration"), T(L"Status") };
        for (int i = 0; i < 4; ++i) c.Text(heads[i], at[i], ry + 38, 110, 18, 12, 400, t().sub);
        for (size_t i = 0; i < n; ++i) {
            const auto& q = list[i];
            const float top = ry + 61 + i * 23;
            const std::wstring day = When(q.startTime, L"%b %d"), range = std::to_wstring(q.startPercent) + L"% → " + std::to_wstring(q.endPercent) + L"%";
            c.Text(day, at[0], top, 70, 18, 13, 400, t().fg);
            c.Text(range, at[1], top, 130, 18, 13, 600, t().fg);
            c.Text(TF(L"{minutes} min", { { L"minutes", std::to_wstring(q.durationMinutes) } }), at[2], top, 70, 18, 13, 400, t().fg);
            Outcome(c, at[3], top, 18, q.completed);
            Hot(920 + (int)i, rx, top, cw, 18, day + L", " + range + L", " + (q.completed ? T(L"Completed") : T(L"Interrupted")), kwin::Role::Text);
        }
    }
    void Arrows(Canvas& c, float y) {
        const float s = pixel() ? 40.0f : 36.0f, top = y + 44 - s / 2, x[] = { pixel() ? W - 136 : W - 252, pixel() ? W - 84 : W - 202 };
        for (int i = 0; i < 2; ++i) {
            const Col back = pixel() ? t().pri : t().btn, ink = pixel() ? t().priFg : t().fg;
            c.Box(x[i], top, s, s, pixel() ? 20.0f : 10.0f, back);
            if (hover == ID_PREV + i) c.Box(x[i], top, s, s, pixel() ? 20.0f : 10.0f, kui::Fade(ink, 0.10f));
            c.Icon(i ? "next" : "back", x[i] + s / 2 - 9, top + s / 2 - 9, 18, ink, pixel() ? 2.6f : 2.0f);
            FocusRing(c, ID_PREV + i, x[i], top, s, s, pixel() ? 20.0f : 10.0f);
        }
    }
    void Week(Canvas& c, float x, float y, float w, float h, const char* icon, const Device& device, const Sums& s, gear::St st) {
        if (pixel()) {
            gear::Cfg g;
            g.scene = gear::Scene::Chart, g.id = icon, g.st = st == gear::St::Low ? st : gear::St::Ok, g.w = w, g.h = h, g.c = 4, g.r = 10;
            g.v = (float)std::max(0, device.displayedPercent), g.noValue = true, g.hist = s.levels, g.seed = (int)device.sample.name.size();
            Scene(c, 51, x, y, 1, g);
            return;
        }
        c.Box(x, y, w, h, 8, t().well);
        for (float part : { 0.0f, 0.5f, 1.0f }) c.Box(x, y + 4 + part * (h - 8), w, 1, 0, t().line);
        const auto& v = s.levels;
        if (v.size() < 2) { c.Text(T(L"No readings in this period"), x, y, w, h, 13, 600, t().sub, kui::Center); return; }
        std::vector<POINTFLOAT> line;
        for (size_t i = 0; i < v.size(); ++i) line.push_back({ x + (w - 12) * i / (v.size() - 1), y + 4 + (100 - v[i]) / 100 * (h - 8) });
        std::vector<POINTFLOAT> area = line;
        area.push_back({ line.back().x, y + h - 4 }), area.push_back({ line.front().x, y + h - 4 });
        c.Poly(area, kui::Fade(t().skyF, 0.16f));
        c.Polyline(line, 2, t().skyF);
        c.Disc(line.back().x, line.back().y, 4, t().skyF);
    }
    void Parts(Canvas& c, float x, float y, float w, const DeviceStatus& d) {
        const size_t n = std::min<size_t>(d.batteries.size(), 4);
        const float h = pixel() ? 72.0f : 77.0f, gap = 8, pw = (w - 32 - gap * (std::max<size_t>(n, 3) - 1)) / std::max<size_t>(n, 3);
        Plate(c, x, y, w, 14 + 18 + 6 + h + 14);
        c.Text(T(L"Independent Battery Components"), x + 16, y + 14, w - 32, 18, 13, 700, t().sub);
        for (size_t i = 0; i < n; ++i) {
            const auto& b = d.batteries[i];
            const float px = x + 16 + i * (pw + gap), py = y + 38;
            const char* icon = b.name == L"Left" ? "budL" : b.name == L"Right" ? "budR" : b.name == L"Case" ? "budCase" : strip_view::DeviceIcon(d);
            const std::wstring name = T(b.name);
            const bool low = b.percent >= 0 && b.percent <= 20 && !b.charging;
            if (pixel()) {
                gear::Cfg g;
                g.id = icon, g.v = (float)std::max(0, b.percent), g.w = pw, g.h = 72, g.c = 4, g.r = 12, g.tag = name, g.fs = 22, g.seed = std::max(1, b.percent), g.sx = 23;
                g.st = b.percent < 0 ? gear::St::Unknown : b.charging ? gear::St::Charging : low ? gear::St::Low : gear::St::Ok;
                Scene(c, 60 + (int)i, px, py, 1, g);
            } else {
                c.Box(px, py, pw, h, 8, t().well);
                c.Text(name, px + 10, py + 10, pw - 40, 16, 12, 600, t().sub);
                c.Icon(icon, px + pw - 26, py + 10, 16, t().sub);
                Big(c, b.percent >= 0 ? std::to_wstring(b.percent) : L"\u2013", px + 10, py + 50, 20, low ? t().bad : t().fg, kui::Left);
                Level(c, px + 10, py + h - 15, pw - 20, 5, b.percent, b.charging ? t().skyF : low ? t().badF : t().goodF);
            }
            Hot(930 + (int)i, px, py, pw, h, name + L", " + Percent(b.percent) + (b.charging ? std::wstring(L", ") + T(L"Charging") : L""), kwin::Role::Text);
        }
    }

    void Heads(Canvas& c, float y, const std::vector<std::pair<float, std::wstring>>& cols) {
        for (const auto& [x, s] : cols) c.Text(s, x, y, 0, 18, 12, 700, t().sub);
    }
    float Title(Canvas& c, float y, const std::wstring& a, const std::wstring& b) {
        c.Text(a, 24, y, W - 48, 26, 20, 700, t().fg);
        c.Text(b, 24, y + 26, W - 48, 18, 13, 400, t().sub);
        Hot(903, 24, y, W - 48, 44, a + L". " + b, kwin::Role::Text);
        return 44 + 14;
    }
    void Mini(Canvas& c, const char* icon, float x, float y, float h, float size) {
        if (pixel()) gear::Sprite(c, (std::string("m_") + icon).c_str(), x, y + h / 2 - size / 2, size, { { 'a', t().fg }, { 'b', t().sub }, { 'k', t().sub }, { 'w', t().sub }, { 'g', t().badF } });
        else c.Icon(icon, x, y + h / 2 - size / 2, size, t().fg);
    }
    void Lane(Canvas& c, float x, float y, float w, float from, float to, Col fill, bool cells) {  // y: its middle
        if (!pixel()) {
            c.Box(x, y - 3, w, 6, 3, t().track);
            if (to > from) c.Box(x + w * from, y - 3, std::max(6.0f, w * (to - from)), 6, 3, fill);
            return;
        }
        for (float i = 0; i < w; i += 8) c.Box(x + i, y - 4, std::min(6.0f, w - i), 8, 0, t().track);
        if (to <= from) return;
        if (cells) for (float i = 0; i < w * to; i += 8) c.Box(x + i, y - 4, std::min(6.0f, w * to - i), 8, 0, fill);
        else c.Box(x + w * from, y - 4, w * (to - from), 8, 0, fill);
    }

    void Comparison(Canvas& c, float y) {
        y += Title(c, y, T(L"Battery Consumption Comparison"), T(L"Compare battery consumption across devices over comparable observation periods."));
        const std::wstring note = T(L"Notice: Comparisons are percentage-based (%/day). Devices with larger battery capacities may consume more energy (mWh) per percentage point.");
        const float nh = c.Para(note, 0, 0, W - 76, 12, 17, 400, 0) + 20;
        c.Box(24, y, W - 48, nh, pixel() ? 12.0f : 10.0f, t().skyBg);
        c.Para(note, 38, y + 10, W - 76, 12, 17, 400, t().fg);
        y += nh + 14;
        const float x0 = 40, right = W - 40, xk = x0 + 212, xl = xk + 102, xr = right - 292, xf = right - 120;
        Heads(c, y, { { x0, T(L"Device") }, { xk, T(L"Category") }, { xl, T(L"Share of a day's drain") }, { xr, T(L"Drain rate") }, { xf, T(L"Est. full runtime") } });
        y += 32;
        std::vector<DeviceStatus> samples;
        samples.reserve(g_devices.size());
        for (const auto& device : g_devices) samples.push_back(device.sample);
        auto list = battery_intelligence::CompareConsumption(samples, weeks_, (int64_t)std::time(nullptr));
        std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return (a.hasData ? a.percentPerDay : -1) > (b.hasData ? b.percentPerDay : -1); });
        double most = 0;
        for (const auto& e : list) if (e.hasData) most = std::max(most, e.percentPerDay);
        Rows(c, y, 50, 8, list.size(), [&](size_t i, float top) {
            const auto& e = list[i];
            const char* icon = "device";
            const wchar_t* kind = T(L"Device");
            for (const auto& d : samples) if (d.key == e.key) icon = strip_view::DeviceIcon(d), kind = KindName(d, icon);
            Mini(c, icon, x0, top, 50, pixel() ? 22.0f : 18.0f);
            c.Text(e.name, x0 + (pixel() ? 32 : 28), top, 200 - 32, 50, 13, 600, t().fg);
            c.Text(kind, xk, top, 90, 50, 13, 400, t().sub);
            // By the square root, so a mouse can still be seen beside a controller.
            Lane(c, xl, top + 25, xr - 12 - xl, 0, e.hasData && most > 0 ? 0.92f * (float)std::sqrt(e.percentPerDay / most) : 0, t().skyF, true);
            c.Text(e.rateText, xr, top, 164, 50, 13, 600, e.hasData ? t().sky : t().sub);
            c.Text(e.hasData ? e.runtimeText : L"\u2013", xf, top, 120, 50, 13, 600, e.hasData ? t().good : t().sub);
            return e.name + L", " + kind + L", " + e.rateText + L", " + e.runtimeText;
        });
    }

    template <class F> void Rows(Canvas& c, float y, float h, float gap, size_t n, F draw) {
        const float area = H - 24 - y;
        tall_ = n * (h + gap) - gap;
        scroll_ = std::max(0.0f, std::min(scroll_, tall_ - area));
        c.Clip(0, y, W, H - y);
        for (size_t i = 0; i < n; ++i) {
            const float top = y + i * (h + gap) - scroll_;
            if (top + h <= y || top >= H) continue;
            Plate(c, 24, top, W - 48, h, pixel() ? 12.0f : 10.0f);
            Hot(1000 + (int)i, 24, top, W - 48, h, draw(i, top), kwin::Role::Text);
        }
        c.Unclip();
        if (tall_ > area + 1) {
            const float bar = std::max(24.0f, area * area / tall_);
            c.Box(W - 12, y + (area - bar) * scroll_ / (tall_ - area), 4, bar, 2, t().track);
        }
    }

    void History(Canvas& c, float y) {
        const auto list = battery_intelligence::GetAllChargingHistory();
        if (list.empty()) { Empty(c, y, "bolt", T(L"No charging sessions recorded yet."), T(L"Plug in a device to record history.")); return; }
        y += Title(c, y, T(L"Charging Session History"), T(L"Locally recorded charging sessions across all wireless devices."));
        const float x0 = 40, right = W - 40, xd = x0 + 142, xl = xd + 162, xo = right - 110, xt = xo - 82, xr = xt - 162;
        Heads(c, y, { { x0, T(L"Date and time") }, { xd, T(L"Device") }, { xl, T(L"From and to") }, { xt, T(L"Duration") }, { xo, T(L"Outcome") } });
        y += 32;
        Rows(c, y, 46, 6, std::min<size_t>(list.size(), 100), [&](size_t i, float top) {
            const auto& s = list[i];
            const std::wstring when = When(s.startTime, L"%Y-%m-%d %H:%M");
            const std::wstring levels = std::to_wstring(s.startPercent) + L"% → " + std::to_wstring(s.endPercent) + L"% (+" + std::to_wstring(s.endPercent - s.startPercent) + L"%)";
            const std::wstring mins = TF(L"{minutes} min", { { L"minutes", std::to_wstring(s.durationMinutes) } });
            c.Text(when, x0, top, 130, 46, 13, 400, t().sub);
            c.Text(s.deviceName, xd, top, 150, 46, 13, 600, t().fg);
            Lane(c, xl, top + 23, xr - 12 - xl, s.startPercent / 100.0f, s.endPercent / 100.0f, s.completed ? t().goodF : t().warnF, false);
            c.Text(levels, xr, top, 150, 46, 13, 400, t().fg);
            c.Text(mins, xt, top, 72, 46, 13, 400, t().fg);
            Outcome(c, xo, top, 46, s.completed);
            return when + L", " + s.deviceName + L", " + levels + L", " + mins + L", " + (s.completed ? T(L"Completed") : T(L"Interrupted"));
        });
    }

    void Paint(Canvas& c) override {
        Work();
        texts_ = 0, tall_ = 0;
        float x = 24, y = y0 + 4;
        const wchar_t* tabs[] = { T(L"Overview"), T(L"Device Details"), T(L"Battery Comparison"), T(L"Charging History") };
        for (int i = 0; i < 4; ++i) x += Tab(c, ID_TAB + i, x, y, tabs[i], g_tab == i) + 6;
        y += 36 + 14;
        switch (g_tab) {
            case 1: Details(c, y); break;
            case 2: Comparison(c, y); break;
            case 3: History(c, y); break;
            default: Overview(c, y);
        }
    }
    void Click(int id) override {
        const int n = (int)g_devices.size();
        if (id >= ID_TAB && id < ID_TAB + 4) Go(id - ID_TAB);
        else if (n && (id == ID_PREV || id == ID_NEXT)) g_selected = (g_selected + (id == ID_NEXT ? 1 : n - 1)) % n, Repaint();
        else if (id >= ID_CARD && id < ID_CARD + n) g_selected = id - ID_CARD, Go(1);
    }
    bool Key(WPARAM vk) override {
        if (vk == VK_PRIOR || vk == VK_NEXT) { Wheel(vk == VK_NEXT ? 300.0f : -300.0f); return true; }
        if (GetKeyState(VK_CONTROL) < 0 && vk == VK_TAB) { Go((g_tab + (GetKeyState(VK_SHIFT) < 0 ? 3 : 1)) % 4); return true; }
        if (focus >= ID_TAB && focus < ID_TAB + 4 && (vk == VK_LEFT || vk == VK_RIGHT)) {
            const int to = (g_tab + (vk == VK_RIGHT ? 1 : 3)) % 4;
            Go(to), Focus(ID_TAB + to);
            return true;
        }
        return false;
    }
    void Wheel(float by) override {
        if (tall_ <= 0) return;
        scroll_ = std::max(0.0f, scroll_ + (pixel() && g_tab == 0 ? by * 5 : by));
        Repaint();
    }
    void Closed() override {
        g_dash = nullptr;
        kui::Trim();
        delete this;
    }
    int texts_ = 0;
};

}  // namespace

void Show(HWND) {
    if (g_dash) {
        if (IsIconic(g_dash->wnd)) ShowWindow(g_dash->wnd, SW_RESTORE);
        SetForegroundWindow(g_dash->wnd);
        g_dash->Repaint();
        return;
    }
    g_dash = new Dash;
    if (!g_dash->Start(nullptr)) delete g_dash, g_dash = nullptr;
}

void Close() { if (g_dash) DestroyWindow(g_dash->wnd); }

bool IsOpen() { return g_dash != nullptr; }

void Restyle() { if (g_dash) g_dash->Restyle(); }

void UpdateDevices(std::vector<Device> devices, const battery_history::Store& store) {
    const std::wstring was = g_selected < (int)g_devices.size() ? g_devices[(size_t)g_selected].sample.key : L"";
    g_devices = std::move(devices);
    g_store = store;
    g_selected = 0;
    for (size_t i = 0; i < g_devices.size(); ++i)
        if (g_devices[i].sample.key == was) g_selected = (int)i;  // the same device, wherever it is in the list now
    if (g_dash) g_dash->Fresh();
}

void SelectDevice(const std::wstring& key) {
    for (size_t i = 0; i < g_devices.size(); ++i)
        if (g_devices[i].sample.key == key) {
            g_selected = (int)i, g_tab = 1;
            if (g_dash) g_dash->Repaint();
            break;
        }
}

}  // namespace dashboard
