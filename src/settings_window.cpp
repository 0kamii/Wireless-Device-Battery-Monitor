#include "settings_window.h"

#include <algorithm>
#include <cmath>

#include "i18n.h"
#include "krispy_menu.h"
#include "memory_trim.h"

namespace settings_window {

const wchar_t* const kGone = L"?gone";
const wchar_t* const kUnread = L"?unread";

namespace {

using kui::Canvas;
using kui::Fade;

constexpr float kWide = 960, kTall = 660;
constexpr float kNav = 220, kEdge = 24, kGap = 20, kList = 224;  // kNav: where a page starts
constexpr float kPadX = 14, kLine = 40, kCtl = 32;               // of a row; kCtl: a button's or list's height
enum : int { ID_NAV = 1, ID_REFRESH = 20, ID_GONE, ID_UNREAD, ID_NAME = 30, ID_DEVICE = 100, ID_ROW = 1000, ID_TEXT = 5000 };

Source g_source;
int g_page = kDevices;       // kept while the app runs
std::wstring g_view;         // the Devices page: a device's key, kGone or kUnread

const wchar_t* PageName(int page) {
    switch (page) {
        case kDevices: return T(L"Devices");
        case kLook: return T(L"Look");
        case kPosition: return T(L"Position");
        case kAlerts: return T(L"Alerts and history");
        case kOverlay: return T(L"Game overlay");
        case kSound: return T(L"Sound and shortcuts");
        case kGeneral: return T(L"General");
        default: return T(L"Help and updates");
    }
}
constexpr const char* kIcons[] = { "mouse", "look", "bar", "bell", "gamepad", "mic", "sliders", "help" };
static_assert(sizeof(kIcons) / sizeof(kIcons[0]) == kPages, "one icon per page");

class View;
View* g_view_ = nullptr;

class View : public kwin::Window {
public:
    bool Start() {
        gear::Cfg town;
        town.scene = gear::Scene::Town, town.x0 = 4, town.townX = 62;
        Banner(town);
        MinSize(780, 480);
        if (!Open(nullptr, T(L"BatteryHub settings"), kWide, kTall, true)) return false;
        name_ = Edit(ID_NAME, L"", 64);
        Load();
        return true;
    }
    void Go(int page, const std::wstring& device) {
        if (page >= 0 && page != g_page) g_page = page, main_.at = 0;
        if (!device.empty() && device != g_view) g_view = device, main_.at = 0;
        Load();
        show_ = true;
    }
    // What the page shows, from main.cpp. Keeps the text being typed.
    void Load() {
        devices_ = g_source.devices();
        counts_ = g_source.counts();
        if (g_page == kDevices) {
            bool there = (g_view == kGone && counts_.first) || g_view == kUnread;
            for (const Device& d : devices_) there |= d.key == g_view;
            if (!there) g_view = devices_.empty() ? L"" : devices_.front().key, main_.at = 0;
        }
        content_ = g_page == kDevices && g_view.empty() ? Content{} : g_source.content(g_page, g_view);
        const std::wstring now = T(L"BatteryHub settings");
        if (title != now) Title(now);
        Every(g_page == kHelp ? 1000 : 0);  // an update check goes on by itself
        Repaint();
    }

protected:
    struct Pane { float x = 0, y = 0, w = 0, h = 0, at = 0, all = 0; };
    struct Fit { float text = 0, ctl = 0, high = 0; bool below = false; };  // of a row: the label's width, the controls'

    std::vector<Device> devices_;
    std::pair<int, int> counts_;
    Content content_;
    Pane main_, list_;
    std::vector<Action> acts_;  // by id - ID_ROW, in the order painted
    HWND name_ = nullptr;
    std::wstring nameKey_, nameWas_;  // whose name the box holds, and what it was
    bool nameSeen_ = false, show_ = false, dead_ = false;
    int busy_ = 0, texts_ = 0;

    int Id(Action a) { acts_.push_back(std::move(a)); return ID_ROW + (int)acts_.size() - 1; }
    float Radius() const { return pixel() ? 14.0f : 12.0f; }
    int Bold() const { return pixel() ? 800 : 700; }

    float BtnWidth(const Canvas& c, const std::wstring& label) const { return c.Width(label, 13, Bold()) + 24; }
    float PickWidth(const Canvas& c, const Row& r, float w) const {
        return std::max(88.0f, std::min(std::max(c.Width(Chosen(r), 13, 700), c.Width(Chosen(r), 13, 600)) + 48, w * 0.55f));
    }
    static std::wstring Chosen(const Row& r) {
        if (!r.value.empty()) return r.value;
        for (const Option& o : r.options)
            if (o.on) return o.label;
        return L"\u2013";
    }

    Fit Measure(const Canvas& c, const Row& r, float w) const {
        Fit f;
        const float in = w - 2 * kPadX;
        float gap = 12;
        switch (r.kind) {
            case Row::Switch: f.ctl = pixel() ? 44.0f : 40.0f; break;
            case Row::Radio: f.ctl = pixel() ? 20.0f : 18.0f; break;
            case Row::Pick: f.ctl = PickWidth(c, r, in); break;
            case Row::Segments: for (const Option& o : r.options) f.ctl += c.Width(o.label, 13, 700) + 22; break;
            case Row::Colours: f.ctl = r.options.empty() ? 0 : BtnWidth(c, r.options.front().label) + 24 * (r.options.size() - 2) + 12 + 38; break;
            case Row::Name: f.ctl = 172; break;
            case Row::Plain: break;
        }
        if (!r.keys.empty()) f.ctl += c.Width(r.keys, 12, Bold()) + 16 + (f.ctl > 0 ? 12 : 0);
        for (const Push& b : r.buttons) f.ctl += BtnWidth(c, b.label) + (f.ctl > 0 ? 8 : 0);
        if (f.ctl <= 0) gap = 0;
        const float need = r.label.empty() ? 0 : std::min(c.Width(r.label, 14, 400), 130.0f);
        f.below = r.kind != Row::Switch && r.kind != Row::Radio && !r.label.empty() && f.ctl + gap + need > in;
        f.text = f.below ? in : in - f.ctl - gap;
        float text = r.label.empty() ? 0 : Label(const_cast<Canvas&>(c), r, 0, 0, f.text, false);
        f.high = std::max(kLine, text + 16);
        if (f.below) f.high = text + 16 + kCtl + 6;
        return f;
    }
    float Label(Canvas& c, const Row& r, float x, float y, float w, bool draw) const {
        float h = c.Para(r.label, x, y, w, 14, 18, 400, draw ? r.enabled ? t().fg : t().off : 0);
        if (!r.note.empty()) h += c.Para(r.note, x, y + h, w, 12, 16, 400, draw ? r.enabled ? t().sub : t().off : 0);
        return h;
    }

    void Small(Canvas& c, float x, float y, const Push& b) {
        Button(c, Id(b.run), x, y, b.label, b.look, b.enabled, BtnWidth(c, b.label), kCtl);
    }

    void PaintRow(Canvas& c, const Row& r, const Fit& f, float x, float y, float w) {
        const bool whole = r.kind == Row::Switch || r.kind == Row::Radio;  // a click anywhere on it
        int id = 0;
        if (whole) {
            id = Id(r.run);
            if (hover == id && r.enabled) c.Box(x + 4, y + 2, w - 8, f.high - 4, 8, Fade(t().fg, pressed == id ? 0.10f : 0.05f));
            FocusRing(c, id, x + 6, y + 5, w - 12, f.high - 10, 6);
            Hot(id, x, y, w, f.high, r.note.empty() ? r.label : r.label + L", " + r.note, r.kind == Row::Switch ? kwin::Role::Check : kwin::Role::Radio, r.enabled, r.on);
        }
        const float row = f.below ? f.high - kCtl - 6 : f.high, mid = y + (f.below ? f.high - 8 - kCtl / 2 : f.high / 2);
        float at = x + kPadX, right = x + w - kPadX;
        if (r.kind == Row::Radio) {
            kui::Radio(c, at, y + f.high / 2, r.on, style, t());
            at += f.ctl + 12;
        }
        if (!r.label.empty()) {
            const float h = Label(c, r, 0, 0, f.text, false);
            Label(c, r, at, y + (row - h) / 2, f.text, true);
            if (!whole) Hot(ID_TEXT + texts_++, at, y, f.text, row, r.note.empty() ? r.label : r.label + L", " + r.note, kwin::Role::Text);
        }
        // The controls, from the left of their part.
        float cx = f.below ? x + kPadX : right - f.ctl;
        const float top = mid - kCtl / 2;
        switch (r.kind) {
            case Row::Switch: {
                kui::Switch(c, right, mid, r.on ? 1.0f : 0.0f, style, t());
                const float sw = pixel() ? 44.0f : 40.0f;
                if (!r.enabled) c.Box(right - sw - 1, mid - 13, sw + 2, 26, pixel() ? 0.0f : 12.0f, Fade(t().panel, 0.6f));  // washed out
                if (!r.keys.empty()) Keycap(c, r.keys, cx, y, f.high);
                return;
            }
            case Row::Radio: return;
            case Row::Pick: {
                float dw = PickWidth(c, r, w - 2 * kPadX);
                const Row copy = r;
                const int did = Id(nullptr);
                acts_.back() = [this, copy, cx, top, dw] { Choose(copy, cx, top, dw); };
                Drop(c, did, cx, top, dw, Chosen(r), r.label, r.enabled, kCtl);
                cx += dw + 8;
                break;
            }
            case Row::Segments: {
                const float each = r.label.empty() ? (w - 12 - 2 * (r.options.size() - 1)) / r.options.size() : 0;
                if (r.label.empty()) cx = x + 6;
                for (const Option& o : r.options) {
                    const float sw = each > 0 ? each : c.Width(o.label, 13, 700) + 20;
                    const int sid = Id(o.run);
                    if (o.on) c.Box(cx, mid - 15, sw, 30, pixel() ? 15.0f : 8.0f, t().pri);
                    else if (hover == sid && r.enabled) c.Box(cx, mid - 15, sw, 30, pixel() ? 15.0f : 8.0f, Fade(t().fg, 0.08f));
                    c.Text(o.label, cx + 6, mid - 15, sw - 12, 30, 13, 700, !r.enabled ? t().off : o.on ? t().priFg : t().sub, kui::Center);
                    FocusRing(c, sid, cx + 2, mid - 13, sw - 4, 26, 6);
                    Hot(sid, cx, mid - 15, sw, 30, r.label.empty() ? o.label : r.label + L": " + o.label, kwin::Role::Radio, r.enabled, o.on);
                    cx += sw + 2;
                }
                return;
            }
            case Row::Colours: {
                for (size_t i = 0; i < r.options.size(); ++i) {
                    const Option& o = r.options[i];
                    if (!i || i + 1 == r.options.size()) {
                        const std::wstring label = i ? L"..." : o.label;
                        if (i) cx += 6;
                        const float bw = i ? 38 : BtnWidth(c, label);
                        const int bid = Id(o.run);
                        Button(c, bid, cx, top, label, o.on ? kwin::Look::Primary : kwin::Look::Plain, true, bw, kCtl);
                        cx += bw + (i ? 0 : 6);
                        continue;
                    }
                    const int sid = Id(o.run);
                    if (pixel()) c.Box(cx, mid - 9, 18, 18, 0, o.swatch);
                    else c.Disc(cx + 9, mid, 9, o.swatch);
                    if (o.on) c.Ring(cx - 3, mid - 12, 24, 24, pixel() ? 0.0f : 12.0f, 2, t().fg);
                    else if (hover == sid) c.Ring(cx - 3, mid - 12, 24, 24, pixel() ? 0.0f : 12.0f, 2, t().off);
                    FocusRing(c, sid, cx, mid - 9, 18, 18, 9);
                    Hot(sid, cx - 3, mid - 12, 24, 24, r.label + L": " + o.label, kwin::Role::Radio, true, o.on);
                    cx += 24;
                }
                return;
            }
            case Row::Name: {
                Field(c, cx, top, 172, kCtl, false, GetFocus() == name_);
                if (nameKey_ != g_view || (GetFocus() != name_ && nameWas_ != r.value)) {
                    nameKey_ = g_view, nameWas_ = r.value;
                    SetWindowTextW(name_, r.value.c_str());
                }
                // Windows draws the box itself, so it is only there while all of it can be seen.
                if (top >= main_.y && top + kCtl <= main_.y + main_.h) PlaceEdit(name_, cx + 10, top, 152, kCtl), nameSeen_ = true;
                else c.Text(TextOf(name_), cx + 10, top, 152, kCtl, 14, 600, t().fg);
                cx += 172 + 8;
                break;
            }
            case Row::Plain: break;
        }
        if (!r.keys.empty()) cx += Keycap(c, r.keys, cx, mid - 11, 22) + 12;
        for (const auto& b : r.buttons) {
            Small(c, cx, top, b);
            cx += BtnWidth(c, b.label) + 8;
        }
    }

    // Returns their height; `draw` false: only that.
    float PaintGroups(Canvas& c, const std::vector<Group>& groups, float x, float y, float w, bool draw = true) {
        const float from = y;
        for (const Group& g : groups) {
            if (y > from) y += 16;
            if (!g.title.empty()) {
                if (draw) c.Text(g.title, x, y, w, 18, 12, 700, t().sub);
                y += 26;
            }
            if (!g.rows.empty()) {
                std::vector<Fit> fits;
                float all = 0;
                for (const Row& r : g.rows) fits.push_back(Measure(c, r, w)), all += fits.back().high;
                if (draw && !pixel() && !dark) c.Box(x - 0.5f, y - 0.5f, w + 1, all + 1, Radius(), t().line);
                if (draw) c.Box(x, y, w, all, Radius(), t().panel);
                else y += all;
                for (size_t i = 0; draw && i < g.rows.size(); ++i) {
                    if (i) c.Box(x, y, w, 1, 0, t().line);
                    PaintRow(c, g.rows[i], fits[i], x, y, w);
                    y += fits[i].high;
                }
            }
            if (!g.note.empty()) y += 8 + c.Para(g.note, x + 2, y + 8, w - 4, 12, 16, 400, draw ? t().sub : 0);
        }
        return y - from;
    }

    void Limit(Pane& p) { p.at = std::max(0.0f, std::min(p.at, p.all - p.h)); }
    void Bar(Canvas& c, const Pane& p, float x) {
        if (p.all <= p.h + 0.5f) return;
        const float h = std::max(24.0f, p.h * p.h / p.all);
        c.Box(x, p.y + (p.h - h) * p.at / (p.all - p.h), 3, h, 1.5f, t().track);
    }

    void PaintNav(Canvas& c) {
        float y = y0 + 4;
        for (int i = 0; i < kPages; ++i, y += 38) {
            const int id = ID_NAV + i;
            const bool on = i == g_page;
            const float r = pixel() ? 10.0f : 8.0f;
            if (on) c.Box(12, y, 184, 36, r, t().sel);
            else if (hover == id) c.Box(12, y, 184, 36, r, Fade(t().fg, 0.08f));
            const kui::Col ink = on || hover == id ? t().fg : t().sub;
            c.Icon(kIcons[i], 22, y + 9, 18, ink);
            c.Text(PageName(i), 50, y, 140, 36, 13, 600, ink);
            FocusRing(c, id, 15, y + 3, 178, 30, 6);
            Hot(id, 12, y, 184, 36, PageName(i), kwin::Role::Tab, true, on);
        }
        const std::wstring note = T(L"Changes apply right away.");
        const float h = c.Para(note, 0, 0, 176, 12, 16, 400, 0);
        if (H - 16 - h > y + 8) c.Para(note, 22, H - 16 - h, 176, 12, 16, 400, t().sub);
    }

    void PaintList(Canvas& c, float x, float y, float h) {
        if (!pixel() && !dark) c.Box(x - 0.5f, y - 0.5f, kList + 1, h + 1, Radius(), t().line);
        c.Box(x, y, kList, h, Radius(), t().panel);
        const bool gone = counts_.first > 0;
        const float foot = 13 + 34 + (gone ? 34 : 0);
        list_.x = x + 6, list_.y = y + 6, list_.w = kList - 12, list_.h = h - 12 - foot, list_.all = devices_.size() * 34.0f;
        Limit(list_);
        const auto row = [&](int id, float ry, bool on) {
            if (on) c.Box(x + 6, ry, kList - 12, 34, 8, t().sel);
            else if (hover == id) c.Box(x + 6, ry, kList - 12, 34, 8, Fade(t().fg, 0.08f));
            FocusRing(c, id, x + 9, ry + 3, kList - 18, 28, 6);
        };
        c.Clip(x, list_.y, kList, list_.h);
        Within(list_.y, list_.y + list_.h);
        if (devices_.empty()) c.Text(T(L"Nothing connected"), x + 16, list_.y, kList - 32, 34, 13, 400, t().off);
        for (size_t i = 0; i < devices_.size(); ++i) {
            const Device& d = devices_[i];
            const float ry = list_.y + i * 34 - list_.at;
            const int id = ID_DEVICE + (int)i;
            const bool on = d.key == g_view;
            Hot(id, x + 6, ry, kList - 12, 34, d.name + L", " + d.level, kwin::Role::Row, true, on);
            if (ry + 34 <= list_.y || ry >= list_.y + list_.h) continue;
            row(id, ry, on);
            const kui::Col ink = d.low ? t().bad : d.faint ? t().off : t().fg;
            c.Icon(d.icon, x + 16, ry + 9, 16, ink);
            const float lw = c.Text(d.level, x + kList - 16, ry, 0, 34, 13, 700, ink, kui::Right);
            float end = x + kList - 16 - lw;
            if (d.charging) c.Bolt(end - 15, ry + 11, 12, t().sky), end -= 15;
            c.Text(d.name, x + 41, ry, end - 8 - x - 41, 34, 13, 600, d.faint ? t().sub : t().fg);
        }
        Within(0, 0);
        c.Unclip();
        Bar(c, list_, x + kList - 6);
        float fy = y + h - 6 - foot;
        c.Box(x + 16, fy + 6, kList - 32, 1, 0, t().line);
        fy += 13;
        const auto side = [&](int id, const std::wstring& label, bool on) {
            row(id, fy, on);
            c.Text(label, x + 16, fy, kList - 52, 34, 13, 400, t().fg);
            c.Icon("next", x + kList - 28, fy + 11, 12, t().sub, 2.4f);
            Hot(id, x + 6, fy, kList - 12, 34, label, kwin::Role::Row, true, on);
            fy += 34;
        };
        if (gone) side(ID_GONE, TF(L"Not connected ({count})", { { L"count", std::to_wstring(counts_.first) } }), g_view == kGone);
        side(ID_UNREAD, TF(L"No battery info ({count})", { { L"count", std::to_wstring(counts_.second) } }), g_view == kUnread);
    }

    void PaintHead(Canvas& c, const Device& d, float x, float y, float w) {
        const kui::Col ink = d.low ? t().bad : d.faint ? t().off : t().fg;
        c.Icon(d.icon, x, y + 9, 30, ink);
        const bool number = !d.level.empty() && d.level.back() == L'%';
        const std::wstring v = number ? d.level.substr(0, d.level.size() - 1) : d.level;
        float end = x + w;
        if (number) end -= c.Text(L"%", end, y + 9, 0, 34, 14, 700, t().sub, kui::Right) + 3;
        end -= c.Text(v, end, y, 0, 48, number ? 32.0f : 18.0f, 700, ink, kui::Right, kui::Display);
        if (d.charging) c.Bolt(end - 24, y + 14, 20, t().sky), end -= 24;
        c.Text(d.name, x + 42, d.about.empty() ? y + 12 : y, end - x - 54, 24, 18, 700, t().fg);
        c.Text(d.about, x + 42, y + 25, end - x - 54, 18, 13, 400, t().sub);
        Hot(ID_TEXT + texts_++, x, y, w, 48, d.name + L", " + d.level + L", " + d.about, kwin::Role::Text);
    }

    void Paint(Canvas& c) override {
        acts_.clear();
        texts_ = 0;
        nameSeen_ = false;
        const float right = W - kEdge, top = y0 + 46;
        c.Text(PageName(g_page), kNav, y0 + 4, right - kNav, 28, 20, 700, t().fg, kui::Left, kui::Display);
        PaintNav(c);
        main_.y = top, main_.h = H - top;
        main_.x = kNav, main_.w = right - kNav;
        if (g_page == kDevices) {
            PaintList(c, kNav, top, H - top - 20);
            main_.x += kList + kGap, main_.w -= kList + kGap;
        }
        const Device* dev = nullptr;
        for (const Device& d : devices_) if (g_page == kDevices && d.key == g_view) dev = &d;
        const float x = main_.x, w = main_.w, half = (w - kGap) / 2;
        if (g_page == kDevices && g_view.empty()) {
            const float mid = top + (H - top - 20) / 2;
            main_.all = 0;
            c.Icon("device", x + w / 2 - 22, mid - 90, 44, t().sub);
            c.Text(T(L"No devices with battery info found"), x, mid - 32, w, 22, 16, 700, t().fg, kui::Center);
            c.Text(T(L"Turn a wireless device on, or plug its receiver in."), x, mid - 4, w, 20, 14, 400, t().sub, kui::Center);
            const float bw = BtnWidth(c, T(L"Refresh now"));
            Button(c, ID_REFRESH, x + (w - bw) / 2, mid + 30, T(L"Refresh now"), kwin::Look::Plain, true, bw, kCtl);
        } else {
            const bool two = !content_.right.empty();
            const auto groups = [&](float y, bool draw) {
                if (!two) return PaintGroups(c, content_.left, x, y, w, draw);
                const float l = PaintGroups(c, content_.left, x, y, half, draw), r = PaintGroups(c, content_.right, x + half + kGap, y, half, draw);
                return std::max(l, r);
            };
            const float head = dev ? 48.0f + 16 : 0.0f;
            main_.all = head + groups(0, false) + 24;
            Limit(main_);
            c.Clip(x - 4, top, w + 8, H - top);
            Within(top, H);
            if (dev) PaintHead(c, *dev, x, top - main_.at, w);
            groups(top - main_.at + head, true);
            Within(0, 0);
            c.Unclip();
        }
        Bar(c, main_, W - 8);
        if (!nameSeen_ && name_ && IsWindowVisible(name_)) {
            if (GetFocus() == name_) SetFocus(wnd);
            ShowWindow(name_, SW_HIDE);
        }
    }

    void Wheel(float by) override {
        Pane& p = g_page == kDevices && mx >= list_.x && mx < kNav + kList ? list_ : main_;
        const float was = p.at;
        p.at += by;
        Limit(p);
        if (p.at != was) Repaint();
    }
    void Focused(int id) override {
        Pane* p = id >= ID_ROW ? &main_ : id >= ID_DEVICE ? &list_ : nullptr;
        float y = 0, h = 0;
        if (!p || !Place(id, y, h)) return;
        if (y - 12 < p->y) p->at -= p->y - y + 12;
        else if (y + h + 12 > p->y + p->h) p->at += y + h + 12 - p->y - p->h;
        Limit(*p);
        Repaint();
    }

    // The list of a Pick row, under (or above) its box.
    void Choose(const Row& r, float x, float y, float w) {
        for (std::vector<Option> options = r.options;;) {
            HMENU m = CreatePopupMenu();
            kmenu::Menu look;
            look.menu = m, look.style = style, look.dark = dark, look.rtl = i18n::Rtl();
            for (UINT i = 0; i < options.size(); ++i) {
                const Option& o = options[i];
                if (o.gap) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(m, MF_STRING | (o.on ? MF_CHECKED : 0) | (o.run ? 0 : MF_GRAYED), i + 1, o.label.c_str());
                if (o.on && !r.many) CheckMenuRadioItem(m, i + 1, i + 1, i + 1, MF_BYCOMMAND);
                if (o.swatch) look.decor[i + 1].swatch = o.swatch;
                if (o.picture) {
                    MENUITEMINFOW mi{ sizeof(mi) };
                    mi.fMask = MIIM_BITMAP, mi.hbmpItem = o.picture;
                    SetMenuItemInfoW(m, i + 1, FALSE, &mi);
                }
            }
            RECT box{ (LONG)((look.rtl ? W - x - w : x) * k), (LONG)((y - 4) * k), (LONG)((look.rtl ? W - x : x + w) * k), (LONG)((y + kCtl + 4) * k) };
            MapWindowPoints(wnd, nullptr, (POINT*)&box, 2);
            const POINT at{ look.rtl ? box.left : box.right, box.bottom };
            const UINT got = kmenu::Show(look, wnd, at, &box, false, true);
            DestroyMenu(m);
            if (!got || got > options.size() || dead_) return;
            if (options[got - 1].run) options[got - 1].run();
            if (!r.many || dead_) return;
            options[got - 1].on = !options[got - 1].on;
            Load();
            UpdateWindow(wnd);
        }
    }

    void SaveName() {
        if (!name_ || nameKey_.empty()) return;
        std::wstring now = TextOf(name_);
        const size_t a = now.find_first_not_of(L" \t"), b = now.find_last_not_of(L" \t");
        now = a == std::wstring::npos ? std::wstring() : now.substr(a, b - a + 1);
        if (now == nameWas_) return;
        if (now.empty()) { SetWindowTextW(name_, nameWas_.c_str()); return; }
        nameWas_ = now;
        g_source.rename(nameKey_, now);
        Load();
    }
    bool Key(WPARAM vk) override {
        if (name_ && GetFocus() == name_ && (vk == VK_RETURN || vk == VK_ESCAPE)) {
            if (vk == VK_ESCAPE) SetWindowTextW(name_, nameWas_.c_str());
            SaveName();
            SetFocus(wnd);
            return true;
        }
        if ((vk == VK_DOWN || vk == VK_UP) && GetFocus() == wnd) {
            const int dir = vk == VK_DOWN ? 1 : -1;
            if (focus >= ID_NAV && focus < ID_NAV + kPages) {
                const int to = focus - ID_NAV + dir;
                if (to >= 0 && to < kPages) Click(ID_NAV + to), Focus(ID_NAV + to);
                return true;
            }
            if (focus >= ID_DEVICE && focus < ID_ROW) {
                const int to = focus - ID_DEVICE + dir;
                if (to >= 0 && to < (int)devices_.size()) Click(ID_DEVICE + to), Focus(ID_DEVICE + to), Focused(ID_DEVICE + to);
                return true;
            }
            Wheel(dir * 60.0f);
            return true;
        }
        if ((vk == VK_NEXT || vk == VK_PRIOR) && GetFocus() == wnd) { Wheel((vk == VK_NEXT ? 1 : -1) * (main_.h - 40)); return true; }
        return false;
    }
    bool Message(UINT msg, WPARAM wp, LPARAM, LRESULT& result) override {
        if (msg == WM_APP + 2 && GetFocus() != name_) SaveName();  // the box lost the keyboard
        if (msg == WM_CLOSE) SaveName();
        if (msg == WM_ACTIVATE && LOWORD(wp) != WA_INACTIVE && show_ && !busy_) Load();  // changed elsewhere meanwhile
        return result = 0, false;
    }
    void Tick() override { if (!busy_) Load(); }

    void Run(const Action& action) {
        if (!action) return;
        const Action a = action;  // painting again replaces the list it is in
        ++busy_;
        a();
        --busy_;
        if (dead_) return;
        Load();
        Every(300);  // what another program answers (the tree, the overlay) is known a moment later
    }
    void Click(int id) override {
        if (id >= ID_NAV && id < ID_NAV + kPages) { Go(id - ID_NAV, L""); return; }
        if (id == ID_GONE || id == ID_UNREAD) { Go(kDevices, id == ID_GONE ? kGone : kUnread); return; }
        if (id == ID_REFRESH) Run(g_source.refresh);
        else if (id >= ID_ROW && id < ID_ROW + (int)acts_.size()) Run(acts_[(size_t)(id - ID_ROW)]);
        else if (id >= ID_DEVICE && id < ID_DEVICE + (int)devices_.size()) Go(kDevices, std::wstring(devices_[(size_t)(id - ID_DEVICE)].key));
        if (dead_ && !busy_) delete this;
    }
    void Closed() override {
        g_view_ = nullptr;
        if (busy_) kmenu::Close();  // its open list goes with it
        kui::Trim();
        memory_trim::Soon();
        if (busy_) dead_ = true;  // Click deletes it, once what it started is done
        else delete this;
    }
};

}  // namespace

void SetSource(Source source) { g_source = std::move(source); }

void Show(int page, const std::wstring& device) {
    if (!g_view_) {
        View* v = new View;
        if (page >= 0) g_page = page;
        if (!device.empty()) g_view = device;
        g_view_ = v;
        if (!v->Start()) { g_view_ = nullptr; delete v; return; }
    }
    g_view_->Go(page, device);
    const HWND w = g_view_->wnd;
    ShowWindow(w, IsIconic(w) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(w);
}

void Refresh() { if (g_view_ && !IsIconic(g_view_->wnd)) g_view_->Load(); }
void Restyle() { if (g_view_) g_view_->Restyle(), g_view_->Load(); }
void Close() { if (g_view_) g_view_->Close(); }
HWND Handle() { return g_view_ ? g_view_->wnd : nullptr; }

}  // namespace settings_window
