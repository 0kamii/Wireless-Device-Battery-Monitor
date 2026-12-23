#pragma once
// BatteryHub's settings: everything the menu does not hold, in a window with eight pages.
// The window only lays out and draws rows; main.cpp says what is on a page and what each row does, so a change applies
// right away and nothing is kept here.
#include <windows.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "krispy_win.h"

namespace settings_window {

enum Page : int { kDevices, kLook, kPosition, kAlerts, kOverlay, kSound, kGeneral, kHelp, kPages };

using Action = std::function<void()>;

struct Option {
    std::wstring label;
    bool on = false;
    Action run;
    kui::Col swatch = 0;
    HBITMAP picture = nullptr;
    bool gap = false;  // a line above it
};

struct Push {
    std::wstring label;
    Action run;
    bool enabled = true;
    kwin::Look look = kwin::Look::Plain;
};

struct Row {
    // Pick: a list of options that opens (`many`: any number can be ticked, and it stays open). Segments: two or three
    // options side by side. Colours: Automatic (the first option), the swatches, and "..." (the last one). Name: an
    // edit box with `value`. Plain: a label, with `keys` and `buttons`.
    enum Kind { Plain, Switch, Radio, Pick, Segments, Colours, Name } kind = Plain;
    std::wstring label, note, keys, value;
    bool on = false, enabled = true, many = false;
    Action run;
    std::vector<Option> options;
    std::vector<Push> buttons;
};

struct Group {
    std::wstring title;
    std::vector<Row> rows;
    std::wstring note;
};

struct Content { std::vector<Group> left, right; };  // the Devices page has only `left`

struct Device {
    std::wstring key, name, level, about;  // about: "Bluetooth, 14 h left"
    const char* icon = "device";
    bool low = false, faint = false, charging = false;
};

// Views of the Devices page beside the devices themselves.
extern const wchar_t* const kGone;    // not connected now
extern const wchar_t* const kUnread;  // found, but their battery cannot be read

struct Source {
    std::function<std::vector<Device>()> devices;
    std::function<Content(int page, const std::wstring& view)> content;
    std::function<std::pair<int, int>()> counts;  // of kGone and kUnread
    std::function<void(const std::wstring& key, const std::wstring& name)> rename;
    Action refresh;
};
void SetSource(Source source);

// Opens it, or brings it to the front. `page` -1: the one shown last. `device`: its key, on the Devices page.
void Show(int page = -1, const std::wstring& device = L"");
void Refresh();  // something it shows may have changed; nothing while it is closed
void Restyle();
void Close();
HWND Handle();   // null while it is closed

}  // namespace settings_window
