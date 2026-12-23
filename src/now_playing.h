#pragma once
// "Now playing" (menu option, off by default): the cover art, the title and the artist (or the source app) of
// whatever Windows says is playing, with previous / play-pause / next buttons. A button the source does not
// offer is greyed out, and the strip hides when nothing is playing.
//
// Where it goes ("Now Playing position" submenu, saved in Software\WirelessBattery):
//  * on a taskbar: next to the battery levels (default), at the left end, right after the taskbar apps, or
//    centred in the free space; on the main taskbar, one other monitor's taskbar, or every taskbar. On a left /
//    right taskbar it becomes a narrow column (art and buttons). It never covers the battery strip, the task
//    buttons or other widgets: with no room at its spot it hides until there is;
//  * floating on the desktop: a small always-on-top window, dragged by its art or empty area to any monitor,
//    with "Lock position" and "Reset position".
#include <windows.h>

namespace now_playing {

// `announce`: turned on from the menu, so show "Nothing playing" for a moment when nothing is.
void Enable(HINSTANCE inst, bool lightTheme, bool announce);
void Disable();
bool Enabled();
void SetLightTheme(bool light);

// The "Now Playing position" submenu, added to `parent` (after "Show what is playing on the taskbar"). Its
// commands are firstId .. firstId + kMenuIds - 1; pass them to Command().
constexpr UINT kMenuIds = 64;
// What the ids stand for, from firstId on: where it goes, which taskbars, "Lock position", "Reset position".
constexpr UINT kCmdMode = 0, kCmdBars = 8, kCmdLock = 60, kCmdReset = 61;
void AddMenu(HMENU parent, UINT firstId);
// Handles a command from that submenu (true), or returns false for any other command.
bool Command(UINT cmd);

}  // namespace now_playing
