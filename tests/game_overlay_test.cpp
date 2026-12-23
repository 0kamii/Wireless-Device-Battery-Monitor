// The game overlay's settings, full-screen check and stacking (src/game_overlay_model.h).
#include "../src/game_overlay_model.h"

#include <cstdio>

using namespace overlay_model;

static int failures = 0;
#define CHECK(c)                                                                          \
    do {                                                                                  \
        if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } \
    } while (0)

int main() {
    // Settings round trip; the defaults are off.
    Settings d, s;
    CHECK(!d.on);
    CHECK(Decode(Encode(d), s) && s == d);
    Settings c{ true, Corner::TopLeft, When::Always, 2, 55, true };
    CHECK(Decode(Encode(c), s) && s == c);
    CHECK(!Decode(0x10000, s));                 // stray bits
    CHECK(!Decode(0x30 | (80 << 8), s));        // size 3
    CHECK(!Decode(1 | (5 << 8), s));            // opacity below 10 (but not 0)
    CHECK(Transparency(100) == 0 && Transparency(80) == 20 && Transparency(10) == 90 && Transparency(0) == 100);
    CHECK(Transparency(55) == 50);              // an older "See-through" setting, to the nearest step
    CHECK(!Decode(1 | (200 << 8), s));          // opacity above 100

    // Full screen: covers the monitor (borderless games may overhang it); a maximized window above the taskbar does not.
    Rect mon{ 0, 0, 2560, 1440 };
    CHECK(CoversMonitor({ 0, 0, 2560, 1440 }, mon));
    CHECK(CoversMonitor({ -8, -8, 2568, 1448 }, mon));
    CHECK(!CoversMonitor({ -8, -8, 2568, 1400 }, mon));
    CHECK(!CoversMonitor({ 0, 0, 1920, 1080 }, mon));
    Rect second{ 2560, 0, 4480, 1080 };
    CHECK(CoversMonitor({ 2560, 0, 4480, 1080 }, second));
    CHECK(!CoversMonitor({ 2560, 0, 4480, 1080 }, mon));

    // No background (opacity 0) is a valid setting.
    Settings none{ true, Corner::TopRight, When::Fullscreen, 1, 0, false };
    CHECK(Decode(Encode(none), s) && s == none);

    // The game stays in view on its monitor while Chrome has the focus on the other one.
    Rect left{ -2560, 0, 0, 1440 };
    ZWindow chromeLeft{ { -2568, -8, 8, 1400 }, false }, game{ { 0, 0, 2560, 1440 }, true }, desk{ { -2560, 0, 2560, 1440 }, false };
    CHECK(GameVisibleOn({ chromeLeft, game, desk }, mon));
    CHECK(!GameVisibleOn({ chromeLeft, game, desk }, left));
    // Chrome maximized over the game on the same monitor hides it; a small popup over the game does not.
    ZWindow chromeOver{ { -8, -8, 2568, 1400 }, false }, popup{ { 2000, 1200, 2500, 1400 }, false };
    CHECK(!GameVisibleOn({ chromeOver, game, desk }, mon));
    CHECK(GameVisibleOn({ popup, game, desk }, mon));
    // Only the desktop: no game.
    CHECK(!GameVisibleOn({ desk }, mon));

    // TFT: a window with a title bar stretched over the screen. Not borderless, but a recognised game: its picture
    // (client area) gets the overlay.
    ZWindow tft{ { -8, -31, 2568, 1448 }, false, true, { 0, 0, 2560, 1440 } };
    Rect area{};
    CHECK(FindGameArea({ tft, desk }, mon, area) && area.left == 0 && area.top == 0 && area.right == 2560 && area.bottom == 1440);
    // A recognised game in a smaller window: the overlay goes in its window's corner.
    ZWindow windowed{ { 392, 189, 2168, 1251 }, false, true, { 400, 220, 2160, 1243 } };
    CHECK(FindGameArea({ popup, windowed, desk }, mon, area) && area.left == 400 && area.top == 220 && area.right == 2160);
    // ... but not once a maximized window is over it, and not for a splash-screen-sized window.
    CHECK(!FindGameArea({ chromeOver, windowed, desk }, mon, area));
    ZWindow splash{ { 1000, 600, 1400, 800 }, false, true, { 1000, 600, 1400, 800 } };
    CHECK(!FindGameArea({ splash, desk }, mon, area));
    // Unrecognised windowed apps never count.
    ZWindow app{ { 392, 189, 2168, 1251 }, false, false, { 400, 220, 2160, 1243 } };
    CHECK(!FindGameArea({ app, desk }, mon, area));

    CHECK(KnownGameExe(L"tftclient-win64-shipping.exe"));
    CHECK(KnownGameExe(L"cs2.exe") && KnownGameExe(L"valorant-win64-shipping.exe") && KnownGameExe(L"league of legends.exe"));
    CHECK(!KnownGameExe(L"chrome.exe"));
    CHECK(LauncherExe(L"epicgameslauncher.exe") && LauncherExe(L"leagueclientux.exe"));
    CHECK(GameEngineClass(L"UnrealWindow") && !GameEngineClass(L"Chrome_WidgetWin_1"));
    CHECK(ExeName(L"C:\\Riot Games\\TFT\\TFTClient-Win64-Shipping.exe") == L"tftclient-win64-shipping.exe");

    CHECK(IgnoredFullscreenClass(L"Progman"));
    CHECK(IgnoredFullscreenClass(L"Chrome_WidgetWin_1"));  // a full-screen video
    CHECK(!IgnoredFullscreenClass(L"SDL_app"));            // Counter-Strike 2
    CHECK(!IgnoredFullscreenClass(L"UnrealWindow"));       // VALORANT
    CHECK(!IgnoredFullscreenClass(L"RiotWindowClass"));    // League of Legends

    // Stacking: under lower orders in the same corner of the same monitor only.
    std::vector<Peer> peers = {
        { 1, Corner::TopRight, 0, 0, 60 },      // BatteryHub
        { 2, Corner::TopRight, 0, 0, 40 },      // Now Playing
        { 2, Corner::TopLeft, 0, 0, 40 },       // another corner
        { 1, Corner::TopRight, 2560, 0, 50 },   // another monitor
    };
    CHECK(StackOffset(peers, 1, Corner::TopRight, 0, 0, 6) == 0);
    CHECK(StackOffset(peers, 2, Corner::TopRight, 0, 0, 6) == 66);
    CHECK(StackOffset(peers, 3, Corner::TopRight, 0, 0, 6) == 66 + 46);
    CHECK(StackOffset(peers, 3, Corner::TopLeft, 0, 0, 6) == 46);
    CHECK(StackOffset(peers, 3, Corner::TopRight, 2560, 0, 6) == 56);

    // A dragged position: kept as fractions of the room, so the same relative spot at any size.
    Place unplaced;
    CHECK(!HasPlace(unplaced));
    Place p{ 2500, 10000 }, q;
    CHECK(DecodePlace(EncodePlace(p), q) && q.x == 2500 && q.y == 10000);
    CHECK(!DecodePlace((10001ul << 16), q));
    CHECK(FractionOf(0, 0, 2560, 100) == 0);
    CHECK(FractionOf(2460, 0, 2560, 100) == kPlaceScale);          // flush right
    CHECK(FractionOf(1230, 0, 2560, 100) == kPlaceScale / 2);      // centred
    CHECK(FractionOf(-50, 0, 2560, 100) == 0);                     // dragged past the edge
    CHECK(FractionOf(3000, 0, 2560, 100) == kPlaceScale);
    CHECK(FractionOf(10, 0, 50, 100) == 0);                        // no room
    CHECK(PlaceAt(0, 2560, 100, kPlaceScale) == 2460);
    CHECK(PlaceAt(-2560, 2560, 100, kPlaceScale / 2) == -2560 + 1230);  // the other monitor
    CHECK(PlaceAt(0, 1920, 100, FractionOf(1230, 0, 2560, 100)) == 910);  // 1440p -> 1080p: still centred
    CHECK(PlaceAt(0, 50, 100, kPlaceScale) == 0);
    CHECK(PlaceAt(100, 1000, 100, FractionOf(PlaceAt(100, 1000, 100, 3333), 100, 1000, 100)) == PlaceAt(100, 1000, 100, 3333));

    if (failures) return 1;
    std::printf("game_overlay_test: all passed\n");
    return 0;
}
