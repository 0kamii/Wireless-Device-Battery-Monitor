#pragma once
// Which devices the menu lists itself; the rest go under "more devices". Pure, tested by tests/menu_devices_test.cpp.
#include <cstddef>
#include <vector>

namespace menu_devices {

constexpr size_t kPlaces = 6;

struct Item {
    bool low = false;    // at or below its warning level
    bool shown = false;  // on the taskbar or in the tray
};

// The places in `all` to list, in that order: a low device always gets one, then the shown ones, then the others.
// One device too many is listed as well: a submenu for it alone would save nothing.
inline std::vector<size_t> Pick(const std::vector<Item>& all) {
    std::vector<size_t> out;
    if (all.size() <= kPlaces + 1) {
        for (size_t i = 0; i < all.size(); ++i) out.push_back(i);
        return out;
    }
    std::vector<bool> in(all.size(), false);
    size_t left = kPlaces;
    for (int pass = 0; pass < 3; ++pass)
        for (size_t i = 0; i < all.size() && left; ++i)
            if (!in[i] && (pass == 0 ? all[i].low : pass == 1 ? all[i].shown : true)) in[i] = true, --left;
    for (size_t i = 0; i < all.size(); ++i)
        if (in[i]) out.push_back(i);
    return out;
}

}  // namespace menu_devices
