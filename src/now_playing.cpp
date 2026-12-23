#include "now_playing.h"

#include "app_volume.h"
#include "i18n.h"
#include "media_session.h"
#include "strip_place.h"
#include "volume_popup.h"
#include "widget.h"

#include <commctrl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {

constexpr UINT WM_MEDIA = WM_APP + 1;  // from media_session: the snapshot changed
constexpr UINT WM_APPVOL = WM_APP + 2;  // from app_volume: an app's volume or the list of apps changed
constexpr UINT WM_REPLACE = WM_APP + 3;  // after a drop: re-create and place the strips (not from inside a strip's own messages)
constexpr UINT_PTR kTimer = 1;         // follows the taskbars, monitors and Explorer restarts, every second
constexpr ULONGLONG kNoteMs = 5000;    // how long "Nothing playing" shows after the strip is turned on
const wchar_t* kClass = L"WirelessBatteryNowPlaying";
const wchar_t* kKey = L"Software\\WirelessBattery";
constexpr COLORREF kNoAccent = 0xFE000000;  // no accent colour on the taskbar (not a valid RGB)

// ---- settings ("Now Playing position") -------------------------------------------------------------------------

// Where the strip goes. The taskbar spots are strip_place::Spot in the same order. kDragged: where it was dropped
// on a taskbar with the mouse (NowPlayingAlong), the nearest spot there that fits.
enum Mode { kNextToLevels, kFarLeft, kAfterApps, kCentre, kFloat, kDragged, kModes };

struct Settings {
    bool loaded = false;
    int mode = kNextToLevels;          // NowPlayingSpot
    std::wstring monitor = L"main";    // NowPlayingMonitor: "main", "all" or one other monitor's id (widget::OtherMonitors)
    std::wstring floatMonitor;         // NowPlayingFloat: monitor id, then where in its work area (strip_place::FloatRect)
    int fx = 10000, fy = 10000;        // bottom-right corner until moved
    bool locked = false;               // NowPlayingLocked: the strip can't be dragged
    int along = -1;                    // NowPlayingAlong: kDragged's spot (strip_place::AlongFraction), -1 = none
} g_set;

std::wstring ReadString(const wchar_t* name) {
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return L"";
    return buf;
}
void WriteString(const wchar_t* name, const std::wstring& v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
int ReadDword(const wchar_t* name, int fallback) {
    DWORD v = 0, size = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS ? (int)v : fallback;
}
void WriteDword(const wchar_t* name, int v) {
    DWORD d = (DWORD)v;
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_DWORD, &d, sizeof(d));
}

void LoadSettings() {
    if (g_set.loaded) return;
    g_set.loaded = true;
    g_set.mode = std::clamp(ReadDword(L"NowPlayingSpot", kNextToLevels), 0, kModes - 1);
    std::wstring m = ReadString(L"NowPlayingMonitor");
    if (!m.empty()) g_set.monitor = m;
    g_set.locked = ReadDword(L"NowPlayingLocked", 0) != 0;
    g_set.along = std::min(ReadDword(L"NowPlayingAlong", -1), 10000);
    if (g_set.mode == kDragged && g_set.along < 0) g_set.mode = kNextToLevels;
    // "fx,fy,monitor id" (the id has no commas in it, but take the rest of the line anyway)
    std::wstring f = ReadString(L"NowPlayingFloat");
    size_t a = f.find(L','), b = a == std::wstring::npos ? a : f.find(L',', a + 1);
    if (b != std::wstring::npos) {
        g_set.fx = std::clamp(_wtoi(f.substr(0, a).c_str()), 0, 10000);
        g_set.fy = std::clamp(_wtoi(f.substr(a + 1, b - a - 1).c_str()), 0, 10000);
        g_set.floatMonitor = f.substr(b + 1);
    }
}
void SaveFloat() {
    WriteString(L"NowPlayingFloat", std::to_wstring(g_set.fx) + L"," + std::to_wstring(g_set.fy) + L"," + g_set.floatMonitor);
}

HINSTANCE g_inst;
HWND g_sink;  // message-only window: media notices and the timer
bool g_light;
bool g_enabled;
ULONGLONG g_noteUntil;  // show "Nothing playing" until then, so turning the strip on always shows something
media_session::Snapshot g_snap;

struct Rgb { int r, g, b; };

HFONT MakeFont(int px, int weight, const wchar_t* face, const wchar_t* fallback) {
    for (const wchar_t* f : { face, fallback }) {
        // Grayscale smoothing: the text is drawn as a coverage mask over the transparent taskbar.
        HFONT h = CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH, f);
        HDC dc = CreateCompatibleDC(nullptr);
        HGDIOBJ o = SelectObject(dc, h);
        wchar_t got[LF_FACESIZE] = {};
        GetTextFaceW(dc, LF_FACESIZE, got);
        SelectObject(dc, o);
        DeleteDC(dc);
        if (!_wcsicmp(got, f) || f == fallback) return h;
        DeleteObject(h);
    }
    return nullptr;
}

// Coverage (0..1) of pixel (x, y) by a rounded rectangle, anti-aliased at the corners.
double Cover(int x, int y, int x0, int y0, int w, int h, int r) {
    if (x < x0 || y < y0 || x >= x0 + w || y >= y0 + h) return 0;
    double dx = x < x0 + r ? x0 + r - (x + 0.5) : (x >= x0 + w - r ? (x + 0.5) - (x0 + w - r) : 0);
    double dy = y < y0 + r ? y0 + r - (y + 0.5) : (y >= y0 + h - r ? (y + 0.5) - (y0 + h - r) : 0);
    if (dx <= 0 || dy <= 0) return 1;
    return std::min(1.0, std::max(0.0, r - std::sqrt(dx * dx + dy * dy) + 0.5));
}

// Premultiplied BGRA canvas over the transparent taskbar.
struct Canvas {
    int w, h;
    std::vector<uint32_t> px;
    Canvas(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_, 0) {}
    // Source-over of a premultiplied colour (b, g, r, a in 0..255).
    void Over(int x, int y, double b, double g, double r, double a) {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
        uint32_t& p = px[(size_t)y * w + x];
        double k = 1 - a / 255.0;
        int nb = (int)std::lround(b + (p & 0xFF) * k), ng = (int)std::lround(g + ((p >> 8) & 0xFF) * k);
        int nr = (int)std::lround(r + ((p >> 16) & 0xFF) * k), na = (int)std::lround(a + (p >> 24) * k);
        p = (uint32_t)std::min(na, 255) << 24 | (uint32_t)std::min(nr, 255) << 16 | (uint32_t)std::min(ng, 255) << 8 | (uint32_t)std::min(nb, 255);
    }
    void Blend(int x, int y, Rgb c, double a) {  // a: 0..1
        a = std::min(a, 1.0) * 255;
        Over(x, y, c.b * a / 255, c.g * a / 255, c.r * a / 255, a);
    }
    void Round(int x0, int y0, int rw, int rh, int r, Rgb c, double a) {
        for (int y = y0; y < y0 + rh; y++)
            for (int x = x0; x < x0 + rw; x++) Blend(x, y, c, a * Cover(x, y, x0, y0, rw, rh, r));
    }
};

// The art (square, premultiplied BGRA) scaled down by area averaging into a rounded square.
void DrawArt(Canvas& cv, const media_session::Snapshot& s, int x0, int y0, int size, int radius) {
    const int n = s.artSize;
    for (int y = 0; y < size; y++) {
        double sy0 = (double)y * n / size, sy1 = (double)(y + 1) * n / size;
        for (int x = 0; x < size; x++) {
            double sx0 = (double)x * n / size, sx1 = (double)(x + 1) * n / size;
            double acc[4] = {}, wsum = 0;
            for (int yy = (int)sy0; yy < (int)std::ceil(sy1) && yy < n; yy++) {
                double wy = std::min(sy1, yy + 1.0) - std::max(sy0, (double)yy);
                for (int xx = (int)sx0; xx < (int)std::ceil(sx1) && xx < n; xx++) {
                    double wgt = wy * (std::min(sx1, xx + 1.0) - std::max(sx0, (double)xx));
                    uint32_t p = s.art[(size_t)yy * n + xx];
                    acc[0] += wgt * (p & 0xFF);
                    acc[1] += wgt * ((p >> 8) & 0xFF);
                    acc[2] += wgt * ((p >> 16) & 0xFF);
                    acc[3] += wgt * (p >> 24);
                    wsum += wgt;
                }
            }
            if (wsum <= 0) continue;
            double k = Cover(x0 + x, y0 + y, x0, y0, size, size, radius) / wsum;
            cv.Over(x0 + x, y0 + y, acc[0] * k, acc[1] * k, acc[2] * k, acc[3] * k);
        }
    }
}

// Text in `c`, laid out by DrawTextW in rectangle `r`: drawn white on black as a coverage mask, then blended.
void Text(Canvas& cv, const std::wstring& s, HFONT f, Rgb c, RECT r, UINT flags) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0 || s.empty()) return;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) { DeleteDC(dc); return; }
    HGDIOBJ ob = SelectObject(dc, bmp), of = SelectObject(dc, f);
    memset(bits, 0, (size_t)w * h * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    RECT local{ 0, 0, w, h };
    DrawTextW(dc, s.c_str(), (int)s.size(), &local, flags | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    GdiFlush();
    const auto* p = static_cast<const uint32_t*>(bits);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t v = p[(size_t)y * w + x];
            int cov = std::max({ (int)(v & 0xFF), (int)((v >> 8) & 0xFF), (int)((v >> 16) & 0xFF) });
            if (cov) cv.Blend(r.left + x, r.top + y, c, cov / 255.0);
        }
    SelectObject(dc, of);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}

int WindowDpi(HWND w) {
    UINT d = w ? GetDpiForWindow(w) : 0;
    return d ? (int)d : 96;
}

int MonitorDpi(HMONITOR mon) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn fn = [] {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        return shcore ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(shcore, "GetDpiForMonitor"))) : nullptr;
    }();
    UINT x = 0, y = 0;
    return fn && SUCCEEDED(fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &x, &y)) && x ? (int)x : 96;
}

// ---- the playing app's volume (speaker button, mouse wheel, tooltip) ---------------------------------------------
// The media source is matched to its app's audio sessions by process (app_volume::MatchMedia); without a match the
// speaker button is left out.
std::wstring g_volKey, g_volName;  // the matched app (app_volume key, shown name); "" = none
int g_volPct = -1;                 // its volume, 0..100
bool g_volMuted;
int g_volPending = -1;             // set by the wheel, shown until Windows reports it back
ULONGLONG g_volPendingUntil;
int g_wheelRemainder;

void MatchVolume() {
    app_volume::Snapshot v = app_volume::Get();
    int i = g_snap.active ? app_volume::MatchMedia(g_snap.appId, g_snap.app, v.apps) : -1;
    g_volKey = i >= 0 ? v.apps[(size_t)i].key : L"";
    g_volName = i >= 0 ? v.apps[(size_t)i].name : L"";
    g_volPct = i >= 0 ? app_volume::ToPercent(v.apps[(size_t)i].volume) : -1;
    g_volMuted = i >= 0 && v.apps[(size_t)i].muted;
    if (g_volPending >= 0 && (GetTickCount64() > g_volPendingUntil || g_volPending == g_volPct)) g_volPending = -1;
    if (g_volPending >= 0) g_volPct = g_volPending;
}

std::wstring VolumeTip() {
    std::wstring name = g_volName.empty() ? g_snap.app : g_volName;
    if (g_volMuted) return TF(L"{app}: muted", { { L"app", name } });
    return TF(L"{app} volume: {percent}%", { { L"app", name }, { L"percent", std::to_wstring(std::max(0, g_volPct)) } });
}

wchar_t VolumeGlyph() {
    return g_volMuted ? 0xE74F : g_volPct <= 0 ? 0xE992 : g_volPct < 34 ? 0xE993 : g_volPct < 67 ? 0xE994 : 0xE995;  // Mute, Volume0..3
}

// ---- layout ------------------------------------------------------------------------------------------------------
// The strip is a row of parts (a column on a left / right taskbar). Layout is kept apart from placement: Layout()
// sizes and arranges the parts for a shape, Place() / FloatTarget() decide where the whole strip goes.
//
// To add a control (e.g. a volume button): add a Part before kParts, give it a Spec in Layout(), draw it in
// Paint() and act on its click in Click(). Hit testing, hover and placement then pick it up on their own; parts
// that are buttons are listed in IsButton().
enum Part { kArt, kText, kPrev, kPlay, kNext, kVolume, kParts, kNone = -1 };  // kVolume: only while the playing app has sound
bool IsButton(int p) { return p == kPrev || p == kPlay || p == kNext || p == kVolume; }
// A button the source offers (greyed out otherwise).
bool ButtonEnabled(int p) {
    return p == kPrev ? g_snap.canPrevious : p == kNext ? g_snap.canNext : p == kPlay ? g_snap.canPlayPause : p == kVolume;
}

enum class Shape { Row, Column, Float };  // horizontal taskbar, left / right taskbar, floating window

struct Layout {
    Shape shape = Shape::Row;
    int dpi = 96;
    int w = 0, h = 0;
    bool message = false;  // "Nothing playing"
    bool on[kParts] = {};
    RECT part[kParts] = {};  // strip pixels
    bool operator==(const Layout& o) const {
        return shape == o.shape && dpi == o.dpi && w == o.w && h == o.h && message == o.message && on[kVolume] == o.on[kVolume];
    }
};

// `thickness`: the taskbar's height (Row) or width (Column); ignored for Float.
Layout MakeLayout(Shape shape, int dpi, int thickness, bool message) {
    auto px = [dpi](int v) { return MulDiv(v, dpi, 96); };
    Layout L;
    L.shape = shape;
    L.dpi = dpi;
    L.message = message;
    const bool column = shape == Shape::Column, floating = shape == Shape::Float;
    const int across = floating ? px(56) : thickness;
    // Each part's size along the strip and across it, and the space before it. Parts are centred across.
    struct Spec {
        bool on;
        int along, across, before;
    } spec[kParts];
    const int art = floating ? px(40) : std::clamp(across - px(column ? 12 : 10), px(16), px(36));
    spec[kArt] = { true, art, art, px(floating ? 8 : 4) };
    spec[kText] = { !column, px(message ? 110 : floating ? 170 : 150), across, px(8) };
    const int bAlong = px(column ? 28 : floating ? 32 : 30);
    const int bAcross = column ? across - px(8) : std::min(across - px(8), px(floating ? 36 : 32));
    for (int b : { kPrev, kPlay, kNext }) spec[b] = { !message, bAlong, bAcross, b == kPrev ? px(4) : 0 };
    spec[kVolume] = { !message && !g_volKey.empty(), bAlong, bAcross, 0 };
    const int trailing = px(floating ? 8 : column ? 4 : 2);
    int at = 0;
    for (int i = 0; i < kParts; i++) {
        if (!spec[i].on) continue;
        at += spec[i].before;
        int c = (across - spec[i].across) / 2;
        L.part[i] = column ? RECT{ c, at, c + spec[i].across, at + spec[i].along } : RECT{ at, c, at + spec[i].along, c + spec[i].across };
        L.on[i] = true;
        at += spec[i].along;
    }
    at += trailing;
    L.w = column ? across : at;
    L.h = column ? at : across;
    return L;
}

// ---- strips ------------------------------------------------------------------------------------------------------
// One strip per taskbar it is shown on, or a single floating one.
struct Strip {
    HWND bar = nullptr;  // the taskbar it is a child of; null for the floating window
    HWND wnd = nullptr;
    Layout layout;       // of the last paint, for hit testing
    bool painted = false;
    COLORREF accent = kNoAccent;  // floating: the accent colour it was painted with (kNoAccent: none)
    int hot = kNone, pressed = kNone;
    bool tracking = false;
    RECT placed{};  // where it was put (parent client coordinates for a taskbar strip, screen for the floating one)
    HWND tip = nullptr;  // the speaker button's tooltip
};
std::vector<Strip> g_strips;

// Dragging a strip. The floating one moves itself; a taskbar strip is a child of its taskbar and can't leave it,
// so a floating copy (g_ghost) follows the mouse instead and the strip stays put until the drop.
bool g_armed, g_dragging;
POINT g_downAt, g_grab;  // screen point pressed; cursor offset into the window
double g_grabFrac;       // where along the strip it was grabbed (0..1)
Strip g_ghost;           // the copy, while a taskbar strip is dragged

Strip* Find(HWND w) {
    for (auto& s : g_strips)
        if (s.wnd == w) return &s;
    return nullptr;
}

bool Wanted() { return g_enabled && (g_snap.active || GetTickCount64() < g_noteUntil); }

void Hide(Strip& s) {
    if (s.wnd && IsWindowVisible(s.wnd)) ShowWindow(s.wnd, SW_HIDE);
    s.hot = s.pressed = kNone;
    s.placed = RECT{};
}

struct Colors {
    Rgb fg, sub, off, plate;  // plate: hover highlight and the art placeholder
    bool background = false;  // floating: its own rounded background
    Rgb bg{}, border{};
};

// Taskbar colours, like the battery strip: dark text on a light taskbar, light text on a dark one. The floating
// strip draws its own background: the taskbar's accent colour while Windows shows it there, else light / dark.
Colors ColorsFor(const Strip& s, COLORREF accent) {
    bool light = g_light;
    Colors c;
    if (!s.bar) {
        c.background = true;
        if (accent != kNoAccent) {
            c.bg = { GetRValue(accent), GetGValue(accent), GetBValue(accent) };
            light = 0.2126 * c.bg.r + 0.7152 * c.bg.g + 0.0722 * c.bg.b > 150;
        } else {
            c.bg = light ? Rgb{ 243, 243, 243 } : Rgb{ 32, 32, 32 };
        }
        c.border = light ? Rgb{ 0, 0, 0 } : Rgb{ 255, 255, 255 };
    }
    c.fg = light ? Rgb{ 0, 0, 0 } : Rgb{ 255, 255, 255 };
    c.sub = light ? Rgb{ 70, 70, 70 } : Rgb{ 200, 200, 200 };
    c.off = light ? Rgb{ 160, 160, 160 } : Rgb{ 110, 110, 110 };
    c.plate = light ? Rgb{ 0, 0, 0 } : Rgb{ 255, 255, 255 };
    return c;
}

COLORREF CurrentAccent() {
    COLORREF c;
    return widget::AccentColor(c) ? c : kNoAccent;
}

// The tooltip over the speaker button with the level: made with the strip, follows the button and the level.
void UpdateTip(Strip& s) {
    if (&s == &g_ghost) return;
    const bool on = s.layout.on[kVolume];
    if (!s.tip && !on) return;
    if (!s.tip) {
        s.tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0,
                                nullptr, nullptr, g_inst, nullptr);
        if (!s.tip) return;
        TTTOOLINFOW ti{ sizeof(ti) };
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = s.wnd;
        ti.uId = 1;
        ti.lpszText = const_cast<wchar_t*>(L"");
        SendMessageW(s.tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
    std::wstring text = on ? VolumeTip() : L"";
    TTTOOLINFOW ti{ sizeof(ti) };
    ti.hwnd = s.wnd;
    ti.uId = 1;
    ti.rect = on ? s.layout.part[kVolume] : RECT{};
    SendMessageW(s.tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    ti.lpszText = const_cast<wchar_t*>(text.c_str());
    SendMessageW(s.tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

void DestroyStrip(Strip& s) {
    if (s.tip) { DestroyWindow(s.tip); s.tip = nullptr; }
    if (s.wnd && IsWindow(s.wnd)) DestroyWindow(s.wnd);
}

// Draws the strip's layout into its layered window (size only; Move() places it).
void Paint(Strip& s, const Layout& L) {
    const int W = L.w, H = L.h;
    auto px = [&](int v) { return MulDiv(v, L.dpi, 96); };
    s.accent = s.bar ? kNoAccent : CurrentAccent();
    const Colors col = ColorsFor(s, s.accent);
    Canvas cv(W, H);
    if (col.background) {
        cv.Round(0, 0, W, H, px(8), col.border, 0.14);
        cv.Round(1, 1, W - 2, H - 2, px(8) - 1, col.bg, 0.97);
    } else {
        // Nearly invisible fill so the whole strip takes the mouse (fully transparent pixels let clicks through).
        for (auto& p : cv.px) p = 0x01000000u;
    }
    HFONT icons = MakeFont(px(14), FW_NORMAL, L"Segoe Fluent Icons", L"Segoe MDL2 Assets");
    HFONT bigIcon = MakeFont(px(18), FW_NORMAL, L"Segoe Fluent Icons", L"Segoe MDL2 Assets");
    HFONT title = MakeFont(px(12), FW_SEMIBOLD, L"Segoe UI Variable Text", L"Segoe UI");
    HFONT body = MakeFont(px(11), FW_NORMAL, L"Segoe UI Variable Text", L"Segoe UI");
    const double plateA = g_light && !col.background ? 0.08 : 0.12;
    for (int i = 0; i < kParts; i++) {
        if (!L.on[i]) continue;
        const RECT r = L.part[i];
        const int pw = r.right - r.left, ph = r.bottom - r.top;
        switch (i) {
            case kArt:
                if (!L.message && g_snap.artSize > 0) {
                    DrawArt(cv, g_snap, r.left, r.top, pw, px(4));
                } else {
                    cv.Round(r.left, r.top, pw, ph, px(4), col.plate, plateA);
                    Text(cv, std::wstring(1, (wchar_t)0xEC4F), L.message ? icons : bigIcon, col.sub, r, DT_CENTER | DT_VCENTER);  // MusicNote
                }
                break;
            case kText:
                if (L.message) {
                    Text(cv, T(L"Nothing playing"), body, col.sub, r, DT_LEFT | DT_VCENTER);
                } else {
                    // title over artist (or the app when there is no artist), centred as a pair
                    const int lineT = px(16), lineB = px(15);
                    const int ty = r.top + (ph - lineT - lineB) / 2;
                    std::wstring second = g_snap.artist.empty() ? g_snap.app : g_snap.artist;
                    Text(cv, g_snap.title.empty() ? g_snap.app : g_snap.title, title, col.fg, RECT{ r.left, ty, r.right, ty + lineT }, DT_LEFT | DT_TOP);
                    Text(cv, second, body, col.sub, RECT{ r.left, ty + lineT, r.right, ty + lineT + lineB }, DT_LEFT | DT_TOP);
                }
                break;
            case kPrev:
            case kPlay:
            case kNext:
            case kVolume: {
                // Previous, Pause / Play, Next, the playing app's volume
                const wchar_t glyph = i == kPrev ? 0xE892 : i == kNext ? 0xE893 : i == kVolume ? VolumeGlyph() : (wchar_t)(g_snap.playing ? 0xE769 : 0xE768);
                const bool on = ButtonEnabled(i);
                if (on && (s.hot == i || s.pressed == i))
                    cv.Round(r.left, r.top, pw, ph, px(4), col.plate, s.pressed == i ? plateA * 0.6 : plateA + 0.02);
                Text(cv, std::wstring(1, glyph), icons, on ? col.fg : col.off, r, DT_CENTER | DT_VCENTER);
                break;
            }
        }
    }
    for (HFONT f : { icons, bigIcon, title, body }) DeleteObject(f);

    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB };
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        memcpy(bits, cv.px.data(), (size_t)W * H * 4);
        HGDIOBJ ob = SelectObject(mem, bmp);
        SIZE sz{ W, H };
        POINT src{ 0, 0 };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(s.wnd, screen, nullptr, &sz, mem, &src, 0, &bf, ULW_ALPHA);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        s.layout = L;
        s.painted = true;
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    UpdateTip(s);
}

// Puts the painted strip at (x, y) in its parent (the taskbar's client area, or the screen) and shows it.
void Move(Strip& s, int x, int y) {
    const int w = s.layout.w, h = s.layout.h;
    RECT want{ x, y, x + w, y + h };
    // Above the taskbar's own content (sibling windows); the floating strip stays topmost.
    bool covered = s.bar && widget::CoveredByOthers(s.wnd);
    if (!covered && IsWindowVisible(s.wnd) && EqualRect(&want, &s.placed)) return;
    SetWindowPos(s.wnd, s.bar ? HWND_TOP : HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    s.placed = want;
}

// ---- floating position -------------------------------------------------------------------------------------------

struct MonitorEntry {
    HMONITOR mon;
    std::wstring id;
};
std::vector<MonitorEntry> Monitors() {
    std::vector<MonitorEntry> out;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
        reinterpret_cast<std::vector<MonitorEntry>*>(lp)->push_back({ m, widget::MonitorIdOf(m) });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

// The monitor the floating strip was saved on, or the main one when that monitor is gone.
HMONITOR FloatMonitor() {
    if (!g_set.floatMonitor.empty()) {
        auto mons = Monitors();
        std::vector<std::wstring> ids;
        for (const auto& m : mons) ids.push_back(m.id);
        int i = widget::FindMonitor(ids, g_set.floatMonitor);
        if (i >= 0) return mons[i].mon;
    }
    return MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
}

strip_place::Rect WorkArea(HMONITOR mon) {
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    return { mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom };
}

int FloatMargin(int dpi) { return MulDiv(12, dpi, 96); }

// Saves where the floating strip is now: its monitor and its place in that monitor's work area.
void SaveFloatPosition(const Strip& s) {
    RECT r{};
    if (!GetWindowRect(s.wnd, &r)) return;
    HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    strip_place::FloatFractions(WorkArea(mon), r.right - r.left, r.bottom - r.top, FloatMargin(s.layout.dpi), r.left, r.top,
                                g_set.fx, g_set.fy);
    g_set.floatMonitor = widget::MonitorIdOf(mon);
    SaveFloat();
}

// ---- placing -----------------------------------------------------------------------------------------------------

// Lays out, paints (when something changed or `repaint`) and places one strip, or hides it.
void Update(Strip& s, bool repaint) {
    if (!s.wnd || !IsWindow(s.wnd)) return;
    if (!Wanted()) { Hide(s); return; }
    const bool message = !g_snap.active;
    if (!s.bar) {
        if (g_dragging) {  // the mouse places it; only redraw
            if (repaint || s.layout.message != message) Paint(s, MakeLayout(Shape::Float, s.layout.dpi, 0, message));
            return;
        }
        HMONITOR mon = FloatMonitor();
        Layout L = MakeLayout(Shape::Float, MonitorDpi(mon), 0, message);
        if (!s.painted || repaint || !(L == s.layout) || s.accent != CurrentAccent()) Paint(s, L);
        if (!s.painted) { Hide(s); return; }
        strip_place::Rect r = strip_place::FloatRect(WorkArea(mon), L.w, L.h, FloatMargin(L.dpi), g_set.fx, g_set.fy);
        Move(s, r.left, r.top);
        return;
    }
    strip_place::Taskbar t;
    RECT client{};
    if (!widget::ReadTaskbar(s.bar, t) || !GetClientRect(s.bar, &client) || client.right <= 0 || client.bottom <= 0) {
        Hide(s);
        return;
    }
    const int dpi = WindowDpi(s.bar);
    Layout L = MakeLayout(t.vertical ? Shape::Column : Shape::Row, dpi, t.vertical ? client.right : client.bottom, message);
    strip_place::Rect r;
    const int length = t.vertical ? L.h : L.w, thickness = t.vertical ? L.w : L.h, gap = MulDiv(4, dpi, 96);
    const bool placed = g_set.mode == kDragged && g_set.along >= 0
                            ? strip_place::PlaceNear(t, strip_place::AlongCentre(t, g_set.along), length, thickness, gap, r)
                            : strip_place::Place(t, (strip_place::Spot)std::min(g_set.mode, (int)kCentre), length, thickness, gap, r);
    if (!placed) {
        Hide(s);  // no room at the chosen spot: never cover a task button or another widget
        return;
    }
    if (!s.painted || repaint || !(L == s.layout)) Paint(s, L);
    if (!s.painted) { Hide(s); return; }
    // In a right-to-left taskbar client x runs from the right edge, so the strip's screen right edge is its client left.
    POINT p{ t.rtl ? r.right : r.left, r.top };
    ScreenToClient(s.bar, &p);
    Move(s, p.x, p.y);
}

// The taskbars that should show the strip ({ nullptr } = the floating window).
std::vector<HWND> WantedBars() {
    if (g_set.mode == kFloat) return { nullptr };
    std::vector<HWND> out;
    HWND main = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (g_set.monitor == L"all") {
        if (main) out.push_back(main);
        for (HWND b : widget::OtherTaskbars()) out.push_back(b);
        return out;
    }
    if (g_set.monitor != L"main") {
        std::vector<HWND> others = widget::OtherTaskbars();
        std::vector<std::wstring> ids;
        for (HWND b : others) ids.push_back(widget::TaskbarMonitorId(b));
        int i = widget::FindMonitor(ids, g_set.monitor);
        if (i >= 0) return { others[i] };
    }
    if (main) out.push_back(main);  // the main taskbar, also while the chosen monitor is not connected
    return out;
}

// Keeps one strip per wanted taskbar: creates them (again after an Explorer restart, which takes the old ones
// with it), and removes the ones no longer wanted.
void Sync() {
    std::vector<HWND> bars = WantedBars();
    for (auto it = g_strips.begin(); it != g_strips.end();) {
        bool keep = std::find(bars.begin(), bars.end(), it->bar) != bars.end() && it->wnd && IsWindow(it->wnd) &&
                    (!it->bar || (IsWindow(it->bar) && GetParent(it->wnd) == it->bar));
        if (keep) { ++it; continue; }
        DestroyStrip(*it);
        it = g_strips.erase(it);
    }
    std::vector<HWND> measured;
    for (HWND b : bars) {
        if (b) measured.push_back(b);
        if (std::any_of(g_strips.begin(), g_strips.end(), [b](const Strip& s) { return s.bar == b; })) continue;
        Strip s;
        s.bar = b;
        s.wnd = b ? CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, kClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, b, nullptr, g_inst, nullptr)
                  : CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, 0, 0, 1, 1,
                                    nullptr, nullptr, g_inst, nullptr);
        if (s.wnd) g_strips.push_back(s);
    }
    widget::MeasureTaskbars(measured);
}

void UpdateAll(bool repaint) {
    if (!g_enabled) return;
    MatchVolume();
    Sync();
    for (auto& s : g_strips) Update(s, repaint);
}

void DestroyGhost();

void DestroyAll() {
    std::vector<Strip> strips;
    strips.swap(g_strips);
    for (auto& s : strips) DestroyStrip(s);
    widget::MeasureTaskbars({});
    g_armed = g_dragging = false;
    DestroyGhost();
}

// ---- input -------------------------------------------------------------------------------------------------------

int ButtonAt(const Strip& s, POINT p) {
    for (int i = 0; i < kParts; i++)
        if (IsButton(i) && s.layout.on[i] && PtInRect(&s.layout.part[i], p)) return ButtonEnabled(i) ? i : kNone;
    return kNone;
}

// True over a button the source offers, or a greyed one (which must not start a drag either).
bool OverButton(const Strip& s, POINT p) {
    for (int i = 0; i < kParts; i++)
        if (IsButton(i) && s.layout.on[i] && PtInRect(&s.layout.part[i], p)) return true;
    return false;
}

void Click(const Strip& s, int part) {
    if (part == kVolume) {  // a slider for the playing app, next to the button
        RECT r = s.layout.part[kVolume];
        MapWindowPoints(s.wnd, nullptr, reinterpret_cast<POINT*>(&r), 2);
        volume_popup::ToggleApp(g_inst, g_volKey, r);
    } else if (part == kPrev) media_session::Send(media_session::Command::Previous);
    else if (part == kNext) media_session::Send(media_session::Command::Next);
    else if (part == kPlay) media_session::Send(media_session::Command::PlayPause);
}

bool CanDrag(const Strip&) { return !g_set.locked; }

// The taskbar under `pt` that can show the strip: the main one or another monitor's; null over the desktop.
HWND TaskbarAt(POINT pt) {
    std::vector<HWND> bars = widget::OtherTaskbars();
    bars.insert(bars.begin(), FindWindowW(L"Shell_TrayWnd", nullptr));
    for (HWND b : bars) {
        RECT r{};
        if (b && IsWindowVisible(b) && GetWindowRect(b, &r) && PtInRect(&r, pt)) return b;
    }
    return nullptr;
}

void DestroyGhost() {
    DestroyStrip(g_ghost);
    g_ghost = Strip{};
}

// The floating copy under the mouse, at the DPI of the monitor it is on, held where the strip was grabbed.
void MoveGhost(POINT c) {
    if (!g_ghost.wnd) return;
    const int dpi = MonitorDpi(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST));
    if (!g_ghost.painted || g_ghost.layout.dpi != dpi) Paint(g_ghost, MakeLayout(Shape::Float, dpi, 0, !g_snap.active));
    if (!g_ghost.painted) return;
    int x = c.x - (int)std::lround(g_grabFrac * g_ghost.layout.w), y = c.y - g_ghost.layout.h / 2;
    SetWindowPos(g_ghost.wnd, HWND_TOPMOST, x, y, g_ghost.layout.w, g_ghost.layout.h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void BeginDrag(Strip& s) {
    g_dragging = true;
    const bool column = s.layout.shape == Shape::Column;
    const int len = column ? s.layout.h : s.layout.w;
    g_grabFrac = len > 0 ? std::clamp((double)(column ? g_grab.y : g_grab.x) / len, 0.0, 1.0) : 0.5;
    if (!s.bar) return;
    DestroyGhost();
    g_ghost.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP,
                                  0, 0, 1, 1, nullptr, nullptr, g_inst, nullptr);
    POINT c;
    GetCursorPos(&c);
    MoveGhost(c);
}

// Moves the floating strip with the mouse, kept inside the work area of the monitor under the cursor.
void DragTo(Strip& s, POINT cursor) {
    if (s.bar) { MoveGhost(cursor); return; }
    RECT r{};
    GetWindowRect(s.wnd, &r);
    int w = r.right - r.left, h = r.bottom - r.top;
    strip_place::Rect work = WorkArea(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST));
    int x = std::clamp((int)(cursor.x - g_grab.x), work.left, std::max(work.left, work.right - w));
    int y = std::clamp((int)(cursor.y - g_grab.y), work.top, std::max(work.top, work.bottom - h));
    SetWindowPos(s.wnd, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    s.placed = RECT{ x, y, x + w, y + h };
}

// Puts the strip on taskbar `bar` where it was let go at `c` (kDragged). Dropped on another taskbar than its own, it
// moves to that monitor.
void DropOnTaskbar(const Strip& s, HWND bar, POINT c) {
    RECT br{};
    GetWindowRect(bar, &br);
    strip_place::Taskbar t;
    t.bar = { br.left, br.top, br.right, br.bottom };
    t.vertical = br.bottom - br.top > br.right - br.left;
    // The grabbed point stays under the mouse; moved between a horizontal and a vertical shape, it centres on it.
    const bool fromColumn = s.layout.shape == Shape::Column;
    const int len = fromColumn ? s.layout.h : s.layout.w, along = t.vertical ? c.y : c.x;
    int centre = t.vertical == fromColumn ? along + (int)std::lround((0.5 - g_grabFrac) * len) : along;
    // Save the spot it snaps to (beside the battery strip when dropped on it), not the raw drop point: it then stays
    // there, instead of jumping onto the drop point whenever the battery strip moves or changes size.
    strip_place::Taskbar bars;
    RECT client{};
    if (widget::ReadTaskbar(bar, bars) && GetClientRect(bar, &client)) {
        const int dpi = WindowDpi(bar);
        Layout L = MakeLayout(t.vertical ? Shape::Column : Shape::Row, dpi, t.vertical ? client.right : client.bottom, !g_snap.active);
        int snapped = 0;
        if (strip_place::DropCentre(bars, {}, 0, centre, t.vertical ? L.h : L.w, t.vertical ? L.w : L.h, MulDiv(4, dpi, 96), snapped))
            centre = snapped;
    }
    g_set.along = strip_place::AlongFraction(t, centre);
    WriteDword(L"NowPlayingAlong", g_set.along);
    g_set.mode = kDragged;
    WriteDword(L"NowPlayingSpot", g_set.mode);
    if (bar != s.bar) {
        g_set.monitor = bar == FindWindowW(L"Shell_TrayWnd", nullptr) ? L"main" : widget::TaskbarMonitorId(bar);
        WriteString(L"NowPlayingMonitor", g_set.monitor);
    }
}

// Ends a drag. `commit`: the button was let go; otherwise the capture was taken away (the floating strip keeps
// where it got to, a taskbar strip stays put). Over a taskbar the strip goes into it; a taskbar strip let go over
// the desktop floats there. Strips that change are re-created from the sink window, not inside their own messages.
void EndDrag(Strip& s, bool commit) {
    bool moved = g_dragging;
    g_armed = g_dragging = false;
    if (!moved) return;
    POINT c{};
    HWND bar = commit && GetCursorPos(&c) ? TaskbarAt(c) : nullptr;
    if (bar) {
        DropOnTaskbar(s, bar, c);
        DestroyGhost();
        PostMessageW(g_sink, WM_REPLACE, 0, 0);
    } else if (!s.bar) {
        SaveFloatPosition(s);
        Update(s, false);  // settles at the saved spot, at the new monitor's DPI
    } else if (commit && g_ghost.wnd && g_ghost.painted) {
        RECT r{};
        GetWindowRect(g_ghost.wnd, &r);
        HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
        strip_place::FloatFractions(WorkArea(mon), r.right - r.left, r.bottom - r.top, FloatMargin(g_ghost.layout.dpi), r.left, r.top,
                                    g_set.fx, g_set.fy);
        g_set.floatMonitor = widget::MonitorIdOf(mon);
        SaveFloat();
        g_set.mode = kFloat;
        WriteDword(L"NowPlayingSpot", g_set.mode);
        DestroyGhost();
        PostMessageW(g_sink, WM_REPLACE, 0, 0);
    } else {
        DestroyGhost();
    }
}

LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    Strip* s = Find(h);
    if (!s) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && CanDrag(*s)) {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(h, &p);
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(OverButton(*s, p) ? 32512 : 32646)));  // IDC_ARROW / IDC_SIZEALL
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            POINT p{ (short)LOWORD(lp), (short)HIWORD(lp) };
            if (g_armed) {
                POINT c;
                GetCursorPos(&c);
                if (!g_dragging && (abs(c.x - g_downAt.x) > GetSystemMetrics(SM_CXDRAG) || abs(c.y - g_downAt.y) > GetSystemMetrics(SM_CYDRAG)))
                    BeginDrag(*s);
                if (g_dragging) DragTo(*s, c);
                return 0;
            }
            if (!s->tracking) {
                TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 };
                s->tracking = TrackMouseEvent(&t) != FALSE;
            }
            int hot = ButtonAt(*s, p);
            if (hot != s->hot) {
                s->hot = hot;
                Paint(*s, s->layout);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            s->tracking = false;
            if (s->hot != kNone) {
                s->hot = kNone;
                Paint(*s, s->layout);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT p{ (short)LOWORD(lp), (short)HIWORD(lp) };
            s->pressed = ButtonAt(*s, p);
            if (s->pressed != kNone) {
                SetCapture(h);
                Paint(*s, s->layout);
            } else if (CanDrag(*s) && !OverButton(*s, p)) {
                // Drag by the art or the empty area (only once the mouse moves, so a click does nothing).
                RECT r{};
                GetWindowRect(h, &r);
                GetCursorPos(&g_downAt);
                g_grab = POINT{ g_downAt.x - r.left, g_downAt.y - r.top };
                g_armed = true;
                SetCapture(h);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            POINT p{ (short)LOWORD(lp), (short)HIWORD(lp) };
            int b = s->pressed;  // read first: ReleaseCapture sends WM_CAPTURECHANGED, which clears it
            bool drag = g_armed;
            if (drag) EndDrag(*s, true);
            ReleaseCapture();
            s = Find(h);
            if (!s) return 0;
            s->pressed = kNone;
            if (b != kNone) {
                if (ButtonAt(*s, p) == b) Click(*s, b);
                Paint(*s, s->layout);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            s->pressed = kNone;
            if (g_armed) EndDrag(*s, false);  // capture taken away mid-drag
            return 0;
        case WM_DPICHANGED:  // the floating strip reached a monitor with another scale: redraw at its DPI
            if (!s->bar) {
                Paint(*s, MakeLayout(Shape::Float, HIWORD(wp) ? HIWORD(wp) : 96, 0, !g_snap.active));
                if (g_dragging) {  // keep the grab point inside the resized strip
                    g_grab.x = std::min<LONG>(g_grab.x, s->layout.w - 1);
                    g_grab.y = std::min<LONG>(g_grab.y, s->layout.h - 1);
                }
            }
            return 0;
        case WM_MOUSEWHEEL:  // the playing app's volume, anywhere over the strip
            if (!g_volKey.empty() && g_volPct >= 0) {
                int pct = app_volume::ApplyWheel(g_volPct, GET_WHEEL_DELTA_WPARAM(wp), g_wheelRemainder);
                if (pct != g_volPct) {
                    app_volume::SetVolume(g_volKey, app_volume::ToScalar(pct));
                    g_volPending = pct;
                    g_volPendingUntil = GetTickCount64() + 1500;
                    UpdateAll(true);
                }
            }
            return 0;
        case WM_DISPLAYCHANGE:  // resolution or monitors changed: back to the saved spot, on screen
            if (!s->bar && !g_dragging) Update(*s, false);
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Receives the snapshot notices: a message-only window, so they keep arriving while the strips are hidden or
// being re-created after an Explorer restart. Its timer follows the taskbars once a second.
LRESULT CALLBACK SinkProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MEDIA) {
        g_snap = media_session::Get();
        UpdateAll(true);
        return 0;
    }
    if (msg == WM_APPVOL) {  // another app's level changed, or apps came and went: redraw only if the playing app's did
        std::wstring key = g_volKey;
        int pct = g_volPct;
        bool muted = g_volMuted;
        MatchVolume();
        if (key != g_volKey || pct != g_volPct || muted != g_volMuted) UpdateAll(true);
        return 0;
    }
    if (msg == WM_REPLACE) {
        UpdateAll(true);
        return 0;
    }
    if (msg == WM_TIMER && wp == kTimer) {
        UpdateAll(false);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---- menu --------------------------------------------------------------------------------------------------------

// Command offsets from the menu's first id.
enum MenuCmd : UINT {
    // kCmdMode (now_playing.h) + Mode
    kCmdMain = now_playing::kCmdBars, kCmdAll, kCmdGone,  // which taskbars
    kCmdMonitor = 16,                 // + index into g_menuMonitors (up to 32)
};
UINT g_menuFirst;
std::vector<widget::MonitorOption> g_menuMonitors;

void Apply() {
    if (!g_enabled) return;
    // Switching between the taskbar and the floating window re-creates the strip.
    UpdateAll(true);
}

}  // namespace

namespace now_playing {

void Enable(HINSTANCE inst, bool lightTheme, bool announce) {
    g_light = lightTheme;
    if (g_enabled) return;
    LoadSettings();
    g_inst = inst;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));  // IDC_ARROW
        wc.lpszClassName = kClass;
        WNDCLASSEXW sink{ sizeof(sink) };
        sink.lpfnWndProc = SinkProc;
        sink.hInstance = inst;
        sink.lpszClassName = L"WirelessBatteryNowPlayingSink";
        registered = RegisterClassExW(&wc) != 0 && RegisterClassExW(&sink) != 0;
    }
    if (!g_sink) g_sink = CreateWindowExW(0, L"WirelessBatteryNowPlayingSink", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    if (!g_sink) return;
    g_enabled = true;
    g_noteUntil = announce ? GetTickCount64() + kNoteMs : 0;
    g_snap = media_session::Snapshot{};
    SetTimer(g_sink, kTimer, 1000, nullptr);
    media_session::Start(g_sink, WM_MEDIA);
    app_volume::Subscribe(g_sink, WM_APPVOL);
    UpdateAll(true);
}

void Disable() {
    if (!g_enabled) return;
    g_enabled = false;
    media_session::Stop();
    app_volume::Unsubscribe(g_sink);
    if (g_sink) KillTimer(g_sink, kTimer);
    DestroyAll();
    g_snap = media_session::Snapshot{};
}

bool Enabled() { return g_enabled; }

void SetLightTheme(bool light) {
    if (g_light == light) return;
    g_light = light;
    UpdateAll(true);
}

void AddMenu(HMENU parent, UINT firstId) {
    LoadSettings();
    g_menuFirst = firstId;
    HMENU sub = CreatePopupMenu();
    const UINT on = g_enabled ? 0 : MF_GRAYED;
    const wchar_t* modes[kModes] = { L"Next to the battery levels", L"At the left end of the taskbar", L"Next to the taskbar apps",
                                     L"Centred in the free space", L"Float on the desktop", L"Where you dragged it" };
    for (int i = 0; i < kModes; i++) {
        if (i == kFloat) AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        if (i == kDragged && g_set.along < 0) continue;  // offered once it has been dragged onto a taskbar
        AppendMenuW(sub, MF_STRING | on, firstId + kCmdMode + i, T(modes[i]));
    }
    CheckMenuRadioItem(sub, firstId + kCmdMode, firstId + kCmdMode + kModes - 1, firstId + kCmdMode + g_set.mode, MF_BYCOMMAND);

    // Which taskbars, with more than one monitor (or a chosen one that is unplugged).
    g_menuMonitors = widget::OtherMonitors();
    if (g_menuMonitors.size() > 32) g_menuMonitors.resize(32);
    const bool specific = g_set.monitor != L"main" && g_set.monitor != L"all";
    if (!g_menuMonitors.empty() || specific) {
        const UINT f = MF_STRING | (g_enabled && g_set.mode != kFloat ? 0 : MF_GRAYED);
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, f, firstId + kCmdMain, T(L"Main taskbar"));
        UINT checked = g_set.monitor == L"all" ? kCmdAll : kCmdMain;
        std::vector<std::wstring> ids;
        for (const auto& m : g_menuMonitors) ids.push_back(m.id);
        int chosen = specific ? widget::FindMonitor(ids, g_set.monitor) : -1;
        for (UINT i = 0; i < g_menuMonitors.size(); i++) {
            AppendMenuW(sub, f, firstId + kCmdMonitor + i, TF(L"{monitor} only", { { L"monitor", g_menuMonitors[i].label } }).c_str());
            if ((int)i == chosen) checked = kCmdMonitor + i;
        }
        if (specific && chosen < 0) {  // unplugged: the main taskbar shows the strip meanwhile
            AppendMenuW(sub, MF_STRING | MF_GRAYED, firstId + kCmdGone, T(L"Chosen monitor (not connected, shown on main)"));
            checked = kCmdGone;
        }
        AppendMenuW(sub, f, firstId + kCmdAll, T(L"Every taskbar"));
        CheckMenuRadioItem(sub, firstId + kCmdMain, firstId + kCmdMonitor + 31, firstId + checked, MF_BYCOMMAND);
    }

    const UINT movedOn = g_enabled && (g_set.mode == kFloat || g_set.mode == kDragged) ? 0 : MF_GRAYED;
    AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub, MF_STRING | on | (g_set.locked ? MF_CHECKED : 0), firstId + kCmdLock, T(L"Lock position"));
    AppendMenuW(sub, MF_STRING | movedOn, firstId + kCmdReset, T(L"Reset position"));
    AppendMenuW(parent, MF_POPUP | on, (UINT_PTR)sub, T(L"Now Playing position"));
}

bool Command(UINT cmd) {
    if (!g_menuFirst || cmd < g_menuFirst || cmd >= g_menuFirst + kMenuIds) return false;
    LoadSettings();
    const UINT c = cmd - g_menuFirst;
    if (c >= kCmdMode && c < kCmdMode + kModes) {
        if (c - kCmdMode == kDragged && g_set.along < 0) return true;
        g_set.mode = (int)(c - kCmdMode);
        WriteDword(L"NowPlayingSpot", g_set.mode);
    } else if (c == kCmdMain || c == kCmdAll) {
        g_set.monitor = c == kCmdMain ? L"main" : L"all";
        WriteString(L"NowPlayingMonitor", g_set.monitor);
    } else if (c >= kCmdMonitor && c < kCmdMonitor + g_menuMonitors.size()) {
        g_set.monitor = g_menuMonitors[c - kCmdMonitor].id;
        WriteString(L"NowPlayingMonitor", g_set.monitor);
    } else if (c == kCmdLock) {
        g_set.locked = !g_set.locked;
        WriteDword(L"NowPlayingLocked", g_set.locked);
    } else if (c == kCmdReset) {  // floating: back to the bottom-right corner of the main monitor; dragged: next to the levels
        if (g_set.mode == kDragged) {
            g_set.mode = kNextToLevels;
            WriteDword(L"NowPlayingSpot", g_set.mode);
        } else {
            g_set.fx = g_set.fy = 10000;
            g_set.floatMonitor.clear();
            SaveFloat();
        }
    }
    Apply();
    return true;
}

}  // namespace now_playing
