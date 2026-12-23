#pragma once
// A seasonal extra: a small 3D Christmas tree on the desktop with twinkling lights, a spinning
// star and falling snow, and string lights hung along the top of the screen (src/xmas_lights.cpp). Only from 22 December to 10 January; outside that it shows no menu item and no window.
//
// Only one tree is ever shown: the app that shows it owns the named mutex and its window (class KrispyXmasTree).
// Whether it is wanted is a setting (XmasTree, on by default); once hidden it stays hidden until it is turned on again.
//
// The tree: drag it to spin it, drag the pot (or Ctrl+drag anywhere) to move it, double-click for the next light
// pattern, right-click for patterns, falling snow, snow under the pot, size and always on top.
#include <windows.h>

namespace xmas_tree {

// The menu ids every app uses for the items (outside every app's own ranges).
constexpr UINT kMenuId = 0xC500, kLightsMenuId = kMenuId + 1;

// 22 December to 10 January, local time.
bool InSeason();
// Adds "Christmas tree" and "String lights" (each checked while it shows) to a tray menu, in season only.
// Pass kMenuId: the lights get id + 1.
void AddMenuItem(HMENU menu, UINT id);
// For a menu command: kMenuId or kLightsMenuId toggles that decoration (true); any other id is not ours (false).
bool Command(UINT id);
// Whether an app shows the tree now.
bool Showing();
// Shows the tree here, or hides it wherever it is (and remembers that).
void Toggle();
// At app start: shows the tree and the lights if it is the season, they are wanted and no other app shows them yet.
void Start();

}  // namespace xmas_tree
