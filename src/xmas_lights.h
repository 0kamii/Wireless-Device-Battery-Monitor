#pragma once
// String lights for the Christmas season: a strand of glass bulbs on a twisted wire, hung in swags along the top of
// the main screen. Pull a bulb and let go to make the strand swing and settle, or brush the bulbs with the cursor.
// Right-click: colours (Warm, Classic, Café, Ice), twinkle, bulb size, always on top, hide.
//
// Reached through xmas_tree (menu, start, sync), which every app calls; same rules as the tree: one strand whichever
// apps run (mutex Local\KrispyXmasLights, window class KrispyXmasLights), shared setting XmasLights (off until it is
// turned on), only 22 December to 10 January. It draws nothing while it hangs still: no timer runs at all.
#include <windows.h>

namespace xmas_lights {

bool Showing();
void Toggle();
void Start();

}  // namespace xmas_lights
