#include "shortcuts_dialog.h"

#include <algorithm>
#include <string>

#include "audio_mute.h"
#include "i18n.h"
#include "krispy_menu.h"
#include "krispy_win.h"

namespace shortcuts_dialog {
namespace {

using hotkeys::Action;
using hotkeys::Binding;
using hotkeys::Combo;

constexpr int kProbeHotkeyId = 0xBFFE;
constexpr float kRow = 36, kFound = 32;
constexpr int kRows = 4, kFoundRows = 4;  // shown at once
enum : int { ID_ACTION = 1, ID_DEVICE, ID_KEYS, ID_ADD, ID_UPDATE, ID_REMOVE, ID_SAVE, ID_CANCEL, ID_SEARCH, ID_ROW = 1000, ID_TICK = 2000 };
enum class Level { Neutral, Good, Warn, Bad };
constexpr Action kActions[] = { Action::MicMute, Action::Deafen, Action::MuteDevice, Action::DefaultDevice, Action::SwitchOutput, Action::SwitchInput,
                               Action::AppVolumes };

const wchar_t* ActionText(Action a) {
    switch (a) {
        case Action::MicMute: return T(L"Mute the default microphone");
        case Action::Deafen: return T(L"Mute the default speakers or headset (deafen)");
        case Action::MuteDevice: return T(L"Mute a device");
        case Action::SwitchOutput: return T(L"Switch output device");
        case Action::SwitchInput: return T(L"Switch input device");
        case Action::AppVolumes: return T(L"Open app volumes");
        default: return T(L"Make a device the default");
    }
}

std::wstring DeviceLabel(const audio_mute::Device& d) {
    return d.name + L" (" + (d.capture ? T(L"microphone") : T(L"speakers or headset")) + L")";
}

// Keys without Ctrl, Alt or Win would take over normal typing: such presses get Ctrl+Alt added.
Combo Safe(Combo c) {
    if (c.vk && !(c.mods & (hotkeys::kCtrl | hotkeys::kAlt | hotkeys::kWin))) c.mods |= hotkeys::kCtrl | hotkeys::kAlt;
    return c;
}

class Dialog : public kwin::Window {
public:
    std::vector<Binding> list;

    bool Start(HWND owner) {
        devices_ = audio_mute::ListDevices();
        gear::Cfg g;
        g.id = "keyboard", g.v = 55, g.noValue = true, g.live = true, g.sx = 160;
        Banner(g);
        if (!Open(owner, T(L"Keyboard shortcuts"), 800, 40)) return false;
        search_ = Edit(ID_SEARCH, L"", 127, T(L"Keys or words, e.g. Ctrl+Alt+M, Win+Shift, screenshot"));
        Probe();
        if (!list.empty()) Load(0);
        else Judge();
        Find();
        Size();
        SetFocus(wnd);
        return Modal() == 1;
    }

private:
    std::vector<audio_mute::Device> devices_;
    std::vector<bool> taken_;  // list row -> its keys belong to someone else
    std::vector<const hotkeys::KnownShortcut*> found_;
    Binding now_;              // what the editor holds
    int sel_ = -1;
    float scroll_ = 0, foundScroll_ = 0;
    bool capture_ = false;
    int free_ = 0;             // which free combination a second click suggests next
    std::wstring message_;
    Level level_ = Level::Neutral;
    HWND search_ = nullptr;
    float listTop_ = 0, foundTop_ = 0;

    int Rows() const { return std::max(1, std::min((int)list.size(), kRows)); }
    void Size() { Resize(800, 634 + Rows() * kRow + NoteHeight() - 18); }
    float NoteHeight() const { kui::Canvas m(1, 1, 1); return m.Para(Note(), 0, 0, 760, 12, 16, 400, 0); }
    static std::wstring Note() {
        return T(L"The list holds common Windows and app shortcuts, so a free combination can still be taken by an app it does not know.");
    }

    // Whether another program (or Windows) already holds the combination. This program's own shortcuts are
    // unregistered while the window is open, so they don't count.
    bool KeyFree(const Combo& c) const {
        if (!RegisterHotKey(wnd, kProbeHotkeyId, c.mods | MOD_NOREPEAT, c.vk)) return false;
        UnregisterHotKey(wnd, kProbeHotkeyId);
        return true;
    }
    void Probe() {
        taken_.clear();
        for (const Binding& b : list) taken_.push_back(!KeyFree(b.combo));
    }

    std::wstring DeviceText(const Binding& b) const {
        if (hotkeys::NeedsDeviceList(b.action)) {
            std::wstring names;
            for (auto& ref : b.cycle) {
                std::wstring name = ref.name;
                for (auto& d : devices_)
                    if (d.id == ref.id) name = d.name;
                names += (names.empty() ? L"" : L", ") + name;
            }
            return names;
        }
        if (b.action == Action::AppVolumes) return L"";
        if (!hotkeys::NeedsDevice(b.action)) return T(L"Windows default");
        for (auto& d : devices_)
            if (d.id == b.deviceId) return DeviceLabel(d);
        return b.deviceId.empty() ? std::wstring() : b.deviceName + L" (" + T(L"not connected") + L")";
    }

    // What the line below the editor says about its keys; `skip` is the shortcut being edited (-1 = a new one).
    std::wstring Say(const Combo& c, int skip, Level& level) const {
        if (!c.vk) { level = Level::Neutral; return T(L"Click the box and press the keys for the shortcut."); }
        for (size_t i = 0; i < list.size(); i++)
            if ((int)i != skip && list[i].combo == c) { level = Level::Bad; return T(L"Another BatteryHub shortcut already uses these keys."); }
        auto hits = hotkeys::Lookup(c);
        if (!KeyFree(c)) {
            level = Level::Bad;
            if (!hits.empty())
                return TF(L"Already in use, probably by {app}: {what}", { { L"app", hits.front()->where }, { L"what", hits.front()->what } });
            return T(L"Windows or another running app already uses these keys.");
        }
        if (hits.empty()) { level = Level::Good; return T(L"Free: nothing known uses these keys."); }
        const auto* k = hits.front();
        level = Level::Warn;
        if (k->global)
            return TF(L"{app} uses this when it runs: {what}", { { L"app", k->where }, { L"what", k->what } });
        return TF(L"Inside {app}: {what}. BatteryHub would take these keys from it.", { { L"app", k->where }, { L"what", k->what } });
    }
    void Judge() { message_ = Say(now_.combo, sel_, level_); Repaint(); }

    void Load(int index) {
        if (index < 0 || index >= (int)list.size()) return;
        sel_ = index, now_ = list[(size_t)index], capture_ = false;
        const float top = index * kRow;
        scroll_ = std::max(std::min(scroll_, top), top + kRow - Rows() * kRow);
        Judge();
    }
    void Find() {
        found_ = hotkeys::Search(TextOf(search_));
        foundScroll_ = 0;
        Repaint();
    }

    // The editor as a binding; false (with a message) when something is missing or the keys are taken.
    bool Ready(int skip) {
        const auto no = [&](const std::wstring& why) { message_ = why, level_ = Level::Bad; Repaint(); return false; };
        if (hotkeys::NeedsDevice(now_.action) && now_.deviceId.empty()) return no(T(L"Choose a device for this shortcut."));
        if (hotkeys::NeedsDeviceList(now_.action) && now_.cycle.size() < 2) return no(T(L"Tick two or more devices to switch between."));
        Level level = Level::Neutral;
        const std::wstring why = Say(now_.combo, skip, level);
        if (level == Level::Neutral || level == Level::Bad) return no(why);
        return true;
    }

    void Paint(kui::Canvas& c) override {
        using namespace kui;
        const float L = 20, R = W - 20, in = W - 40, pr = pixel() ? 14.0f : 12.0f;
        float y = y0 + 8;
        const auto plate = [&](float h) {
            if (!pixel() && !dark) c.Box(L - 0.5f, y - 0.5f, in + 1, h + 1, pr, t().line);
            c.Box(L, y, in, h, pr, t().panel);
        };
        c.Text(T(L"Your shortcuts (tick to turn on)"), L, y, in, 18, 13, 700, t().fg);
        y += 30;
        const float cols[] = { L + 16, L + 58, L + 338, L + 512, L + 640 };
        const float wide[] = { 34, 268, 172, 112, 104 };
        const float body = Rows() * kRow;
        plate(12 + 28 + body);
        const wchar_t* heads[] = { L"", T(L"Action"), T(L"Device"), T(L"Shortcut"), T(L"Status") };
        for (int i = 1; i < 5; ++i) c.Text(heads[i], cols[i], y + 6, wide[i], 28, 12, 700, t().sub);
        y += 34;
        listTop_ = y;
        c.Clip(L, y, in, body);
        if (list.empty()) c.Text(T(L"No shortcuts yet"), L, y, in, kRow, 13, 400, t().sub, Center);
        for (size_t i = 0; i < list.size(); ++i) {
            const Binding& b = list[i];
            const float ry = y + i * kRow - scroll_;
            if (ry + kRow <= y || ry >= y + body) continue;
            const int id = ID_ROW + (int)i, tick = ID_TICK + (int)i;
            if ((int)i == sel_) c.Box(L + 6, ry, in - 12, kRow, pixel() ? 10.0f : 8.0f, t().sel);
            else if (hover == id || hover == tick) c.Box(L + 6, ry, in - 12, kRow, pixel() ? 10.0f : 8.0f, Fade(t().fg, 0.05f));
            FocusRing(c, id, L + 9, ry + 3, in - 18, kRow - 6, 6);
            const std::wstring what = ActionText(b.action), device = DeviceText(b), keys = hotkeys::ComboText(b.combo);
            const std::wstring status = !b.enabled ? T(L"Off") : taken_[i] ? T(L"Keys used elsewhere") : T(L"On");
            Hot(id, L + 6, ry, in - 12, kRow, what + L", " + device + L", " + keys + L", " + status, kwin::Role::Row, true, (int)i == sel_);
            Check(c, cols[0], ry + 8, b.enabled);
            FocusRing(c, tick, cols[0], ry + 8, 20, 20, 6);
            Hot(tick, cols[0] - 4, ry + 4, 28, 28, T(L"Turn on"), kwin::Role::Check, true, b.enabled);
            c.Text(what, cols[1], ry, wide[1], kRow, 13, 600, t().fg);
            c.Text(device, cols[2], ry, wide[2], kRow, 13, 400, t().sub);
            Keycap(c, keys, cols[3], ry, kRow);
            c.Text(status, cols[4], ry, wide[4], kRow, 13, 600, !b.enabled ? t().sub : taken_[i] ? t().warn : t().good);
        }
        c.Unclip();
        Bar(c, R - 6, y, body, list.size() * kRow, scroll_);
        y += body + 6 + 12;

        // The editor.
        const float cw = (in - 200 - 24) / 2;
        const float at[] = { L, L + cw + 12, R - 200 };
        const wchar_t* labels[] = { T(L"Action"), T(L"Device"), T(L"Keys") };
        for (int i = 0; i < 3; ++i) c.Text(labels[i], at[i], y, 180, 16, 12, 400, t().sub);
        y += 21;
        const bool needs = hotkeys::NeedsDevice(now_.action) || hotkeys::NeedsDeviceList(now_.action);
        std::wstring device = DeviceText(now_);
        if (needs && device.empty()) device = devices_.empty() ? T(L"No audio devices found") : T(L"Choose a device");
        Drop(c, ID_ACTION, at[0], y, cw, ActionText(now_.action), T(L"Action"));
        Drop(c, ID_DEVICE, at[1], y, cw, device, T(L"Device"), needs);
        Field(c, at[2], y, 200, 36, false, capture_ || (focus == ID_KEYS && GetFocus() == wnd));
        const std::wstring keys = capture_ ? T(L"Press the new keys...") : now_.combo.vk ? hotkeys::ComboText(now_.combo) : T(L"None");
        c.Text(keys, at[2] + 12, y, 176, 36, 14, 700, t().fg, Center);
        Hot(ID_KEYS, at[2], y, 200, 36, std::wstring(T(L"Keys")) + L": " + keys);
        y += 48;
        const std::wstring say = capture_ ? T(L"Hold Ctrl, Alt, Shift or Win and press a key. Click again to take a free one.") : message_;
        c.Text(say, L, y, in, 18, 13, 400, capture_ ? t().sub : level_ == Level::Bad ? t().bad : level_ == Level::Warn ? t().warn : t().sub);
        Hot(900, L, y, in, 18, say, kwin::Role::Text);
        y += 30;
        float x = L;
        x += Button(c, ID_ADD, x, y, T(L"Add as a new shortcut")) + 8;
        x += Button(c, ID_UPDATE, x, y, T(L"Save to the selected one"), kwin::Look::Plain, sel_ >= 0) + 8;
        Button(c, ID_REMOVE, x, y, T(L"Remove the selected one"), kwin::Look::Danger, sel_ >= 0);
        y += 52;
        c.Box(L, y, in, 1, 0, t().line);
        y += 17;

        // The shortcuts other apps use.
        const std::wstring head = T(L"Shortcuts other apps use"), count = TF(L"{count} found", { { L"count", std::to_wstring(found_.size()) } });
        c.Text(head, L, y, 0, 36, 13, 700, t().fg);
        const float sx = L + c.Width(head, 13, 700) + 12, sw = R - 72 - sx;
        Field(c, sx, y, sw, 36, false, GetFocus() == search_);
        PlaceEdit(search_, sx + 12, y, sw - 24, 36);
        c.Text(count, R, y, 0, 36, 12, 400, t().sub, Right);
        y += 48;
        plate(176);
        const float fc[] = { L + 16, L + 204, L + 584 }, fw[] = { 180, 372, 160 };
        const wchar_t* fh[] = { T(L"Shortcut"), T(L"What it does"), T(L"Where") };
        for (int i = 0; i < 3; ++i) c.Text(fh[i], fc[i], y + 6, fw[i], 28, 12, 700, t().sub);
        y += 34;
        foundTop_ = y;
        const float area = kFoundRows * kFound + 6;
        c.Clip(L, y, in, area - 6);
        for (size_t i = 0; i < found_.size(); ++i) {
            const float ry = y + i * kFound - foundScroll_;
            if (ry + kFound <= y || ry >= y + area) continue;
            const auto* s = found_[i];
            Keycap(c, s->keys, fc[0], ry, kFound);
            const std::wstring where = s->where + (s->global ? L"" : std::wstring(L" (") + T(L"in the app") + L")");
            c.Text(s->what, fc[1], ry, fw[1], kFound, 13, 400, t().fg);
            c.Text(where, fc[2], ry, fw[2], kFound, 13, 400, t().sub);
            Hot(3000 + (int)i, L, ry, in, kFound, s->keys + L": " + s->what + L", " + where, kwin::Role::Text);
        }
        if (found_.empty()) c.Text(T(L"Nothing known uses that."), L, y, in, 100, 13, 400, t().sub, Center);
        c.Unclip();
        Bar(c, R - 6, y, area - 6, found_.size() * kFound, foundScroll_);
        y += 142 + 12;
        y += c.Para(Note(), L, y, in, 12, 16, 400, t().sub) + 20;
        Foot(c, R, y, { { ID_CANCEL, T(L"Cancel") }, { ID_SAVE, T(L"Save"), kwin::Look::Primary } });
    }
    void Bar(kui::Canvas& c, float x, float y, float view, float all, float at) {
        if (all <= view + 0.5f) return;
        const float h = std::max(20.0f, view * view / all);
        c.Box(x, y + (view - h) * at / (all - view), 3, h, 1.5f, t().track);
    }

    void Wheel(float by) override {
        const auto move = [&](float& at, float view, float all) {
            const float to = std::max(0.0f, std::min(at + by, all - view));
            if (to != at) at = to, Repaint();
        };
        if (my >= foundTop_ - 30) move(foundScroll_, kFoundRows * kFound, found_.size() * kFound);
        else if (my < listTop_ + Rows() * kRow) move(scroll_, Rows() * kRow, list.size() * kRow);
    }
    void Edited(int) override { Find(); }

    // A list below a combo box; returns the chosen command, 0 for none.
    UINT Pick(HMENU menu, float x, float y) {
        kmenu::Menu m;
        m.menu = menu, m.style = style, m.dark = dark, m.rtl = i18n::Rtl();
        POINT p{ (LONG)((i18n::Rtl() ? W - x : x) * k), (LONG)(y * k) };
        ClientToScreen(wnd, &p);
        const UINT got = kmenu::Show(m, wnd, p, nullptr, false);
        DestroyMenu(menu);
        return got;
    }
    float EditorTop() const { return listTop_ + Rows() * kRow + 18 + 21; }
    void PickAction() {
        HMENU m = CreatePopupMenu();
        for (UINT i = 0; i < ARRAYSIZE(kActions); ++i) {
            AppendMenuW(m, MF_STRING, i + 1, ActionText(kActions[i]));
            if (kActions[i] == now_.action) CheckMenuRadioItem(m, i + 1, i + 1, i + 1, MF_BYCOMMAND);
        }
        const UINT got = Pick(m, 20, EditorTop() + 40);
        if (!got || kActions[got - 1] == now_.action) return;
        now_.action = kActions[got - 1];
        now_.deviceId.clear(), now_.deviceName.clear(), now_.cycle.clear();
        // Suggest the action's own keys when the box is empty or holds keys another shortcut uses.
        bool used = !now_.combo.vk;
        for (size_t i = 0; i < list.size(); i++) used |= (int)i != sel_ && list[i].combo == now_.combo;
        if (used) now_.combo = hotkeys::DefaultCombo(now_.action);
        Judge();
    }
    void PickDevice() {
        const float x = 20 + (W - 40 - 224) / 2 + 12, y = EditorTop() + 40;
        if (!hotkeys::NeedsDeviceList(now_.action)) {
            HMENU m = CreatePopupMenu();
            for (UINT i = 0; i < devices_.size(); ++i) {
                AppendMenuW(m, MF_STRING, i + 1, DeviceLabel(devices_[i]).c_str());
                if (devices_[i].id == now_.deviceId) CheckMenuRadioItem(m, i + 1, i + 1, i + 1, MF_BYCOMMAND);
            }
            if (devices_.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, T(L"No audio devices found"));
            if (const UINT got = Pick(m, x, y)) now_.deviceId = devices_[got - 1].id, now_.deviceName = devices_[got - 1].name, Judge();
            return;
        }
        // Switch actions: tick the devices to go through, in this order. The menu comes back after each tick.
        const bool capture = now_.action == Action::SwitchInput;
        for (;;) {
            std::vector<hotkeys::DeviceRef> rows = now_.cycle;  // the chosen ones first, in their order
            const size_t ticked = rows.size();
            for (auto& d : devices_) {
                if (d.capture != capture) continue;
                bool listed = false;
                for (auto& r : rows) listed |= r.id == d.id;
                if (!listed) rows.push_back({ d.id, d.name });
            }
            HMENU m = CreatePopupMenu();
            for (UINT i = 0; i < rows.size(); ++i) {
                bool connected = false;
                std::wstring name = rows[i].name;
                for (auto& d : devices_) if (d.id == rows[i].id) connected = true, name = d.name;
                if (!connected) name += std::wstring(L" (") + T(L"not connected") + L")";
                AppendMenuW(m, MF_STRING | (i < ticked ? MF_CHECKED : 0), i + 1, name.c_str());
            }
            if (rows.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, T(L"No audio devices found"));
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING | MF_GRAYED, 0, T(L"Each press makes the next ticked device the default, in this order. Disconnected ones are skipped."));
            const UINT got = Pick(m, x, y);
            if (!got || !wnd) return;
            if (got - 1 < ticked) now_.cycle.erase(now_.cycle.begin() + (got - 1));
            else now_.cycle.push_back(rows[got - 1]);
            Judge();
            UpdateWindow(wnd);
        }
    }

    bool Key(WPARAM vk) override {
        if (capture_ && GetFocus() == wnd) {
            if (vk == VK_ESCAPE || vk == VK_TAB) { capture_ = false; Judge(); return vk == VK_ESCAPE; }
            if (vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT || vk == VK_LWIN || vk == VK_RWIN) return true;
            ::hotkeys::Combo c;
            c.vk = (UINT)vk;
            if (GetKeyState(VK_CONTROL) < 0) c.mods |= hotkeys::kCtrl;
            if (GetKeyState(VK_MENU) < 0) c.mods |= hotkeys::kAlt;
            if (GetKeyState(VK_SHIFT) < 0) c.mods |= hotkeys::kShift;
            if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) c.mods |= hotkeys::kWin;
            Take(Safe(c));
            return true;
        }
        if ((vk == VK_DOWN || vk == VK_UP) && GetFocus() == wnd && focus >= ID_ROW && focus < ID_TICK) {
            const int to = focus - ID_ROW + (vk == VK_DOWN ? 1 : -1);
            if (to >= 0 && to < (int)list.size()) Load(to), Focus(ID_ROW + to);
            return true;
        }
        return false;
    }
    void Take(const ::hotkeys::Combo& c) {
        capture_ = false, now_.combo = c;
        Judge();
        SetWindowTextW(search_, hotkeys::ComboText(c).c_str());  // show what uses it
    }

    void Click(int id) override {
        if (id != ID_KEYS && capture_) capture_ = false, Judge();
        if (id >= ID_TICK && id < ID_TICK + (int)list.size()) {
            list[(size_t)(id - ID_TICK)].enabled = !list[(size_t)(id - ID_TICK)].enabled;
            Repaint();
            return;
        }
        if (id >= ID_ROW && id < ID_ROW + (int)list.size()) { Load(id - ID_ROW); return; }
        switch (id) {
            case ID_ACTION: PickAction(); break;
            case ID_DEVICE: PickDevice(); break;
            case ID_KEYS:
                if (!capture_) { capture_ = true; Focus(ID_KEYS); break; }
                for (int i = 0; i < 60; ++i) {  // the next combination nothing known uses
                    static const UINT mods[] = { hotkeys::kCtrl | hotkeys::kAlt, hotkeys::kCtrl | hotkeys::kShift, hotkeys::kWin | hotkeys::kAlt };
                    ::hotkeys::Combo c;
                    c.vk = VK_F9 - (UINT)(free_ / 3 % 8), c.mods = mods[free_ % 3];
                    ++free_;
                    Level level = Level::Neutral;
                    Say(c, sel_, level);
                    if (level == Level::Good) { Take(c); return; }
                }
                capture_ = false;
                Judge();
                break;
            case ID_ADD:
                if (!Ready(-1)) break;
                now_.enabled = true;
                list.push_back(now_);
                Probe();
                Size();
                Load((int)list.size() - 1);
                break;
            case ID_UPDATE:
                if (sel_ < 0 || !Ready(sel_)) break;
                now_.enabled = list[(size_t)sel_].enabled;
                list[(size_t)sel_] = now_;
                Probe();
                Judge();
                break;
            case ID_REMOVE: {
                if (sel_ < 0) break;
                list.erase(list.begin() + sel_);
                Probe();
                Size();
                const int next = std::min(sel_, (int)list.size() - 1);
                scroll_ = std::max(0.0f, std::min(scroll_, list.size() * kRow - Rows() * kRow));
                sel_ = -1;
                if (next >= 0) Load(next);
                else Judge();
                break;
            }
            case ID_SAVE: Close(1); break;
            case ID_CANCEL: Close(0); break;
        }
    }
};

}  // namespace

bool Show(HWND owner, std::vector<Binding>& bindings) {
    Dialog d;
    d.list = bindings;
    if (!d.Start(owner)) return false;
    bindings = d.list;
    return true;
}

}  // namespace shortcuts_dialog
