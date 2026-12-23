#include "krispy_menu.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>

#include "i18n.h"

namespace kmenu {
namespace {

using kui::Canvas;
using kui::Col;
using kui::Tok;

constexpr float kWidth = 276, kPad = 6, kMargin = 30;  // kMargin: room for the shadow around it
constexpr float kBanner = 56;
constexpr UINT_PTR kTick = 1;
constexpr UINT kStep = 40;  // ms

struct Row {
    std::wstring text;
    UINT id = 0;
    HMENU sub = nullptr;
    bool sep = false, off = false, checked = false, radio = false, strong = false;
    HBITMAP bmp = nullptr;
    Decor d;
    float y = 0, h = 0;
    bool two = false;  // `d.second` has a line of its own
    gear::State scene;
};

struct Level {
    HWND wnd = nullptr;
    HMENU menu = nullptr;
    std::vector<Row> rows;
    float tall = 0, view = 0, scroll = 0;  // of the rows' area, design px
    bool banner = false;
    gear::Cfg top;
    gear::State topScene;
    int hot = -1, parent = -1;  // parent: the row that opened it
    bool down = false;
    RECT body{};  // on the screen
    float k = 1, margin = kMargin;
};

const Menu* g_menu = nullptr;
std::vector<std::unique_ptr<Level>> g_levels;
UINT g_result = 0;
bool g_done = false;
int g_waitLevel = -1, g_waitRow = -1;  // a row the mouse rests on, about to open (or close) a submenu
ULONGLONG g_waitAt = 0, g_sceneAt = 0;
POINT g_lastMouse{};

bool Pixel() { return g_menu->style != kui::kClassic; }
const Tok& Look() { return kui::Tokens(g_menu->style, g_menu->dark); }

std::wstring Plain(const wchar_t* s) {  // without the & marks of a Windows menu
    std::wstring out;
    for (; *s; ++s) {
        if (*s == L'&') {
            if (s[1] != L'&') continue;
            ++s;
        }
        out += *s;
    }
    return out;
}

void Read(Level& l) {
    const int n = GetMenuItemCount(l.menu);
    for (int i = 0; i < n; ++i) {
        wchar_t buf[512] = {};
        MENUITEMINFOW mi{ sizeof(mi) };
        mi.fMask = MIIM_STATE | MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING | MIIM_BITMAP;
        mi.dwTypeData = buf;
        mi.cch = 511;
        if (!GetMenuItemInfoW(l.menu, (UINT)i, TRUE, &mi)) continue;
        Row r;
        r.sep = (mi.fType & MFT_SEPARATOR) != 0;
        if (r.sep && (l.rows.empty() || l.rows.back().sep)) continue;
        r.text = Plain(buf);
        r.id = mi.wID;
        r.sub = mi.hSubMenu;
        r.off = (mi.fState & MFS_DISABLED) != 0;
        r.checked = (mi.fState & MFS_CHECKED) != 0;
        r.radio = (mi.fType & MFT_RADIOCHECK) != 0;
        r.bmp = mi.hbmpItem && (INT_PTR)mi.hbmpItem > 11 ? mi.hbmpItem : nullptr;
        const auto d = g_menu->decor.find(r.sub ? (UINT_PTR)r.sub : (UINT_PTR)r.id);
        if (d != g_menu->decor.end() && (r.sub || r.id)) {
            r.d = d->second;
            if (r.d.icon) r.bmp = nullptr;
            if (!r.d.text.empty()) r.text = r.d.text;
        }
        l.rows.push_back(std::move(r));
    }
    while (!l.rows.empty() && l.rows.back().sep) l.rows.pop_back();
    const auto b = g_menu->banner.find(l.menu);
    if (Pixel() && b != g_menu->banner.end()) {
        l.banner = true, l.top = b->second;
        l.top.w = kWidth, l.top.h = kBanner, l.top.r = 0, l.top.xmas = g_menu->style == kui::kXmas;
        if (l.top.sx < 0) l.top.sx = 56;
    }
}

struct Cells { float text, width, end; };  // where a row's label starts, how wide it may be, where the right part ends

Cells Fit(const Canvas& cv, const Row& r) {
    Cells c{ kPad + 12 + 16 + 10, 0, kWidth - kPad - 10 };
    if (r.sub) c.end -= 22;
    float end = c.end;
    if (r.d.swatch || r.bmp) end -= 26;
    if (!r.d.right.empty()) end -= cv.Width(r.d.right, 12, 400) + 10;
    if (r.d.device) {
        if (Pixel()) end -= 94;
        else end -= 10 + cv.Width(!r.d.levelText.empty() ? r.d.levelText : std::to_wstring(std::max(0, r.d.level)) + L"%", 13, 700) + (r.d.st == gear::St::Charging ? 15 : 0);
    }
    c.width = end - c.text;
    return c;
}

int Weight(const Row& r) { return r.d.hot || r.strong ? 700 : r.d.device ? (Pixel() ? 700 : 600) : 400; }

void Measure(Level& l) {
    Canvas cv(1, 1, l.k);
    float y = 0;
    for (Row& r : l.rows) {
        r.y = y;
        if (r.sep) r.h = Pixel() ? 14 : 13;
        else if (r.d.head) r.h = 26;
        else {
            const Cells c = Fit(cv, r);
            r.two = r.d.device && !r.d.second.empty() && (Pixel() || cv.Width(r.text, 13, Weight(r)) + 10 + cv.Width(r.d.second, 12, 400) > c.width);
            const float text = r.d.device && !Pixel() ? 18.0f : cv.Para(r.text, c.text, 0, c.width, 13, 18, Weight(r), 0);
            r.h = std::max(32.0f, 12 + std::max(18.0f, text) + (r.two ? 15 : 0));
            if (r.d.device && Pixel()) r.h = std::max(r.h, 52.0f);
        }
        y += r.h;
    }
    l.tall = y;
}

void Picture(Canvas& cv, HBITMAP bmp, float x, float y, float size) {  // a flag: 32 bit, premultiplied
    BITMAP b{};
    if (!GetObjectW(bmp, sizeof(b), &b) || b.bmWidth <= 0 || b.bmHeight <= 0) return;
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), b.bmWidth, -b.bmHeight, 1, 32, BI_RGB };
    std::vector<DWORD> px((size_t)b.bmWidth * b.bmHeight);
    GetDIBits(cv.dc, bmp, 0, (UINT)b.bmHeight, px.data(), &bi, DIB_RGB_COLORS);
    if (cv.mirror > 0) x = cv.mirror - x - size;
    const int s = cv.P(size), w = s, h = std::max(1, (int)(s * b.bmHeight / b.bmWidth)), left = cv.P(x), top = cv.P(y) + (s - h) / 2;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const DWORD p = px[(size_t)(j * b.bmHeight / h) * b.bmWidth + i * b.bmWidth / w];
            const int a = (int)(p >> 24);
            if (!a) continue;
            const auto up = [&](int v) { return (DWORD)std::min(255, v * 255 / a); };
            cv.Put(left + i, top + j, ((DWORD)a << 24) | (up((p >> 16) & 255) << 16) | (up((p >> 8) & 255) << 8) | up(p & 255));
        }
}

std::vector<gear::Ink> One(Col c) { return { { 'a', c } }; }

void Mark(Canvas& cv, const char* icon, float x, float y, float size, Col c, const Tok& t, float stroke = 2) {
    if (!Pixel()) { cv.Icon(icon, x, y, size, c, stroke); return; }
    const std::string n = icon;
    if (n == "mic" || n == "gamepad" || n == "keyboard" || n == "headset" || n == "mouse")
        gear::Sprite(cv, ("m_" + n).c_str(), x, y, size, { { 'a', t.fg }, { 'b', t.sub }, { 'k', t.sub }, { 'w', t.sub }, { 'g', t.badF } });
    else gear::Sprite(cv, n == "x" ? "cross" : icon, x, y, size, One(c));
}

void PaintRow(Canvas& cv, Level& l, Row& r, int index, float x0, float y0) {
    const Tok& t = Look();
    const float y = y0 + r.y;
    if (r.sep) {
        if (Pixel()) for (float x = 12; x < kWidth - 2 * kPad - 12; x += 8) cv.Box(x0 + kPad + x, y + 6, std::min(4.0f, kWidth - 2 * kPad - 12 - x), 2, 0, t.track);
        else cv.Box(x0 + kPad + 12, y + 6, kWidth - 2 * kPad - 24, 1, 0, t.line);
        return;
    }
    if (r.d.head) {
        cv.Text(r.text, x0 + kPad + 38, y + 5, kWidth - 60, 16, 12, 700, t.sub);
        return;
    }
    const Col fg = r.off ? t.off : r.d.hot ? t.sky : r.d.bad ? t.bad : t.fg;
    if (index == l.hot && !r.off) cv.Box(x0 + kPad, y, kWidth - 2 * kPad, r.h, 8, kui::Fade(fg, l.down ? 0.18f : 0.10f));
    const float gx = x0 + kPad + 12, mid = y + r.h / 2;
    if (r.d.device) {
    } else if (r.checked && r.radio) {
        if (Pixel()) gear::Sprite(cv, "radio", gx + 3, mid - 5, 10, One(r.off ? t.off : t.acc));
        else cv.Disc(gx + 8, mid, 4, r.off ? t.off : t.fg);
    } else if (r.checked) {
        if (Pixel()) gear::Sprite(cv, "check", gx, mid - 8, 16, One(r.off ? t.off : t.good));
        else cv.Icon("check", gx, mid - 8, 16, r.off ? t.off : t.good, 2.8f);
    } else if (r.d.icon) {
        Mark(cv, r.d.icon, gx, mid - 8, 16, r.off ? t.off : r.d.hot ? t.sky : r.d.bad ? t.bad : t.sub, t);
    }
    const Cells c = Fit(cv, r);
    const bool one = r.d.device && !Pixel();  // the name on one line, cut where it is too long
    const float textH = one ? 18.0f : cv.Para(r.text, 0, 0, c.width, 13, 18, Weight(r), 0), all = textH + (r.two ? 15 : 0);
    if (one) cv.Text(r.text, x0 + c.text, mid - all / 2, c.width, 18, 13, Weight(r), r.d.dim ? t.sub : fg);
    else cv.Para(r.text, x0 + c.text, mid - all / 2, c.width, 13, 18, Weight(r), r.d.dim ? t.sub : fg);
    if (one && !r.two && !r.d.second.empty()) cv.Text(r.d.second, x0 + c.text + c.width, mid - 9, 0, 18, 12, 400, t.sub, kui::Right);
    if (r.two) cv.Text(r.d.second, x0 + c.text, mid - all / 2 + textH, c.width, 15, 12, 400, t.sub);
    if (r.d.device) {
        const bool low = r.d.st == gear::St::Low, faint = r.d.st == gear::St::Asleep || r.d.st == gear::St::Off || r.d.st == gear::St::Unknown;
        const Col ink = low ? t.bad : faint || r.d.dim ? t.off : t.fg;
        if (Pixel()) {
            gear::Cfg g;
            g.w = 84, g.h = 40, g.c = 4, g.r = 8, g.id = r.d.icon ? r.d.icon : "device", g.v = (float)std::max(0, r.d.level), g.st = r.d.st;
            g.fs = 16, g.vx = 6, g.vy = 32, g.sx = !std::strcmp(g.id, "mouse") ? 17.0f : 15.0f, g.noHat = true, g.seed = index + 20;
            g.xmas = g_menu->style == kui::kXmas;
            if (!r.d.levelText.empty()) g.ownValue = true, g.value = r.d.levelText, g.fs = 13;
            gear::Draw(cv, x0 + c.end - 84, mid - 20, 1, g, r.scene);
        } else {
            if (r.d.icon) cv.Icon(r.d.icon, gx - 1, mid - 9, 18, ink);
            const std::wstring v = !r.d.levelText.empty() ? r.d.levelText : std::to_wstring(std::max(0, r.d.level)) + L"%";
            const float w = cv.Text(v, x0 + c.end, mid - 9, 0, 18, 13, 700, ink, kui::Right);
            if (r.d.st == gear::St::Charging) cv.Bolt(x0 + c.end - w - 15, mid - 6, 12, t.sky);
        }
    }
    float right = x0 + c.end;
    if (!r.d.right.empty()) cv.Text(r.d.right, right, mid - 9, 0, 18, 12, 400, t.sub, kui::Right);
    if (r.d.swatch) cv.Box(right - 16, mid - 8, 16, 16, Pixel() ? 0.0f : 8.0f, r.d.swatch);
    if (r.bmp) Picture(cv, r.bmp, right - 16, mid - 8, 16);
    if (r.sub) {
        if (Pixel()) gear::Sprite(cv, "arrow", x0 + kWidth - kPad - 21, mid - 5, 10, One(r.off ? t.off : t.sub));
        else cv.Icon("next", x0 + kWidth - kPad - 22, mid - 6, 12, r.off ? t.off : t.sub, 2.4f);
    }
}

std::unique_ptr<Canvas> Paint(Level& l) {
    const Tok& t = Look();
    const float m = l.margin, top = l.banner ? kBanner : 0, h = top + 2 * kPad + l.view, R = Pixel() ? 20.0f : 16.0f;
    auto cv = std::make_unique<Canvas>((int)std::lround((kWidth + 2 * m) * l.k), (int)std::lround((h + 2 * m) * l.k), l.k);
    if (g_menu->rtl) cv->mirror = kWidth + 2 * m;
    cv->Card(m, m, kWidth, h, R, t, t.card, true);
    if (l.banner) {
        Canvas scene(cv->P(kWidth), cv->P(kBanner + R), l.k);
        gear::Draw(scene, 0, 0, 1, l.top, l.topScene);
        scene.Box(0, kBanner, kWidth, R, 0, t.card);
        cv->Stamp(scene, m, m, R);
    }
    const float y0 = m + top + kPad;
    cv->Clip(m, y0, kWidth, l.view);
    for (size_t i = 0; i < l.rows.size(); ++i) {
        Row& r = l.rows[i];
        if (r.y + r.h > l.scroll && r.y < l.scroll + l.view) PaintRow(*cv, l, r, (int)i, m, y0 - l.scroll);
    }
    cv->Unclip();
    const auto more = [&](bool up) {  // more rows that way
        const float y = up ? y0 : y0 + l.view - 20;
        cv->Box(m + kPad, y, kWidth - 2 * kPad, 20, 6, t.card);
        kui::Xf x = kui::Xf::Move(-12, -12).Then(kui::Xf::Turn(up ? 180.0f : 0.0f)).Then(kui::Xf::Scale(0.5f, 0.5f)).Then(kui::Xf::Move(m + kWidth / 2, y + 10));
        cv->Path(kui::IconPath("down"), x, t.sub, 2.4f);
    };
    if (l.scroll > 0) more(true);
    if (l.scroll + l.view < l.tall - 0.5f) more(false);
    return cv;
}

void Repaint(Level& l) {
    if (!l.wnd) return;
    const auto cv = Paint(l);
    HDC screen = GetDC(nullptr);
    if (!screen) return;
    GdiFlush();
    SIZE sz{ cv->w, cv->h };
    POINT src{}, at{ l.body.left - (int)std::lround(l.margin * l.k), l.body.top - (int)std::lround(l.margin * l.k) };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(l.wnd, screen, &at, &sz, cv->dc, &src, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

constexpr const wchar_t* kClass = L"KrispyMenu";

void CloseFrom(size_t level) {
    while (g_levels.size() > level) {
        if (g_levels.back()->wnd) DestroyWindow(g_levels.back()->wnd);
        g_levels.pop_back();
    }
    g_waitLevel = -1;
}

RECT WorkAt(POINT at) {
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

void Place(Level& l, const RECT& room, std::function<POINT(int, int)> where) {
    const float top = l.banner ? kBanner : 0;
    const float most = (room.bottom - room.top) / l.k - top - 2 * kPad;
    l.view = std::min(l.tall, std::max(64.0f, most));
    const int w = (int)std::lround(kWidth * l.k), h = (int)std::lround((top + 2 * kPad + l.view) * l.k);
    POINT p = where(w, h);
    p.x = std::max(room.left, std::min(p.x, room.right - w));
    p.y = std::max(room.top, std::min(p.y, room.bottom - h));
    l.body = { p.x, p.y, p.x + w, p.y + h };
}

void Make(Level& l, HWND owner) {
    l.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP, l.body.left, l.body.top, 0, 0,
                            owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    Repaint(l);
    ShowWindow(l.wnd, SW_SHOWNOACTIVATE);
}

int Next(const Level& l, int from, int dir) {
    const int n = (int)l.rows.size();
    for (int i = 0, at = from; i < n; ++i) {
        at = at < 0 ? (dir > 0 ? 0 : n - 1) : (at + dir + n) % n;
        if (!l.rows[(size_t)at].sep && !l.rows[(size_t)at].off && !l.rows[(size_t)at].d.head) return at;
    }
    return -1;
}

void Reveal(Level& l) {
    if (l.hot < 0) return;
    const Row& r = l.rows[(size_t)l.hot];
    const float edge = l.tall > l.view ? 22.0f : 0.0f;
    if (r.y - edge < l.scroll) l.scroll = r.y - edge;
    if (r.y + r.h + edge > l.scroll + l.view) l.scroll = r.y + r.h + edge - l.view;
    l.scroll = std::max(0.0f, std::min(l.scroll, l.tall - l.view));
}

void OpenSub(size_t level, int row, bool keyboard) {
    Level& p = *g_levels[level];
    if (row < 0 || !p.rows[(size_t)row].sub || p.rows[(size_t)row].off) return;
    if (g_levels.size() > level + 1 && g_levels[level + 1]->parent == row) {
        if (keyboard) g_levels[level + 1]->hot = Next(*g_levels[level + 1], -1, 1), Repaint(*g_levels[level + 1]);
        return;
    }
    CloseFrom(level + 1);
    auto l = std::make_unique<Level>();
    l->menu = p.rows[(size_t)row].sub, l->k = p.k, l->margin = p.margin, l->parent = row;
    Read(*l);
    if (l->rows.empty()) return;
    Measure(*l);
    const RECT room = WorkAt({ p.body.left, p.body.top });
    const int y = p.body.top + (int)std::lround(((p.banner ? kBanner : 0) + p.rows[(size_t)row].y - p.scroll) * p.k);
    Place(*l, room, [&](int w, int) {
        const int over = (int)std::lround(4 * p.k);
        const bool fitsRight = p.body.right - over + w <= room.right, fitsLeft = p.body.left + over - w >= room.left;
        // On the side the menu before it went, as long as there is room.
        bool left = g_menu->rtl;
        if (level > 0) left = g_levels[level - 1]->body.left > p.body.left;
        if (left ? !fitsLeft : !fitsRight) left = !left;
        return POINT{ left ? p.body.left + over - w : p.body.right - over, y };
    });
    if (keyboard) l->hot = Next(*l, -1, 1);
    Make(*l, p.wnd);
    g_levels.push_back(std::move(l));
}

void Choose(size_t level, int row, bool keyboard) {
    Level& l = *g_levels[level];
    if (row < 0) return;
    const Row& r = l.rows[(size_t)row];
    if (r.sep || r.off || r.d.head) return;
    if (r.sub) { OpenSub(level, row, keyboard); return; }
    g_result = r.id, g_done = true;
}

int LevelAt(POINT pt) {
    for (size_t i = g_levels.size(); i-- > 0;)
        if (PtInRect(&g_levels[i]->body, pt)) return (int)i;
    return -1;
}

int RowAt(const Level& l, POINT pt) {
    const float y = (pt.y - l.body.top) / l.k - (l.banner ? kBanner : 0) - kPad;
    if (y < 0 || y >= l.view) return -1;
    if (l.scroll > 0 && y < 20) return -2;                               // the edge that scrolls up
    if (l.scroll + l.view < l.tall - 0.5f && y >= l.view - 20) return -3;  // ... and down
    for (size_t i = 0; i < l.rows.size(); ++i)
        if (y + l.scroll >= l.rows[i].y && y + l.scroll < l.rows[i].y + l.rows[i].h) return l.rows[i].sep || l.rows[i].d.head ? -1 : (int)i;
    return -1;
}

void Scroll(Level& l, float by) {
    const float to = std::max(0.0f, std::min(l.scroll + by, l.tall - l.view));
    if (to == l.scroll) return;
    l.scroll = to;
    Repaint(l);
}

void Hover(POINT pt) {
    const int at = LevelAt(pt);
    if (at < 0) return;
    Level& l = *g_levels[(size_t)at];
    if (l.banner) {
        const float y = (pt.y - l.body.top) / l.k;
        if (y < kBanner) gear::Point(l.topScene, l.top, (pt.x - l.body.left) / l.k, y);
        else gear::Leave(l.topScene);
    }
    const int row = RowAt(l, pt);
    if (row < 0) return;
    if (l.hot != row) {
        l.hot = row, l.down = false;
        Repaint(l);
        // The rows before keep the way here marked.
        for (int i = at; i > 0; --i)
            if (g_levels[(size_t)i - 1]->hot != g_levels[(size_t)i]->parent) g_levels[(size_t)i - 1]->hot = g_levels[(size_t)i]->parent, Repaint(*g_levels[(size_t)i - 1]);
        UINT delay = 250;
        SystemParametersInfoW(SPI_GETMENUSHOWDELAY, 0, &delay, 0);
        g_waitLevel = at, g_waitRow = row, g_waitAt = GetTickCount64() + std::min(delay, 400u);
    }
}

void Tick() {
    POINT pt;
    GetCursorPos(&pt);
    const ULONGLONG now = GetTickCount64();
    const int at = LevelAt(pt);
    const bool pressed = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
    static bool wasPressed = true;
    if (pressed && !wasPressed && at < 0) g_done = true;  // a click somewhere else
    wasPressed = pressed;
    if (at >= 0) {
        const int row = RowAt(*g_levels[(size_t)at], pt);
        if (row <= -2) Scroll(*g_levels[(size_t)at], row == -2 ? -14.0f : 14.0f);
    }
    if (g_waitLevel >= 0 && now >= g_waitAt) {
        const int level = g_waitLevel, row = g_waitRow;
        g_waitLevel = -1;
        if (level < (int)g_levels.size() && g_levels[(size_t)level]->hot == row) {
            const Row& r = g_levels[(size_t)level]->rows[(size_t)row];
            if (r.sub && !r.off) OpenSub((size_t)level, row, false);
            else CloseFrom((size_t)level + 1);
        }
    }
    if (Pixel() && !kui::MotionOff() && now - g_sceneAt >= 120) {
        const float dt = std::min(0.2f, (now - g_sceneAt) / 1000.0f);
        g_sceneAt = now;
        for (auto& l : g_levels) {
            bool moved = l->banner;
            if (l->banner) gear::Step(l->topScene, l->top, dt);
            for (Row& r : l->rows)
                if (r.d.device) {
                    gear::Cfg g;
                    g.w = 84, g.h = 40, g.v = (float)std::max(0, r.d.level), g.st = r.d.st;
                    gear::Step(r.scene, g, dt), moved = true;
                }
            if (moved) Repaint(*l);
        }
    }
}

void Key(WPARAM vk) {
    Level& l = *g_levels.back();
    const size_t at = g_levels.size() - 1;
    if (g_menu->rtl && (vk == VK_LEFT || vk == VK_RIGHT)) vk = vk == VK_LEFT ? VK_RIGHT : VK_LEFT;
    switch (vk) {
        case VK_DOWN: l.hot = Next(l, l.hot, 1); break;
        case VK_UP: l.hot = Next(l, l.hot, -1); break;
        case VK_HOME: l.hot = Next(l, -1, 1); break;
        case VK_END: l.hot = Next(l, -1, -1); break;
        case VK_RIGHT: if (l.hot >= 0 && l.rows[(size_t)l.hot].sub) Choose(at, l.hot, true); return;
        case VK_LEFT: if (at > 0) CloseFrom(at); return;
        case VK_RETURN: case VK_SPACE: Choose(at, l.hot, true); return;
        case VK_ESCAPE: if (at > 0) CloseFrom(at); else g_done = true; return;
        case VK_MENU: case VK_F10: g_done = true; return;
        default: return;
    }
    g_waitLevel = -1;
    Reveal(l);
    Repaint(l);
}

void Letter(wchar_t ch) {  // to the next row starting with it
    Level& l = *g_levels.back();
    const int n = (int)l.rows.size();
    for (int i = 1; i <= n; ++i) {
        const int at = (std::max(l.hot, -1) + i + n) % n;
        const Row& r = l.rows[(size_t)at];
        if (r.sep || r.off || r.text.empty() || towlower(r.text[0]) != towlower(ch)) continue;
        l.hot = at;
        Reveal(l);
        Repaint(l);
        return;
    }
}

LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_SETCURSOR) { SetCursor(LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW)); return TRUE; }
    return DefWindowProcW(w, msg, wp, lp);
}

bool IsMenuWindow(HWND w) {
    for (const auto& l : g_levels)
        if (l->wnd == w) return true;
    return false;
}

}  // namespace

bool Open() { return g_menu != nullptr; }
void Close() { g_done = true; }

UINT Show(const Menu& m, HWND owner, POINT at, const RECT* exclude, bool sideways, bool right) {
    if (g_menu) { g_done = true; return 0; }
    BOOL reader = FALSE;
    SystemParametersInfoW(SPI_GETSCREENREADER, 0, &reader, 0);
    if (reader) {
        TPMPARAMS tpm{ sizeof(tpm) };
        if (exclude) tpm.rcExclude = *exclude;
        return (UINT)TrackPopupMenuEx(m.menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | (sideways ? TPM_HORIZONTAL : TPM_VERTICAL) |
                                      (m.rtl ? TPM_LAYOUTRTL : 0) | (right ? TPM_RIGHTALIGN : 0), at.x, at.y, owner, exclude ? &tpm : nullptr);
    }
    static ATOM cls = 0;
    if (!cls) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = Proc, wc.hInstance = GetModuleHandleW(nullptr), wc.lpszClassName = kClass;
        cls = RegisterClassExW(&wc);
    }
    g_menu = &m, g_done = false, g_result = 0, g_waitLevel = -1, g_sceneAt = GetTickCount64();
    GetCursorPos(&g_lastMouse);
    auto l = std::make_unique<Level>();
    l->menu = m.menu;
    {
        HWND under = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, at.x, at.y, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        const UINT dpi = under ? GetDpiForWindow(under) : 96;  // of the monitor it opens on
        if (under) DestroyWindow(under);
        l->k = (dpi ? dpi : 96) / 96.0f;
    }
    if (Pixel()) l->margin = 1;
    Read(*l);
    Measure(*l);
    RECT room = WorkAt(at);
    if (exclude && !sideways) {
        if (exclude->top > (room.top + room.bottom) / 2) room.bottom = std::min(room.bottom, exclude->top);
        else room.top = std::max(room.top, exclude->bottom);
    } else if (exclude) {
        if (exclude->left > (room.left + room.right) / 2) room.right = std::min(room.right, exclude->left);
        else room.left = std::max(room.left, exclude->right);
    }
    Place(*l, room, [&](int w, int h) {
        POINT p = at;
        if (m.rtl != right) p.x -= w;
        if (p.x + w > room.right && at.x - w >= room.left) p.x = at.x - w;
        if (p.y + h > room.bottom) p.y = std::max<LONG>(room.top, at.y - h);
        return p;
    });
    g_levels.push_back(std::move(l));
    Make(*g_levels.back(), owner);
    HWND front = GetForegroundWindow();
    const UINT_PTR timer = SetTimer(nullptr, kTick, kStep, nullptr);
    MSG msg;
    while (!g_done) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) { if (!got) PostQuitMessage((int)msg.wParam); break; }
        if (msg.message == WM_TIMER && !msg.hwnd && msg.wParam == timer) {
            Tick();
            if (GetForegroundWindow() != front) {  // another window was brought forward
                const DWORD mine = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
                if (mine != GetCurrentThreadId()) break;
                front = GetForegroundWindow();
            }
            continue;
        }
        const bool ours = IsMenuWindow(msg.hwnd);
        if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
            Key(msg.wParam);
            if (msg.message == WM_KEYDOWN) TranslateMessage(&msg);
            continue;
        }
        if (msg.message == WM_CHAR) { if (msg.wParam > 32) Letter((wchar_t)msg.wParam); continue; }
        if (msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP || msg.message == WM_SYSCHAR) continue;
        if (msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST) {
            POINT pt = msg.pt;
            const int on = LevelAt(pt);
            if (msg.message == WM_MOUSEWHEEL) {
                if (on >= 0) Scroll(*g_levels[(size_t)on], -GET_WHEEL_DELTA_WPARAM(msg.wParam) / 120.0f * 64), g_levels[(size_t)on]->hot = -1, Hover(pt);
                continue;
            }
            const bool press = msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN || msg.message == WM_MBUTTONDOWN;
            if (press && on < 0) { g_done = true; continue; }
            if (ours) {
                if (msg.message == WM_MOUSEMOVE) {
                    if (pt.x != g_lastMouse.x || pt.y != g_lastMouse.y) g_lastMouse = pt, Hover(pt);
                } else if (press && on >= 0) {
                    Level& p = *g_levels[(size_t)on];
                    const float y = (pt.y - p.body.top) / p.k;
                    if (p.banner && y < kBanner) gear::Splash(p.topScene, p.top, (pt.x - p.body.left) / p.k, y);
                    p.down = true;
                    Repaint(p);
                } else if ((msg.message == WM_LBUTTONUP || msg.message == WM_RBUTTONUP) && on >= 0) {
                    Level& p = *g_levels[(size_t)on];
                    const bool was = p.down;
                    p.down = false;
                    Repaint(p);
                    if (was) Choose((size_t)on, RowAt(p, pt), false);
                }
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    KillTimer(nullptr, timer);
    CloseFrom(0);
    g_menu = nullptr;
    kui::Trim();
    return g_result;
}

void Render(const Menu& m, float scale, const wchar_t* folder) {
    g_menu = &m;
    std::vector<HMENU> todo{ m.menu };
    for (size_t i = 0; i < todo.size(); ++i) {
        Level l;
        l.menu = todo[i], l.k = scale;
        if (Pixel()) l.margin = 1;
        Read(l);
        Measure(l);
        l.view = l.tall;
        for (Row& r : l.rows)
            if (r.sub) todo.push_back(r.sub);
        if (l.rows.empty()) continue;
        Paint(l)->Save((std::wstring(folder) + L"\\" + std::to_wstring(i) + L".bmp").c_str());
    }
    g_menu = nullptr;
}

}  // namespace kmenu
