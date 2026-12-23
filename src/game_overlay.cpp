// The game overlay window (game_overlay.h): a layered, click-through, never-activated, always-on-top popup of our own
// process. Rendered with GDI into a premultiplied 32-bit bitmap (UpdateLayeredWindow), checked twice a second while on.
#include "game_overlay.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>

#include <commdlg.h>
#include <dwmapi.h>
#include <tlhelp32.h>

#include <unordered_map>
#include <unordered_set>

#include "i18n.h"

namespace game_overlay {
namespace {

constexpr wchar_t kClass[] = L"KrispyGameOverlay";
constexpr wchar_t kOrderProp[] = L"KrispyOverlayOrder";    // order + 1, so 0 means "not set"
constexpr wchar_t kCornerProp[] = L"KrispyOverlayCorner";  // corner + 1
constexpr const wchar_t* kSettingsKey = L"Software\\WirelessBattery";
constexpr UINT_PTR kTimer = 1;
constexpr UINT kTickMs = 500;
constexpr ULONGLONG kPreviewMs = 6000;
constexpr ULONGLONG kMoveMs = 20000;  // move mode ends this long after it starts or after the last drop
constexpr INT_PTR kPlacedCorner = 100;  // kCornerProp of an overlay at a dragged position: nothing stacks under it

static_assert(M_MOVE < kMenuIds, "game_overlay::kMenuIds is too small");

HINSTANCE g_inst;
int g_order;
std::wstring g_reg;
Settings g_set;
UINT g_firstId;
HWND g_wnd;
std::vector<Line> g_lines;
Look g_look;
ULONGLONG g_previewUntil;
bool g_timer;
unsigned g_iconColor = overlay_model::kAutoColor;  // <regValue>IconColor: 0xRRGGBB, or kAutoColor (the app's own)
overlay_model::Place g_place;  // <regValue>Position: where it was dragged to, or none (the corner)

// Move mode: the overlay takes the mouse (no longer click-through) so it can be dragged; right-click or a pause ends it.
bool g_moving, g_dragging;
ULONGLONG g_moveUntil;

// The rendered plate, kept until the lines, the settings or the DPI change.
bool g_dirty = true;
UINT g_dpi;
HDC g_memDc;
HBITMAP g_bmp, g_oldBmp;
int g_w, g_h;
bool g_shown;
POINT g_pos{ LONG_MIN, LONG_MIN };

UINT MonitorDpi(HMONITOR m) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static HMODULE shcore = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static Fn get = shcore ? (Fn)(void*)GetProcAddress(shcore, "GetDpiForMonitor") : nullptr;
    UINT x = 96, y = 96;
    if (!get || FAILED(get(m, 0 /*MDT_EFFECTIVE_DPI*/, &x, &y))) return GetDpiForSystem();
    return x;
}

// ---- recognising games: names only, never a handle to a game's process ----------------------------------------

// Process id -> program file name (lower case), from Windows' process list: CreateToolhelp32Snapshot lists the names
// and ids of running programs without opening any of them. Refreshed when a window of an unknown process shows up.
std::unordered_map<DWORD, std::wstring> g_exeNames;
ULONGLONG g_exeNamesAt;

void RefreshExeNames() {
    g_exeNamesAt = GetTickCount64();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    g_exeNames.clear();
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        g_exeNames[pe.th32ProcessID] = overlay_model::Lower(pe.szExeFile);
    CloseHandle(snap);
}

const std::wstring& ExeOf(DWORD pid) {
    static const std::wstring none;
    auto it = g_exeNames.find(pid);
    if (it == g_exeNames.end() && GetTickCount64() - g_exeNamesAt > 1000) {
        RefreshExeNames();
        it = g_exeNames.find(pid);
    }
    return it == g_exeNames.end() ? none : it->second;
}

// The games Windows itself has detected on this PC (HKCU\System\GameConfigStore\Children\*\MatchedExeFullPath: the
// list Game Bar and Game Mode use), by file name. Re-read every few minutes for newly installed games.
std::unordered_set<std::wstring> g_windowsGames;
ULONGLONG g_windowsGamesAt;

void RefreshWindowsGames() {
    g_windowsGamesAt = GetTickCount64();
    g_windowsGames.clear();
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"System\\GameConfigStore\\Children", 0, KEY_READ, &root) != ERROR_SUCCESS) return;
    wchar_t sub[128];
    for (DWORD i = 0;; i++) {
        DWORD len = ARRAYSIZE(sub);
        if (RegEnumKeyExW(root, i, sub, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t path[MAX_PATH * 2] = {};
        DWORD size = sizeof(path);
        if (RegGetValueW(root, sub, L"MatchedExeFullPath", RRF_RT_REG_SZ, nullptr, path, &size) == ERROR_SUCCESS && path[0])
            g_windowsGames.insert(overlay_model::ExeName(path));
    }
    RegCloseKey(root);
}

bool IsGame(const std::wstring& exe, const wchar_t* cls) {
    if (exe.empty() || overlay_model::LauncherExe(exe)) return false;
    if (g_windowsGamesAt == 0 || GetTickCount64() - g_windowsGamesAt > 5 * 60 * 1000) RefreshWindowsGames();
    return overlay_model::KnownGameExe(exe) || g_windowsGames.count(exe) || overlay_model::GameEngineClass(cls);
}

// The windows on screen from the top down, as overlay_model::FindGameArea reads them. Read for each: its class,
// styles, rectangles, whether it is cloaked, and its program's name from the process list: no process is ever opened.
BOOL CALLBACK CollectWindow(HWND w, LPARAM lp) {
    auto& out = *reinterpret_cast<std::vector<overlay_model::ZWindow>*>(lp);
    if (!IsWindowVisible(w) || IsIconic(w)) return TRUE;
    const LONG ex = GetWindowLongW(w, GWL_EXSTYLE), style = GetWindowLongW(w, GWL_STYLE);
    // Click-through windows (other overlays: Steam, Discord, NVIDIA, ours) cover the screen without hiding anything.
    if (ex & WS_EX_TRANSPARENT) return TRUE;
    if ((ex & WS_EX_TOOLWINDOW) && (ex & WS_EX_NOACTIVATE)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;
    BOOL cloaked = FALSE;  // UWP windows parked on another virtual desktop, or suspended
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
    RECT r;
    if (!GetWindowRect(w, &r) || r.right <= r.left || r.bottom <= r.top) return TRUE;
    wchar_t cls[64] = {};
    GetClassNameW(w, cls, ARRAYSIZE(cls));
    overlay_model::ZWindow z{ { r.left, r.top, r.right, r.bottom },
                              // A maximized window with a title bar also reaches past the screen edges; borderless games have none.
                              (style & WS_CAPTION) != WS_CAPTION && !overlay_model::IgnoredFullscreenClass(cls) };
    if (IsGame(ExeOf(pid), cls)) {
        RECT c;
        POINT tl{ 0, 0 };
        if (GetClientRect(w, &c) && ClientToScreen(w, &tl)) {
            z.game = true;
            z.client = { tl.x, tl.y, tl.x + c.right, tl.y + c.bottom };
        }
    }
    out.push_back(z);
    return TRUE;
}

overlay_model::Rect ToRect(const RECT& r) { return { r.left, r.top, r.right, r.bottom }; }

BOOL CALLBACK CollectMonitor(HMONITOR m, HDC, LPRECT, LPARAM lp) {
    reinterpret_cast<std::vector<HMONITOR>*>(lp)->push_back(m);
    return TRUE;
}

// The monitor whose game the overlay goes over, and the part of it showing the game (`area`: the whole monitor for a
// full-screen game, the game's window otherwise), or null to stay hidden. The game keeps its overlay while it is in
// view, also when another window has the focus (Chrome on the second monitor); the focused window's monitor first.
// Where a game is in view on `m` (see FindGameArea), as a RECT.
bool GameAreaOn(const std::vector<overlay_model::ZWindow>& zorder, HMONITOR m, RECT& area) {
    MONITORINFO mi{ sizeof(mi) };
    overlay_model::Rect a{};
    if (!GetMonitorInfoW(m, &mi) || !overlay_model::FindGameArea(zorder, ToRect(mi.rcMonitor), a)) return false;
    area = RECT{ a.left, a.top, a.right, a.bottom };
    return true;
}

HMONITOR Target(RECT& area) {
    const bool forced = GetTickCount64() < g_previewUntil || g_moving;
    if (g_lines.empty() || (!g_set.on && !forced)) return nullptr;
    HWND fg = GetForegroundWindow();
    HMONITOR fgMon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) : nullptr;
    // While it is being moved it stays on the monitor it was dragged to.
    if (g_moving && g_shown) fgMon = MonitorFromWindow(g_wnd, MONITOR_DEFAULTTONEAREST);
    const bool always = g_set.when == When::Always;
    if (always || forced) {
        HMONITOR m = fgMon ? fgMon : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(mi) };
        if (!GetMonitorInfoW(m, &mi)) return nullptr;
        area = mi.rcMonitor;
        if (!always) {  // previewing or moving over a game: in the game's picture, as it will be shown
            std::vector<overlay_model::ZWindow> zorder;
            EnumWindows(CollectWindow, (LPARAM)&zorder);
            GameAreaOn(zorder, m, area);
        }
        return m;
    }
    std::vector<overlay_model::ZWindow> zorder;
    EnumWindows(CollectWindow, (LPARAM)&zorder);
    std::vector<HMONITOR> monitors;
    EnumDisplayMonitors(nullptr, nullptr, CollectMonitor, (LPARAM)&monitors);
    if (fgMon) {
        auto it = std::find(monitors.begin(), monitors.end(), fgMon);
        if (it != monitors.end()) std::rotate(monitors.begin(), it, it + 1);
    }
    for (HMONITOR m : monitors)
        if (GameAreaOn(zorder, m, area)) return m;
    return nullptr;
}

void FreeBitmap() {
    if (g_memDc) {
        SelectObject(g_memDc, g_oldBmp);
        DeleteDC(g_memDc);
        g_memDc = nullptr;
    }
    if (g_bmp) DeleteObject(g_bmp);
    g_bmp = nullptr;
}

HBITMAP MakeDib(HDC dc, int w, int h, uint32_t** bits) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void**)bits, nullptr, 0);
}

HFONT GlyphFont(int px) {
    HFONT f = CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe Fluent Icons");
    HDC dc = CreateCompatibleDC(nullptr);
    HGDIOBJ old = SelectObject(dc, f);
    wchar_t face[LF_FACESIZE] = {};
    GetTextFaceW(dc, LF_FACESIZE, face);
    SelectObject(dc, old);
    DeleteDC(dc);
    if (!wcscmp(face, L"Segoe Fluent Icons")) return f;
    DeleteObject(f);  // Windows 10: the older icon font has the same code points
    return CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe MDL2 Assets");
}

// Draws the lines into g_bmp at `dpi`: a rounded dark plate at the chosen opacity with solid text on it.
void Render(UINT dpi) {
    FreeBitmap();
    g_dirty = false;
    g_dpi = dpi;
    if (g_look) {
        std::vector<Line> lines = g_lines;
        if (g_iconColor != overlay_model::kAutoColor)
            for (Line& l : lines) l.glyphColor = RGB((g_iconColor >> 16) & 0xFF, (g_iconColor >> 8) & 0xFF, g_iconColor & 0xFF);
        const int opacity = g_set.opacity == 0 ? 0 : std::clamp(g_set.opacity, overlay_model::kMinOpacity, 100);
        const Picture p = g_look(lines, { dpi / 96.0f, g_set.size, opacity, g_moving });
        uint32_t* bits = nullptr;
        if (p.w > 0 && p.h > 0 && p.px.size() == (size_t)p.w * p.h) g_bmp = MakeDib(nullptr, p.w, p.h, &bits);
        if (g_bmp) {
            std::copy(p.px.begin(), p.px.end(), bits);
            g_w = p.w, g_h = p.h;
            g_memDc = CreateCompatibleDC(nullptr);
            g_oldBmp = (HBITMAP)SelectObject(g_memDc, g_bmp);
            return;
        }
    }
    static const double kSizes[] = { 0.85, 1.0, 1.3 };
    const double s = dpi / 96.0 * kSizes[std::clamp(g_set.size, 0, 2)];
    auto px = [&](double v) { return (int)std::lround(v * s); };
    const int padX = px(11), padY = px(7), lineH = px(22), glyphW = px(24), maxText = px(340), radius = px(8);

    // While moving: a hint under the lines, on a blue plate so move mode is unmistakable.
    std::vector<Line> lines = g_lines;
    if (g_moving) lines.push_back(Line{ 0xE7C2, T(L"Drag to move, right-click when done"), RGB(235, 235, 235), RGB(235, 235, 235) });

    HFONT text = CreateFontW(-px(14), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    HFONT glyph = GlyphFont(px(15));
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HGDIOBJ oldFont = SelectObject(dc, text);
    bool anyGlyph = false;
    int textW = 0;
    for (const Line& l : lines) {
        anyGlyph |= l.glyph != 0;
        RECT r{ 0, 0, maxText, lineH };
        DrawTextW(dc, l.text.c_str(), (int)l.text.size(), &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        textW = std::max(textW, (int)std::min<LONG>(r.right, maxText));
    }
    g_w = padX * 2 + (anyGlyph ? glyphW : 0) + textW;
    g_h = padY * 2 + lineH * (int)lines.size();

    // Two passes with the same layout: white on black gives each pixel's text coverage, the colours on black give
    // the text's colour already weighted by that coverage.
    uint32_t *mask = nullptr, *color = nullptr;
    HBITMAP maskBmp = MakeDib(screen, g_w, g_h, &mask);
    g_bmp = MakeDib(screen, g_w, g_h, &color);
    if (!maskBmp || !g_bmp) {
        if (maskBmp) DeleteObject(maskBmp);
        FreeBitmap();
        SelectObject(dc, oldFont);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        DeleteObject(text);
        DeleteObject(glyph);
        g_w = g_h = 0;
        return;
    }
    SetBkMode(dc, TRANSPARENT);
    for (int pass = 0; pass < 2; pass++) {
        HGDIOBJ oldBmp = SelectObject(dc, pass ? g_bmp : maskBmp);
        std::fill(pass ? color : mask, (pass ? color : mask) + (size_t)g_w * g_h, 0u);
        GdiFlush();
        int y = padY;
        for (const Line& l : lines) {
            int x = padX;
            if (anyGlyph) {
                if (l.glyph) {
                    SelectObject(dc, glyph);
                    const COLORREF gc = g_iconColor == overlay_model::kAutoColor
                                            ? l.glyphColor
                                            : RGB((g_iconColor >> 16) & 0xFF, (g_iconColor >> 8) & 0xFF, g_iconColor & 0xFF);
                    SetTextColor(dc, pass ? gc : RGB(255, 255, 255));
                    RECT g{ x, y, x + glyphW - px(6), y + lineH };
                    DrawTextW(dc, &l.glyph, 1, &g, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
                }
                x += glyphW;
            }
            SelectObject(dc, text);
            SetTextColor(dc, pass ? l.color : RGB(255, 255, 255));
            RECT t{ x, y, x + textW, y + lineH };
            DrawTextW(dc, l.text.c_str(), (int)l.text.size(), &t, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            y += lineH;
        }
        GdiFlush();
        SelectObject(dc, oldBmp);
    }

    // Compose: the plate (rounded, antialiased corners) under the text, premultiplied for ULW_ALPHA. With no
    // background, a thin dark outline around the text and icons instead, so they stay readable over a bright game.
    const bool noPlate = g_set.opacity == 0 && !g_moving;
    const int plateA = g_moving ? 235 : noPlate ? 0 : std::clamp(g_set.opacity, overlay_model::kMinOpacity, 100) * 255 / 100;
    const int bgR = g_moving ? 0 : noPlate ? 0 : 18, bgG = g_moving ? 84 : noPlate ? 0 : 18, bgB = g_moving ? 166 : noPlate ? 0 : 22;
    std::vector<uint8_t> outline;
    if (noPlate) {  // the text coverage, spread by about a pixel (more at high DPI)
        const int rr = std::max(1, px(1.4));
        outline.assign((size_t)g_w * g_h, 0);
        for (int y = 0; y < g_h; y++)
            for (int x = 0; x < g_w; x++) {
                int best = 0;
                for (int oy = std::max(0, y - rr); oy <= std::min(g_h - 1, y + rr) && best < 255; oy++)
                    for (int ox = std::max(0, x - rr); ox <= std::min(g_w - 1, x + rr); ox++)
                        best = std::max(best, (int)((mask[(size_t)oy * g_w + ox] >> 8) & 0xFF));
                outline[(size_t)y * g_w + x] = (uint8_t)(best * 210 / 255);
            }
    }
    for (int y = 0; y < g_h; y++) {
        for (int x = 0; x < g_w; x++) {
            int bgA;
            if (noPlate) {
                bgA = outline[(size_t)y * g_w + x];
            } else {
                // Coverage of the rounded rectangle at this pixel's centre.
                double cx = x + 0.5, cy = y + 0.5, cov = 1;
                double dx = cx < radius ? radius - cx : cx > g_w - radius ? cx - (g_w - radius) : 0;
                double dy = cy < radius ? radius - cy : cy > g_h - radius ? cy - (g_h - radius) : 0;
                if (dx > 0 && dy > 0) cov = std::clamp(radius - std::sqrt(dx * dx + dy * dy) + 0.5, 0.0, 1.0);
                bgA = (int)(plateA * cov);
            }
            const uint32_t m = mask[(size_t)y * g_w + x], c = color[(size_t)y * g_w + x];
            const int k = (int)((m >> 8) & 0xFF);  // coverage (grayscale antialiasing: R = G = B)
            const int under = bgA * (255 - k) / 255;  // the plate's share showing through
            int a = k + under;
            int r = (int)((c >> 16) & 0xFF) + bgR * under / 255;
            int g = (int)((c >> 8) & 0xFF) + bgG * under / 255;
            int b = (int)(c & 0xFF) + bgB * under / 255;
            r = std::min(r, a), g = std::min(g, a), b = std::min(b, a);
            color[(size_t)y * g_w + x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    DeleteObject(maskBmp);
    SelectObject(dc, oldFont);
    DeleteDC(dc);
    DeleteObject(text);
    DeleteObject(glyph);
    g_memDc = CreateCompatibleDC(screen);
    g_oldBmp = (HBITMAP)SelectObject(g_memDc, g_bmp);
    ReleaseDC(nullptr, screen);
}

// Height of the other Krispy apps' overlays above this one in the same corner of the same monitor.
int StackOffset(HMONITOR mon, const MONITORINFO& mi, int gap) {
    std::vector<overlay_model::Peer> peers;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, kClass, nullptr)) != nullptr;) {
        if (w == g_wnd || !IsWindowVisible(w)) continue;
        int order = (int)(INT_PTR)GetPropW(w, kOrderProp) - 1, corner = (int)(INT_PTR)GetPropW(w, kCornerProp) - 1;
        RECT r;
        if (order < 0 || corner < 0 || !GetWindowRect(w, &r) || MonitorFromWindow(w, MONITOR_DEFAULTTONULL) != mon) continue;
        peers.push_back({ order, (Corner)corner, mi.rcMonitor.left, mi.rcMonitor.top, (int)(r.bottom - r.top) });
    }
    return overlay_model::StackOffset(peers, g_order, g_set.corner, mi.rcMonitor.left, mi.rcMonitor.top, gap);
}

void Hide() {
    if (g_wnd && g_shown) ShowWindow(g_wnd, SW_HIDE);
    g_shown = false;
}

void UpdateTimer() {
    const bool want = g_wnd && (g_set.on || g_moving || GetTickCount64() < g_previewUntil);
    if (want && !g_timer) SetTimer(g_wnd, kTimer, kTickMs, nullptr);
    else if (!want && g_timer) KillTimer(g_wnd, kTimer);
    g_timer = want;
}

void EndMove();

void Tick() {
    if (g_moving && !g_dragging && GetTickCount64() > g_moveUntil) EndMove();
    UpdateTimer();
    if (g_dragging) return;  // Windows is moving it: leave it where the mouse puts it
    RECT area{};
    HMONITOR mon = Target(area);
    MONITORINFO mi{ sizeof(mi) };
    if (!mon || !GetMonitorInfoW(mon, &mi)) { Hide(); return; }
    const UINT dpi = MonitorDpi(mon);
    const bool rendered = g_dirty || dpi != g_dpi || !g_memDc;
    if (rendered) Render(dpi);
    if (!g_memDc || g_w <= 0) { Hide(); return; }
    const int margin = MulDiv(14, (int)dpi, 96);
    POINT pos;
    // In the corner of the game's picture: the screen's for a full-screen game, its window's otherwise.
    if (overlay_model::HasPlace(g_place)) {  // where it was dragged to, the same relative spot in this picture
        pos.x = overlay_model::PlaceAt(area.left, area.right - area.left, g_w, g_place.x);
        pos.y = overlay_model::PlaceAt(area.top, area.bottom - area.top, g_h, g_place.y);
    } else {
        pos.x = g_set.corner == Corner::TopLeft ? area.left + margin : area.right - margin - g_w;
        pos.y = area.top + margin + StackOffset(mon, mi, MulDiv(6, (int)dpi, 96));
    }
    if (rendered || !g_shown || pos.x != g_pos.x || pos.y != g_pos.y) {
        SIZE size{ g_w, g_h };
        POINT zero{ 0, 0 };
        BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        UpdateLayeredWindow(g_wnd, nullptr, &pos, &size, g_memDc, &zero, 0, &bf, ULW_ALPHA);
        g_pos = pos;
    }
    // Stay above the game (which may make itself topmost too) without ever taking focus.
    SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    g_shown = true;
}

void SavePlace() {
    const std::wstring name = g_reg + L"Position";
    if (!overlay_model::HasPlace(g_place)) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name.c_str());
        return;
    }
    DWORD v = overlay_model::EncodePlace(g_place);
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name.c_str(), REG_DWORD, &v, sizeof(v));
}

overlay_model::Place LoadPlace() {
    overlay_model::Place p;
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, (g_reg + L"Position").c_str(), RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
        overlay_model::DecodePlace(v, p);
    return p;
}

void SetCornerProp() {
    SetPropW(g_wnd, kCornerProp,
             (HANDLE)(overlay_model::HasPlace(g_place) ? kPlacedCorner : (INT_PTR)((int)g_set.corner + 1)));
}

void SetClickThrough(bool through) {
    const LONG ex = GetWindowLongW(g_wnd, GWL_EXSTYLE);
    SetWindowLongW(g_wnd, GWL_EXSTYLE, through ? ex | WS_EX_TRANSPARENT : ex & ~WS_EX_TRANSPARENT);
}

void StartMove() {
    if (!g_wnd) return;
    g_moving = true;
    g_moveUntil = GetTickCount64() + kMoveMs;
    SetClickThrough(false);
    g_dirty = true;
    UpdateTimer();
    Tick();
}

void EndMove() {
    if (!g_moving) return;
    g_moving = g_dragging = false;
    if (g_wnd) SetClickThrough(true);
    g_dirty = true;
    UpdateTimer();
    if (g_timer) Tick();
    else Hide();  // off and not previewing
}

// Dropped after a drag: keep the spot as a place in the game's picture (or the monitor) it was dropped on.
void Dropped() {
    RECT r;
    if (!g_wnd || !GetWindowRect(g_wnd, &r)) return;
    HMONITOR m = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(m, &mi)) return;
    RECT area = mi.rcMonitor;
    if (g_set.when != When::Always) {
        std::vector<overlay_model::ZWindow> zorder;
        EnumWindows(CollectWindow, (LPARAM)&zorder);
        GameAreaOn(zorder, m, area);
    }
    g_place.x = overlay_model::FractionOf(r.left, area.left, area.right - area.left, r.right - r.left);
    g_place.y = overlay_model::FractionOf(r.top, area.top, area.bottom - area.top, r.bottom - r.top);
    SavePlace();
    SetCornerProp();
    g_pos = POINT{ r.left, r.top };
    g_moveUntil = GetTickCount64() + kMoveMs;  // more time to adjust it
    Tick();
}

LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kTimer) Tick();
            return 0;
        // Click-through, except in move mode: then the whole overlay is a handle Windows drags by.
        case WM_NCHITTEST: return g_moving ? HTCAPTION : HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_SETCURSOR:
            if (!g_moving) break;
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return TRUE;
        case WM_ENTERSIZEMOVE:
            g_dragging = true;
            return 0;
        case WM_EXITSIZEMOVE:
            g_dragging = false;
            Dropped();
            return 0;
        case WM_NCRBUTTONUP:
        case WM_NCLBUTTONDBLCLK:
            if (!g_moving) break;
            EndMove();
            return 0;
        case WM_NCRBUTTONDOWN:
            if (g_moving) return 0;  // no window menu
            break;
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            g_dirty = true;
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void ApplyWindowSettings() {
    if (!g_wnd) return;
    SetCornerProp();
    // WDA_EXCLUDEFROMCAPTURE (Windows 10 2004 and later): shown on screen, left out of captures and streams.
    SetWindowDisplayAffinity(g_wnd, g_set.hideFromCapture ? 0x11 : WDA_NONE);
    g_dirty = true;
    UpdateTimer();
    Tick();
}

void Save() {
    DWORD v = overlay_model::Encode(g_set);
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, g_reg.c_str(), REG_DWORD, &v, sizeof(v));
}

Settings Load() {
    Settings s;
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, g_reg.c_str(), RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS)
        overlay_model::Decode(v, s);
    return s;
}

std::wstring ColorValue() { return g_reg + L"IconColor"; }

unsigned LoadIconColor() {
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, ColorValue().c_str(), RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS ||
        v > 0xFFFFFF)
        return overlay_model::kAutoColor;
    return v;
}

void SaveIconColor(unsigned color) {
    g_iconColor = color;
    if (color == overlay_model::kAutoColor) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, ColorValue().c_str());
        return;
    }
    DWORD v = color;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, ColorValue().c_str(), REG_DWORD, &v, sizeof(v));
}

// Windows' colour picker (comdlg32, loaded on first use so apps that never open it don't link it).
bool PickColor(unsigned& color) {
    using Fn = BOOL(WINAPI*)(LPCHOOSECOLORW);
    static HMODULE dlg = LoadLibraryExW(L"comdlg32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static Fn choose = dlg ? (Fn)(void*)GetProcAddress(dlg, "ChooseColorW") : nullptr;
    if (!choose) return false;
    static COLORREF custom[16] = {};
    const unsigned start = color == overlay_model::kAutoColor ? 0xF0F0F0 : color;
    CHOOSECOLORW cc{ sizeof(cc) };
    cc.hwndOwner = GetForegroundWindow();
    cc.rgbResult = RGB((start >> 16) & 0xFF, (start >> 8) & 0xFF, start & 0xFF);
    cc.lpCustColors = custom;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!choose(&cc)) return false;
    color = ((unsigned)GetRValue(cc.rgbResult) << 16) | ((unsigned)GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult);
    return true;
}

}  // namespace

void Init(HINSTANCE inst, int order, const wchar_t* regValue) {
    g_inst = inst;
    g_order = order;
    g_reg = regValue;
    g_set = Load();
    g_iconColor = LoadIconColor();
    g_place = LoadPlace();
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP,
                            0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    if (!g_wnd) return;
    SetPropW(g_wnd, kOrderProp, (HANDLE)(INT_PTR)(order + 1));
    ApplyWindowSettings();
}

void Shutdown() {
    g_moving = g_dragging = false;
    if (g_wnd) {
        RemovePropW(g_wnd, kOrderProp);
        RemovePropW(g_wnd, kCornerProp);
        DestroyWindow(g_wnd);
    }
    g_wnd = nullptr;
    g_timer = false;
    g_shown = false;
    FreeBitmap();
}

const Settings& Current() { return g_set; }

void Reload() {
    Settings s = Load();
    const unsigned color = LoadIconColor();
    const overlay_model::Place place = LoadPlace();
    if (s == g_set && color == g_iconColor && place.x == g_place.x && place.y == g_place.y) return;
    g_set = s;
    g_iconColor = color;
    g_place = place;
    ApplyWindowSettings();
}

void SetLook(Look look) { g_look = look; }

void Redraw() {
    g_dirty = true;
    if (g_timer) Tick();
}

void SetLines(const std::vector<Line>& lines) {
    auto same = [](const Line& a, const Line& b) {
        return a.glyph == b.glyph && a.text == b.text && a.color == b.color && a.glyphColor == b.glyphColor &&
               a.icon == b.icon && a.right == b.right;
    };
    if (lines.size() == g_lines.size() && std::equal(lines.begin(), lines.end(), g_lines.begin(), same)) return;
    g_lines = lines;
    g_dirty = true;
    if (g_timer) Tick();
}

HMENU AddMenu(HMENU parent, UINT firstId) {
    g_firstId = firstId;
    HMENU m = CreatePopupMenu();
    auto add = [&](UINT id, const wchar_t* label, bool checked, bool enabled = true) {
        AppendMenuW(m, MF_STRING | (checked ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), firstId + id, label);
    };
    const bool on = g_set.on;
    // The switch everything else depends on: bold, so it is not mistaken for the preview.
    add(M_ON, on ? T(L"Show over games (on)") : T(L"Show over games (off: click to turn on)"), on);
    SetMenuDefaultItem(m, firstId + M_ON, FALSE);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    add(M_TOP_LEFT, T(L"Top left corner"), false, on);
    add(M_TOP_RIGHT, T(L"Top right corner"), false, on);
    const bool placed = overlay_model::HasPlace(g_place);
    if (!placed)
        CheckMenuRadioItem(m, firstId + M_TOP_LEFT, firstId + M_TOP_RIGHT,
                           firstId + (g_set.corner == Corner::TopLeft ? M_TOP_LEFT : M_TOP_RIGHT), MF_BYCOMMAND);
    add(M_MOVE, placed ? T(L"Moved by you (click to move again)") : T(L"Move it anywhere (drag it)..."), placed);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    add(M_FULLSCREEN, T(L"Only over full-screen games"), false, on);
    add(M_ALWAYS, T(L"Always on top"), false, on);
    CheckMenuRadioItem(m, firstId + M_FULLSCREEN, firstId + M_ALWAYS,
                       firstId + (g_set.when == When::Always ? M_ALWAYS : M_FULLSCREEN), MF_BYCOMMAND);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    const wchar_t* sizes[] = { T(L"Small"), T(L"Normal"), T(L"Large") };
    for (UINT i = 0; i < 3; i++) add(M_SIZE_FIRST + i, sizes[i], false, on);
    CheckMenuRadioItem(m, firstId + M_SIZE_FIRST, firstId + M_SIZE_FIRST + 2, firstId + M_SIZE_FIRST + std::clamp(g_set.size, 0, 2), MF_BYCOMMAND);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    {   // Background transparency: 0% solid .. 90% in steps of 10, and 100% = no background (an outline only)
        HMENU bg = CreatePopupMenu();
        const int now = overlay_model::Transparency(g_set.opacity);
        UINT checked = 0;
        for (UINT i = 0; i < overlay_model::kTransparencyCount; i++) {
            const int t = overlay_model::kTransparencies[i];
            std::wstring label = std::to_wstring(t) + L"%";
            if (t == 0) label += std::wstring(L" (") + T(L"solid") + L")";
            else if (t == 100) label += std::wstring(L" (") + T(L"no background, outline only") + L")";
            AppendMenuW(bg, MF_STRING, firstId + M_OPACITY_FIRST + i, label.c_str());
            if (t == now) checked = firstId + M_OPACITY_FIRST + i;
        }
        if (checked) CheckMenuRadioItem(bg, firstId + M_OPACITY_FIRST, firstId + M_OPACITY_FIRST + overlay_model::kTransparencyCount - 1, checked, MF_BYCOMMAND);
        const std::wstring title = TF(L"Background transparency ({percent}%)", { { L"percent", std::to_wstring(now) } });
        AppendMenuW(m, MF_POPUP | (on ? 0 : MF_GRAYED), (UINT_PTR)bg, title.c_str());
    }
    {   // Icon colour: the app's own colours, a preset, or any colour
        HMENU col = CreatePopupMenu();
        const wchar_t* names[] = { T(L"White"), T(L"Red"), T(L"Orange"), T(L"Yellow"), T(L"Green"), T(L"Blue"), T(L"Teal"), T(L"Purple"), T(L"Pink") };
        static_assert(ARRAYSIZE(names) == overlay_model::kIconColorCount, "one name per kIconColors entry");
        AppendMenuW(col, MF_STRING, firstId + M_COLOR_AUTO, T(L"Automatic (green while charging, red when low)"));
        AppendMenuW(col, MF_SEPARATOR, 0, nullptr);
        UINT pick = g_iconColor == overlay_model::kAutoColor ? firstId + M_COLOR_AUTO : firstId + M_COLOR_CUSTOM;
        for (UINT i = 0; i < overlay_model::kIconColorCount; i++) {
            AppendMenuW(col, MF_STRING, firstId + M_COLOR_FIRST + i, names[i]);
            if (overlay_model::kIconColors[i] == g_iconColor) pick = firstId + M_COLOR_FIRST + i;
        }
        AppendMenuW(col, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(col, MF_STRING, firstId + M_COLOR_CUSTOM, T(L"Custom colour..."));
        CheckMenuRadioItem(col, firstId + M_COLOR_AUTO, firstId + M_COLOR_CUSTOM, pick, MF_BYCOMMAND);
        AppendMenuW(m, MF_POPUP | (on ? 0 : MF_GRAYED), (UINT_PTR)col, T(L"Icon colour"));
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    add(M_HIDE_CAPTURE, T(L"Hide from screenshots and streams"), g_set.hideFromCapture, on);
    add(M_PREVIEW, on ? T(L"Preview for a few seconds") : T(L"Preview for a few seconds (stays off)"), false);
    AppendMenuW(parent, MF_POPUP, (UINT_PTR)m, T(L"Game overlay"));
    return m;
}

bool Command(UINT cmd) {
    if (cmd < g_firstId || cmd >= g_firstId + kMenuIds || !g_firstId) return false;
    Run(cmd - g_firstId);
    return true;
}

bool Placed() { return overlay_model::HasPlace(g_place); }
unsigned IconColor() { return g_iconColor; }

void Run(UINT c) {
    if (c == M_PREVIEW) {
        g_previewUntil = GetTickCount64() + kPreviewMs;
        g_dirty = true;
        UpdateTimer();
        Tick();
        return;
    }
    if (c == M_MOVE) {
        StartMove();
        return;
    }
    if (c == M_TOP_LEFT || c == M_TOP_RIGHT) {  // back in a corner: the dragged spot is forgotten
        g_place = {};
        SavePlace();
    }
    if (c == M_ON) g_set.on = !g_set.on;
    else if (c == M_TOP_LEFT) g_set.corner = Corner::TopLeft;
    else if (c == M_TOP_RIGHT) g_set.corner = Corner::TopRight;
    else if (c == M_FULLSCREEN) g_set.when = When::Fullscreen;
    else if (c == M_ALWAYS) g_set.when = When::Always;
    else if (c >= M_SIZE_FIRST && c < M_SIZE_FIRST + 3) g_set.size = (int)(c - M_SIZE_FIRST);
    else if (c >= M_OPACITY_FIRST && c < M_OPACITY_FIRST + overlay_model::kTransparencyCount)
        g_set.opacity = 100 - overlay_model::kTransparencies[c - M_OPACITY_FIRST];
    else if (c >= M_COLOR_AUTO && c <= M_COLOR_CUSTOM) {
        unsigned color = g_iconColor;
        if (c == M_COLOR_AUTO) color = overlay_model::kAutoColor;
        else if (c < M_COLOR_CUSTOM) color = overlay_model::kIconColors[c - M_COLOR_FIRST];
        else if (!PickColor(color)) return;
        SaveIconColor(color);
        g_dirty = true;
        g_previewUntil = GetTickCount64() + kPreviewMs;  // show the new colour
        UpdateTimer();
        Tick();
        return;
    }
    else if (c == M_HIDE_CAPTURE) g_set.hideFromCapture = !g_set.hideFromCapture;
    else return;
    // Turned on or changed from the menu: show it for a moment so the corner and look can be seen without a game.
    if (g_set.on) g_previewUntil = GetTickCount64() + kPreviewMs;
    Save();
    ApplyWindowSettings();
}

}  // namespace game_overlay
