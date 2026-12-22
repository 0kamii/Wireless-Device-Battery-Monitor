#pragma once
// The Christmas greeting: on 25 December (greeting_rules.h) a small pop-up with a present above the taskbar; a click on
// it opens a snowing pixel scene, "Merry Krismas from Battery Hub and Kris". Nothing runs on any other day, nor once
// both windows are closed.
#include <windows.h>

namespace greeting {

void Tick();    // once a second, from the main window's timer: shows the pop-up when it is due
bool Today();   // it is the day, by the user's own clock
void Play();    // opens the scene
void Close();   // the app exits
#ifdef KRISPY_SHOTS
void TestShow(int what, const wchar_t* path);  // 0: the pop-up; else the scene after `what` tenths of a second, saved to `path`
#endif

}  // namespace greeting
