#pragma once
// Draws the battery strip and its hover card in the three styles. No windows and no timers
// here: widget.cpp owns those.
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "history_model.h"
#include "krispy_ui.h"
#include "widget.h"

namespace strip_view {

struct Look {
    int style = 0;           // kui::Style
    bool dark = true;
    float scale = 1;         // the taskbar's dpi / 96
    bool percentSign = true, levelBar = false, ring = false, stacked = false, barOnly = false, links = false, animate = false;
    bool smaller = false;  // Classic: the icons and numbers in the size of version 1.1.4
    bool plate = false;      // a plate behind all of it (floating, dragged, or chosen)
    bool ghost = false;      // the copy that follows the mouse: a dashed outline
    // barOnly: the level as a bar, without the number (a level that is only a word still shows).
    int shift = 0;           // up (-) or down (+), real px, horizontal taskbars only
    int hover = -1;          // item under the mouse
    kui::Col clear = 0x01000000;  // behind everything: nearly nothing, so the whole strip takes the mouse
};

// The strip for a bar of barW x barH px. `rects`: every item's area, with no gaps between neighbours (empty for items
// hidden on `monitor`).
std::unique_ptr<kui::Canvas> Strip(const std::vector<WidgetItem>& items, int barW, int barH, const Look& look, const std::wstring& monitor,
                                   std::vector<RECT>& rects);

// The hover card of `item`, or with item null the one for no devices (`message`). `body`: the card without its shadow.
std::unique_ptr<kui::Canvas> Card(const WidgetItem* item, const std::wstring& message, bool chart, const Look& look, RECT& body);

// Pixel and Christmas scenes and the charging glyph move: forward by `ms`. Next(): when to step again, 0 = nothing moves.
void Step(unsigned ms);
unsigned Next(const std::vector<WidgetItem>& items, const Look& look, bool card);
void Splash(const WidgetItem& item);  // a click on its tile
void Forget();                        // the scenes' state (the strip has gone)

const char* IconName(const WidgetItem& item);
const char* DeviceIcon(const DeviceStatus& device);
// `n` evenly spaced levels between two times, for the pixel chart; empty when there is nothing to draw.
std::vector<float> Levels(const std::vector<battery_history::Sample>& samples, long long since, long long now, int n);

}  // namespace strip_view
