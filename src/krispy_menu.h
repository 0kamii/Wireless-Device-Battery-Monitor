#pragma once
// The redesigned pop-up menu. It shows an ordinary HMENU, so the code that builds a menu stays
// as it is; what a Windows menu cannot hold (a second line, a level, a swatch, a scene) is given beside it.
// People who use a screen reader get the Windows menu, which reads itself out.
#include <windows.h>

#include <map>
#include <string>

#include "krispy_ui.h"
#include "pixel_gear.h"

namespace kmenu {

struct Decor {
    const char* icon = nullptr;    // in the gutter, where the tick would be
    std::wstring text;             // instead of the item's own
    std::wstring second;           // a device row's state: before its level, or on a second line where that is too long
    std::wstring right;            // small text before the arrow
    kui::Col swatch = 0;           // a colour, 0: none
    bool hot = false, bad = false, head = false;
    bool device = false;           // a device row: its level at the end; it never shows its tick
    bool dim = false;              // fainter: a device that is not on the taskbar
    int level = -1;                // -1: unknown
    std::wstring levelText;        // instead of the percentage
    gear::St st = gear::St::Ok;
};

struct Menu {
    HMENU menu = nullptr;
    std::map<UINT_PTR, Decor> decor;    // by command id, or by the submenu's handle
    std::map<HMENU, gear::Cfg> banner;  // Pixel and Christmas: the scene on top of a menu
    int style = 0;
    bool dark = true, rtl = false;
};

// Opens the menu at `at` (screen), clear of `exclude` when given (beside it for a `sideways` taskbar), and returns the
// chosen command, 0 for none. `right`: its right edge at `at` instead of its left.
UINT Show(const Menu& m, HWND owner, POINT at, const RECT* exclude, bool sideways, bool right = false);
bool Open();
void Close();

// For the render tests: every menu of the tree as a picture, `<folder>\<n>.bmp`.
void Render(const Menu& m, float scale, const wchar_t* folder);

}  // namespace kmenu
