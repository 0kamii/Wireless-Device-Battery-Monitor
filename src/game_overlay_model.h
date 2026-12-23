#pragma once
// The game overlay's logic that needs no Windows: its settings as one registry DWORD, when it shows, and where it
// stacks under the other apps' overlays in the same corner. Header-only and free of windows.h so
// tests/game_overlay_test.cpp can check it on its own. The window itself is game_overlay.cpp.
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

namespace overlay_model {

enum class Corner { TopLeft = 0, TopRight = 1 };
enum class When { Fullscreen = 0, Always = 1 };  // over a full-screen window only, or always on top

struct Settings {
    bool on = false;          // off by default: an app shows nothing over games until asked to
    Corner corner = Corner::TopRight;
    When when = When::Fullscreen;
    int size = 1;             // 0 small, 1 normal, 2 large
    int opacity = 80;         // the plate's opacity in percent (the text stays solid), 10..100, or 0 for none
    bool hideFromCapture = false;  // left out of screenshots, recordings and streams (OBS, Discord, Game Bar)
    bool operator==(const Settings& o) const {
        return on == o.on && corner == o.corner && when == o.when && size == o.size && opacity == o.opacity &&
               hideFromCapture == o.hideFromCapture;
    }
};

// The background's transparency choices in percent (the stored opacity is 100 minus it): 0 solid .. 90, and 100 = no
// background (opacity 0: only a thin dark outline around the text and icons).
constexpr int kTransparencies[] = { 0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 };
constexpr int kTransparencyCount = 11;
constexpr int kMinOpacity = 10;  // the most transparent plate short of none

// The transparency shown in the menu for a stored opacity, to the nearest step (older settings saved 55).
inline int Transparency(int opacity) {
    if (opacity <= 0) return 100;
    int t = 100 - opacity;
    t = (t + 5) / 10 * 10;
    return t > 90 ? 90 : t < 0 ? 0 : t;
}

// Icon colour presets (0xRRGGBB) for the "Icon colour" submenu; "Automatic" and "Custom colour..." are separate.
constexpr unsigned kIconColors[] = { 0xF0F0F0, 0xE81123, 0xF7630C, 0xFFB900, 0x16C60C, 0x0078D4, 0x00B7C3, 0x8E44AD, 0xE3008C };
constexpr int kIconColorCount = 9;
constexpr unsigned kAutoColor = 0xFFFFFFFFu;  // the app's own colours (green while charging, red when low...)

// Registry DWORD: bit 0 on, bit 1 top right, bit 2 always, bits 4..5 size, bit 6 hide from capture,
// bits 8..15 opacity. Unknown bits: not ours (Decode returns false and the defaults stay).
inline unsigned long Encode(const Settings& s) {
    return (s.on ? 1ul : 0ul) | (s.corner == Corner::TopRight ? 2ul : 0ul) | (s.when == When::Always ? 4ul : 0ul) |
           ((unsigned long)(s.size & 3) << 4) | (s.hideFromCapture ? 0x40ul : 0ul) | ((unsigned long)(s.opacity & 0xFF) << 8);
}

inline bool Decode(unsigned long v, Settings& out) {
    if (v & 0xFFFF0088ul) return false;
    Settings s;
    s.on = (v & 1) != 0;
    s.corner = (v & 2) ? Corner::TopRight : Corner::TopLeft;
    s.when = (v & 4) ? When::Always : When::Fullscreen;
    s.size = (int)((v >> 4) & 3);
    s.hideFromCapture = (v & 0x40) != 0;
    s.opacity = (int)((v >> 8) & 0xFF);
    if (s.size > 2 || (s.opacity != 0 && s.opacity < kMinOpacity) || s.opacity > 100) return false;
    out = s;
    return true;
}

// Window classes that are full screen without being a game: the desktop, the taskbar, and browsers (a full-screen
// video). Nothing here opens the foreground process: only its window's class name and rectangle are read, which is
// what every window manager does and never touches the game.
inline bool IgnoredFullscreenClass(const wchar_t* cls) {
    static const wchar_t* const kIgnored[] = {
        L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Windows.UI.Core.CoreWindow",
        L"ApplicationFrameWindow", L"Chrome_WidgetWin_1", L"MozillaWindowClass", L"XamlExplorerHostIslandWindow",
        L"ForegroundStaging", L"LockScreenControllerProxyWindow",
    };
    for (const wchar_t* c : kIgnored)
        if (!wcscmp(cls, c)) return true;
    return false;
}

struct Rect { long left, top, right, bottom; };

// A window covers its monitor (a borderless or "fullscreen windowed" game) when its rectangle contains the
// monitor's. Exclusive full screen reports the same rectangle.
inline bool CoversMonitor(const Rect& win, const Rect& mon) {
    return win.left <= mon.left && win.top <= mon.top && win.right >= mon.right && win.bottom >= mon.bottom;
}

// ---- recognising games -------------------------------------------------------------------------------------------
// Games are told apart by their program's file name and their window's class, never by opening the game: the file
// names come from Windows' process list (a snapshot of names and ids, no handle to any process) and from Windows' own
// list of games it has detected (HKCU\System\GameConfigStore, the list Game Bar uses).

inline std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

// The file name of a path, lower case ("C:\Games\cs2.exe" -> "cs2.exe").
inline std::wstring ExeName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return Lower(slash == std::wstring::npos ? path : path.substr(slash + 1));
}

// Games known by name (lower case), including the ones whose window has a title bar in windowed or "windowed
// fullscreen" mode (TFT).
inline bool KnownGameExe(const std::wstring& exe) {
    static const wchar_t* const kGames[] = {
        L"cs2.exe", L"csgo.exe", L"valorant-win64-shipping.exe", L"league of legends.exe", L"tftclient-win64-shipping.exe",
        L"dota2.exe", L"r5apex.exe", L"r5apex_dx12.exe", L"fortniteclient-win64-shipping.exe", L"overwatch.exe",
        L"rainbowsix.exe", L"rainbowsix_vulkan.exe", L"rainbowsix_be.exe", L"cod.exe", L"gta5.exe", L"gta5_enhanced.exe",
        L"rocketleague.exe", L"tslgame.exe", L"marvel-win64-shipping.exe", L"destiny2.exe", L"escapefromtarkov.exe",
        L"robloxplayerbeta.exe", L"wow.exe", L"hearthstone.exe", L"osu!.exe", L"minecraft.windows.exe", L"eldenring.exe",
        L"deadlock.exe", L"project8.exe", L"thefinals.exe", L"discovery.exe", L"rust.exe", L"helldivers2.exe",
        L"bf2042.exe", L"bf6.exe", L"warframe.x64.exe", L"pathofexile.exe", L"pathofexile_x64.exe",
        L"pathofexilesteam.exe", L"lostark.exe", L"diablo iv.exe", L"starcraft ii.exe", L"sc2_x64.exe", L"smite.exe",
        L"brawlhalla.exe", L"paladins.exe", L"halo infinite.exe", L"palworld-win64-shipping.exe",
    };
    for (const wchar_t* g : kGames)
        if (exe == g) return true;
    return false;
}

// Launchers and clients that look like games to the rules below (same engines) but are not.
inline bool LauncherExe(const std::wstring& exe) {
    static const wchar_t* const kLaunchers[] = {
        L"epicgameslauncher.exe", L"riotclientux.exe", L"riotclientservices.exe", L"leagueclientux.exe", L"leagueclient.exe",
        L"steam.exe", L"steamwebhelper.exe", L"battle.net.exe", L"ealauncher.exe", L"eadesktop.exe", L"galaxyclient.exe",
        L"unityhub.exe", L"unity.exe", L"unrealeditor.exe", L"explorer.exe",
    };
    for (const wchar_t* l : kLaunchers)
        if (exe == l) return true;
    return false;
}

// Window classes of game engines: Unreal (VALORANT, TFT, Fortnite), Unity, SDL (CS2), Source, Riot's League engine.
inline bool GameEngineClass(const wchar_t* cls) {
    static const wchar_t* const kEngines[] = { L"UnrealWindow", L"UnityWndClass", L"SDL_app", L"Valve001", L"RiotWindowClass" };
    for (const wchar_t* e : kEngines)
        if (!wcscmp(cls, e)) return true;
    return false;
}

// A window on screen, in z-order from the top: its rectangle, whether it could be a full-screen game (no title bar,
// a class not in IgnoredFullscreenClass), whether it is a recognised game (then also in a window), and its client
// area (the game's picture, without the title bar) in screen coordinates.
struct ZWindow {
    Rect r;
    bool candidate;
    bool game = false;
    Rect client{ 0, 0, 0, 0 };
};

// Where on `mon` a game is in view, also while another window (Chrome on the other monitor, Discord) has the focus:
// true with `area` = the part of the monitor showing it. Walks down from the top: windows that don't touch the
// monitor or cover only part of it (a small popup over the game) are looked past. A recognised game counts in a
// window too (its client area, when big enough to be the game rather than a splash screen); any other window
// covering the whole monitor counts when it has no title bar. One covering nearly all of the monitor (a maximized
// window above the taskbar) hides the game, and so the overlay.
inline bool FindGameArea(const std::vector<ZWindow>& zorder, const Rect& mon, Rect& area) {
    const long long monArea = (long long)(mon.right - mon.left) * (mon.bottom - mon.top);
    if (monArea <= 0) return false;
    auto clip = [&](const Rect& a) {
        return Rect{ a.left > mon.left ? a.left : mon.left, a.top > mon.top ? a.top : mon.top,
                     a.right < mon.right ? a.right : mon.right, a.bottom < mon.bottom ? a.bottom : mon.bottom };
    };
    for (const ZWindow& w : zorder) {
        const Rect i = clip(w.r);
        if (i.right <= i.left || i.bottom <= i.top) continue;
        if (w.game) {
            const Rect c = clip(w.client);
            if (c.right - c.left >= 480 && c.bottom - c.top >= 270) {
                area = c;
                return true;
            }
        }
        if (CoversMonitor(w.r, mon)) {
            if (!w.candidate) return false;
            area = mon;
            return true;
        }
        if ((long long)(i.right - i.left) * (i.bottom - i.top) * 10 >= monArea * 9) return false;
    }
    return false;
}

inline bool GameVisibleOn(const std::vector<ZWindow>& zorder, const Rect& mon) {
    Rect area{};
    return FindGameArea(zorder, mon, area);
}

// ---- a position the overlay was dragged to -----------------------------------------------------------------------
// Kept as fractions (0..kPlaceScale) of the room the overlay has in the game's picture, so the spot stays the same
// relative place at any resolution, in a smaller window, or on the other monitor, and never falls off the edge.
constexpr int kPlaceScale = 10000;

struct Place { int x = -1, y = -1; };  // -1: none (the corner is used)

inline bool HasPlace(const Place& p) { return p.x >= 0 && p.y >= 0; }

// Registry DWORD: x in the high 16 bits, y in the low ones.
inline unsigned long EncodePlace(const Place& p) { return ((unsigned long)p.x << 16) | (unsigned long)p.y; }

inline bool DecodePlace(unsigned long v, Place& out) {
    const int x = (int)((v >> 16) & 0xFFFF), y = (int)(v & 0xFFFF);
    if (x > kPlaceScale || y > kPlaceScale) return false;
    out = { x, y };
    return true;
}

// Where the overlay starts along one side of the area (`size` long) for a fraction, and the fraction for a start.
inline long PlaceAt(long areaStart, long areaLen, long size, int frac) {
    const long long room = areaLen > size ? areaLen - size : 0;
    return areaStart + (long)((room * frac + kPlaceScale / 2) / kPlaceScale);
}

inline int FractionOf(long pos, long areaStart, long areaLen, long size) {
    const long long room = areaLen - size;
    if (room <= 0) return 0;
    long long f = ((long long)(pos - areaStart) * kPlaceScale + room / 2) / room;
    return (int)(f < 0 ? 0 : f > kPlaceScale ? kPlaceScale : f);
}

// Another app's overlay already on screen: its order (krispy::AppId), corner, monitor and height.
struct Peer { int order; Corner corner; long monitorLeft, monitorTop; int height; };

// How far down from the corner's margin this overlay goes: below every overlay of a lower order in the same corner
// of the same monitor (BatteryHub, then Now Playing, then Volume Mixer), each followed by `gap`.
inline int StackOffset(const std::vector<Peer>& peers, int order, Corner corner, long monitorLeft, long monitorTop, int gap) {
    int y = 0;
    for (const Peer& p : peers)
        if (p.order < order && p.corner == corner && p.monitorLeft == monitorLeft && p.monitorTop == monitorTop && p.height > 0)
            y += p.height + gap;
    return y;
}

}  // namespace overlay_model
