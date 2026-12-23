#pragma once
// The small pictures of the redesigned look: tray icons, the picture beside a notification,
// and the lines of the game overlay.
#include <windows.h>

#include <string>
#include <vector>

#include "game_overlay.h"
#include "krispy_ui.h"
#include "pixel_gear.h"

namespace small_art {

struct Tray {
    const char* icon = nullptr;  // the device's drawing; null: `text`
    std::wstring text;
    int level = -1;              // the bar; -1: empty
    gear::St st = gear::St::Ok;
    bool dim = false, bad = false;  // bad: the text or drawing in red
    kui::Col bar = 0;            // the bar's colour in Classic; 0: by state
    kui::Col ink = 0;            // the text's or drawing's colour in Classic (a brand's); 0: the taskbar's
};
HICON TrayIcon(const Tray& t, int size, int style, bool dark);

enum class Tone { Low, Full, Charging, Warn, Off, Mute };
HICON Notice(const char* icon, Tone tone, int level, int size, int style, bool dark);

// The overlay's picture, premultiplied (game_overlay::SetLook).
void SetOverlayStyle(int style);
game_overlay::Picture Overlay(const std::vector<game_overlay::Line>& lines, const game_overlay::LookArgs& how);

}  // namespace small_art
