// See strip_view.h.
#include "strip_view.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "brands.h"
#include "i18n.h"
#include "icon_image.h"
#include "pixel_gear.h"

namespace strip_view {

using kui::Canvas;
using kui::Col;
using kui::Tok;

namespace {

std::map<std::wstring, gear::State> g_scenes;  // by the item's name
unsigned g_clock;                              // ms, for the charging glyph
constexpr unsigned kFillMs = 2400;

bool Low(const WidgetItem& it) { return it.low || it.alert; }
std::wstring Value(const WidgetItem& it) { return !it.text.empty() ? it.text : it.percent >= 0 ? std::to_wstring(it.percent) : L"?"; }
bool Percent(const WidgetItem& it) { return it.text.empty() && it.percent >= 0; }
bool Mic(const WidgetItem& it) { return it.clickId != 0; }  // the microphone status item

Col Level(const WidgetItem& it, const Tok& t) {
    return it.dim ? t.off : Low(it) ? t.badF : it.charging && !it.full ? t.skyF : it.percent >= 0 && it.percent <= 30 && !it.full ? t.warnF : t.goodF;
}
// The device's own colour or its brand's; 0: neither.
Col Own(const WidgetItem& it, bool dark) {
    if (it.color >= 0) return kui::X((unsigned)it.color);
    if (it.accent == Accent::None) return 0;
    const BrandColor c = AccentColor(it.accent, !dark);
    return kui::X((unsigned)c.r << 16 | (unsigned)c.g << 8 | c.b);
}
const char* Link(int kind) { return kind == 2 ? "bt" : kind == 3 ? "usb" : "wifi"; }

// A SCUF controller's outline, filled, 24 units.
const char* const kScufIcon[] = {
      "M4.43 3.4L19.2 3.4L19.49 3.42L19.82 3.48L20.14 3.58L20.43 3.72L20.7 3.89L20.95 4.09L21.17 4.33L21.37 4.57"
      "L21.55 4.83L21.71 5.1L21.86 5.38L21.99 5.68L22.11 5.98L22.23 6.29L22.33 6.61L22.44 6.93L22.57 7.45L22.7 7.99"
      "L22.82 8.55L22.94 9.14L23.06 9.75L23.18 10.38L23.29 11.04L23.39 11.7L23.58 13.04L23.75 14.4L23.82 15.08"
      "L23.87 15.75L23.92 16.4L23.96 17.05L23.98 17.44L23.97 17.85L23.94 18.23L23.87 18.59L23.78 18.93L23.66 19.24"
      "L23.52 19.52L23.34 19.78L23.14 20.01L22.91 20.21L22.81 20.27L22.65 20.37L22.4 20.49L22.12 20.58L22.01 20.6"
      "L21.82 20.62L21.55 20.63L21.27 20.6L20.92 20.52L20.58 20.4L20.28 20.24L19.98 20.05L19.72 19.85L19.46 19.62"
      "L19.21 19.38L18.98 19.13L18.75 18.86L18.53 18.59L18.1 18.03L17.68 17.46L17.25 16.91L17.13 16.77L16.99 16.63"
      "L16.84 16.51L16.67 16.39L16.48 16.28L16.27 16.17L16.03 16.07L15.75 15.97L15.43 15.89L15.27 15.85L15.07 15.81"
      "L14.88 15.77L14.67 15.73L14.45 15.7L14.21 15.67L13.97 15.65L13.7 15.63L13.42 15.61L13.14 15.59L12.83 15.58"
      "L12.52 15.57L12.18 15.56L11.84 15.56L11.49 15.56L11.16 15.57L10.83 15.58L10.53 15.59L10.24 15.61L9.97 15.63"
      "L9.7 15.65L9.45 15.68L9.22 15.71L8.99 15.74L8.78 15.77L8.58 15.81L8.4 15.85L8.22 15.89L7.88 15.99L7.61 16.09"
      "L7.36 16.2L7.15 16.31L6.96 16.42L6.79 16.55L6.65 16.67L6.51 16.81L6.39 16.95L6 17.47L5.59 18.02L5.17 18.57"
      "L4.94 18.85L4.72 19.1L4.5 19.35L4.26 19.59L4.01 19.81L3.75 20.02L3.47 20.2L3.17 20.36L2.86 20.49L2.52 20.59"
      "L2.22 20.62L1.95 20.63L1.67 20.6L1.57 20.58L1.39 20.53L1.12 20.42L0.86 20.27L0.77 20.21L0.62 20.08L0.41 19.86"
      "L0.21 19.61L0.05 19.32L-0.08 19L-0.18 18.67L-0.25 18.3L-0.29 17.91L-0.3 17.5L-0.29 17.06L-0.25 16.42"
      "L-0.2 15.76L-0.14 15.09L-0.07 14.42L0.09 13.06L0.29 11.71L0.39 11.04L0.5 10.39L0.62 9.76L0.73 9.15L0.86 8.56"
      "L0.98 8L1.11 7.47L1.23 6.97L1.34 6.63L1.45 6.31L1.56 6.01L1.68 5.71L1.81 5.42L1.95 5.14L2.1 4.87L2.27 4.62"
      "L2.46 4.37L2.67 4.15L2.9 3.95L3.16 3.77L3.44 3.62L3.75 3.5L4.08 3.43ZM4.39 4.97L4.27 4.99L4.15 5.02L4.04 5.07"
      "L3.93 5.14L3.81 5.23L3.69 5.36L3.58 5.5L3.46 5.66L3.35 5.86L3.24 6.06L3.13 6.3L3.03 6.55L2.93 6.81L2.84 7.09"
      "L2.76 7.36L2.64 7.83L2.52 8.34L2.4 8.88L2.28 9.45L2.16 10.04L2.05 10.66L1.94 11.29L1.84 11.93L1.66 13.25"
      "L1.5 14.57L1.43 15.23L1.37 15.88L1.33 16.51L1.29 17.13L1.27 17.46L1.28 17.76L1.3 18.02L1.34 18.23L1.39 18.43"
      "L1.44 18.57L1.5 18.7L1.56 18.79L1.62 18.87L1.77 18.99L1.68 18.93L1.74 18.97L1.81 19.01L1.98 19.06L1.87 19.04"
      "L1.96 19.06L2.06 19.06L2.13 19.06L2.28 19.03L2.44 18.97L2.61 18.89L2.78 18.78L2.96 18.64L3.15 18.48L3.33 18.29"
      "L3.53 18.08L3.72 17.85L3.92 17.62L4.32 17.09L4.75 16.52L5.21 15.91L5.41 15.69L5.63 15.48L5.87 15.27L6.13 15.09"
      "L6.42 14.91L6.74 14.75L7.08 14.61L7.46 14.47L7.85 14.37L8.06 14.32L8.3 14.27L8.52 14.22L8.77 14.18L9.02 14.15"
      "L9.29 14.11L9.57 14.09L9.85 14.06L10.15 14.04L10.46 14.02L10.79 14.01L11.12 14L11.48 13.99L11.84 13.99"
      "L12.21 13.99L12.56 14L12.9 14.01L13.22 14.02L13.54 14.04L13.84 14.06L14.12 14.09L14.41 14.12L14.67 14.15"
      "L14.93 14.18L15.17 14.23L15.41 14.27L15.63 14.32L15.86 14.37L16.27 14.49L16.64 14.62L16.99 14.77L17.31 14.94"
      "L17.6 15.12L17.86 15.31L18.1 15.52L18.31 15.73L18.51 15.96L18.94 16.53L19.35 17.08L19.75 17.6L19.94 17.84"
      "L20.13 18.06L20.32 18.27L20.5 18.45L20.68 18.61L20.85 18.74L21.01 18.85L21.16 18.94L21.3 19L21.44 19.04"
      "L21.53 19.06L21.62 19.06L21.81 19.04L21.7 19.06L21.77 19.05L21.85 19.02L22.01 18.93L21.91 18.99L21.99 18.94"
      "L22.06 18.88L22.13 18.78L22.2 18.65L22.27 18.5L22.33 18.31L22.37 18.08L22.4 17.82L22.41 17.52L22.39 17.14"
      "L22.35 16.52L22.31 15.89L22.25 15.24L22.19 14.59L22.03 13.26L21.84 11.94L21.74 11.3L21.63 10.67L21.52 10.05"
      "L21.41 9.46L21.29 8.89L21.17 8.35L21.05 7.85L20.93 7.4L20.85 7.11L20.75 6.83L20.66 6.57L20.56 6.33L20.46 6.1"
      "L20.35 5.89L20.24 5.71L20.14 5.55L20.03 5.4L19.93 5.29L19.82 5.2L19.73 5.12L19.62 5.06L19.52 5.02L19.39 4.99"
      "L19.2 4.97L4.53 4.97Z",
      "M8.28 7.74L8.27 7.96L8.24 8.17L8.18 8.38L8.11 8.58L8.02 8.77L7.91 8.94L7.79 9.11L7.65 9.26L7.49 9.4L7.33 9.52"
      "L7.15 9.63L6.96 9.72L6.77 9.8L6.56 9.85L6.34 9.88L6.13 9.89L5.91 9.88L5.7 9.85L5.49 9.8L5.29 9.72L5.1 9.63"
      "L4.92 9.52L4.76 9.4L4.61 9.26L4.47 9.11L4.34 8.94L4.24 8.77L4.14 8.58L4.07 8.38L4.02 8.17L3.99 7.96L3.98 7.74"
      "L3.99 7.52L4.02 7.31L4.07 7.1L4.14 6.9L4.24 6.71L4.34 6.54L4.47 6.37L4.61 6.22L4.76 6.08L4.92 5.96L5.1 5.85"
      "L5.29 5.76L5.49 5.68L5.7 5.63L5.91 5.6L6.13 5.59L6.34 5.6L6.56 5.63L6.77 5.68L6.96 5.76L7.15 5.85L7.33 5.96"
      "L7.49 6.08L7.65 6.22L7.79 6.37L7.91 6.54L8.02 6.71L8.11 6.9L8.18 7.1L8.24 7.31L8.27 7.52ZM7.11 7.61L7.12 7.67"
      "L7.09 7.51L7.11 7.57L7.07 7.42L7.08 7.47L7.03 7.33L7.05 7.38L6.99 7.24L7.01 7.29L6.94 7.16L6.96 7.21L6.87 7.08"
      "L6.91 7.13L6.81 7.02L6.85 7.06L6.74 6.95L6.78 6.99L6.66 6.9L6.7 6.93L6.57 6.85L6.63 6.88L6.49 6.81L6.54 6.84"
      "L6.39 6.78L6.45 6.8L6.3 6.76L6.36 6.77L6.2 6.75L6.26 6.76L6.1 6.75L6.16 6.75L6 6.76L6.05 6.75L5.9 6.77"
      "L5.95 6.76L5.8 6.8L5.86 6.78L5.71 6.84L5.77 6.81L5.63 6.88L5.68 6.85L5.55 6.93L5.59 6.9L5.47 6.99L5.52 6.95"
      "L5.4 7.06L5.44 7.02L5.34 7.13L5.38 7.08L5.29 7.21L5.32 7.16L5.24 7.29L5.27 7.24L5.2 7.38L5.22 7.33L5.17 7.47"
      "L5.19 7.42L5.15 7.57L5.16 7.51L5.14 7.67L5.14 7.61L5.13 7.77L5.13 7.71L5.14 7.87L5.14 7.81L5.16 7.97L5.15 7.91"
      "L5.19 8.06L5.17 8.01L5.22 8.15L5.2 8.1L5.27 8.24L5.24 8.19L5.32 8.32L5.29 8.27L5.38 8.4L5.34 8.35L5.44 8.46"
      "L5.4 8.42L5.52 8.53L5.47 8.49L5.59 8.58L5.55 8.55L5.68 8.63L5.63 8.6L5.77 8.67L5.71 8.64L5.86 8.7L5.8 8.68"
      "L5.95 8.72L5.9 8.71L6.05 8.73L6 8.72L6.16 8.73L6.1 8.73L6.26 8.72L6.2 8.73L6.36 8.71L6.3 8.72L6.45 8.68"
      "L6.39 8.7L6.54 8.64L6.49 8.67L6.63 8.6L6.57 8.63L6.7 8.55L6.66 8.58L6.78 8.49L6.74 8.53L6.85 8.42L6.81 8.46"
      "L6.91 8.35L6.87 8.4L6.96 8.27L6.94 8.32L7.01 8.19L6.99 8.24L7.05 8.1L7.03 8.15L7.08 8.01L7.07 8.06L7.11 7.91"
      "L7.09 7.97L7.12 7.81L7.11 7.87L7.12 7.71L7.12 7.77ZM16.96 10.72L16.95 10.94L16.92 11.15L16.87 11.36L16.8 11.56"
      "L16.7 11.75L16.6 11.92L16.47 12.09L16.33 12.24L16.18 12.38L16.02 12.5L15.84 12.61L15.65 12.7L15.45 12.77"
      "L15.24 12.83L15.03 12.86L14.81 12.87L14.6 12.86L14.38 12.83L14.17 12.77L13.98 12.7L13.79 12.61L13.61 12.5"
      "L13.45 12.38L13.29 12.24L13.15 12.09L13.03 11.92L12.92 11.75L12.83 11.56L12.76 11.36L12.7 11.15L12.67 10.94"
      "L12.66 10.72L12.67 10.5L12.7 10.29L12.76 10.08L12.83 9.88L12.92 9.69L13.03 9.52L13.15 9.35L13.29 9.2"
      "L13.45 9.06L13.61 8.93L13.79 8.83L13.98 8.74L14.17 8.66L14.38 8.61L14.6 8.58L14.81 8.57L15.03 8.58L15.24 8.61"
      "L15.45 8.66L15.65 8.74L15.84 8.83L16.02 8.93L16.18 9.06L16.33 9.2L16.47 9.35L16.6 9.52L16.7 9.69L16.8 9.88"
      "L16.87 10.08L16.92 10.29L16.95 10.5ZM15.8 10.59L15.8 10.64L15.78 10.49L15.79 10.55L15.75 10.4L15.77 10.45"
      "L15.72 10.31L15.74 10.36L15.67 10.22L15.7 10.27L15.62 10.14L15.65 10.18L15.56 10.06L15.6 10.11L15.5 10"
      "L15.54 10.03L15.42 9.93L15.47 9.97L15.35 9.88L15.39 9.91L15.26 9.83L15.31 9.86L15.17 9.79L15.23 9.81"
      "L15.08 9.76L15.14 9.78L14.99 9.74L15.04 9.75L14.89 9.73L14.94 9.73L14.78 9.73L14.84 9.73L14.68 9.73L14.74 9.73"
      "L14.58 9.75L14.64 9.74L14.49 9.78L14.55 9.76L14.4 9.81L14.45 9.79L14.31 9.86L14.37 9.83L14.24 9.91L14.28 9.88"
      "L14.16 9.97L14.2 9.93L14.09 10.03L14.13 10L14.03 10.11L14.07 10.06L13.98 10.18L14 10.14L13.93 10.27"
      "L13.95 10.22L13.89 10.36L13.91 10.31L13.86 10.45L13.87 10.4L13.83 10.55L13.85 10.49L13.82 10.64L13.83 10.59"
      "L13.82 10.75L13.82 10.69L13.83 10.85L13.82 10.79L13.85 10.95L13.83 10.89L13.87 11.04L13.86 10.99L13.91 11.13"
      "L13.89 11.08L13.95 11.22L13.93 11.17L14 11.29L13.98 11.25L14.07 11.37L14.03 11.33L14.13 11.44L14.09 11.4"
      "L14.2 11.5L14.16 11.47L14.28 11.56L14.24 11.53L14.37 11.61L14.31 11.58L14.45 11.64L14.4 11.62L14.55 11.68"
      "L14.49 11.66L14.64 11.7L14.58 11.69L14.74 11.71L14.68 11.7L14.84 11.71L14.78 11.71L14.94 11.7L14.89 11.71"
      "L15.04 11.69L14.99 11.7L15.14 11.66L15.08 11.68L15.23 11.62L15.17 11.64L15.31 11.58L15.26 11.61L15.39 11.53"
      "L15.35 11.56L15.47 11.47L15.42 11.5L15.54 11.4L15.5 11.44L15.6 11.33L15.56 11.37L15.65 11.25L15.62 11.29"
      "L15.7 11.17L15.67 11.22L15.74 11.08L15.72 11.13L15.77 10.99L15.75 11.04L15.79 10.89L15.78 10.95L15.8 10.79"
      "L15.8 10.85L15.81 10.69L15.81 10.75Z",
      "M7.54 10.31L10.18 10.31L10.18 11.63L7.54 11.63ZM8.2 9.65L9.52 9.65L9.52 12.29L8.2 12.29ZM18.18 6.42L18.13 6.67"
      "L17.99 6.86L17.79 7L17.55 7.05L17.3 7L17.1 6.86L16.97 6.67L16.92 6.42L16.97 6.18L17.1 5.98L17.3 5.84"
      "L17.55 5.79L17.79 5.84L17.99 5.98L18.13 6.18L18.18 6.42ZM16.77 7.83L16.72 8.07L16.59 8.27L16.39 8.41"
      "L16.14 8.46L15.9 8.41L15.7 8.27L15.56 8.07L15.51 7.83L15.56 7.58L15.7 7.38L15.9 7.25L16.14 7.2L16.39 7.25"
      "L16.59 7.38L16.72 7.58L16.77 7.83ZM19.58 7.83L19.53 8.07L19.4 8.27L19.2 8.41L18.95 8.46L18.71 8.41L18.51 8.27"
      "L18.38 8.07L18.33 7.83L18.38 7.58L18.51 7.38L18.71 7.25L18.95 7.2L19.2 7.25L19.4 7.38L19.53 7.58L19.58 7.83Z"
      "M18.18 9.23L18.13 9.48L17.99 9.68L17.79 9.81L17.55 9.86L17.3 9.81L17.1 9.68L16.97 9.48L16.92 9.23L16.97 8.99"
      "L17.1 8.79L17.3 8.65L17.55 8.6L17.79 8.65L17.99 8.79L18.13 8.99L18.18 9.23Z",
};

// An icon by name; a SCUF controller has its own outline.
void Draw(Canvas& cv, const WidgetItem& it, const char* name, float x, float y, float size, Col c, float stroke = 2) {
    if (!it.scufOutline || std::strcmp(name, "gamepad")) return cv.Icon(name, x, y, size, c, stroke);
    const kui::Xf at = kui::Xf::Scale(size / 24, size / 24).Then(kui::Xf::Move(x, y));
    for (const char* d : kScufIcon) cv.Path(d, at, c, stroke > 2 ? stroke - 2 : 0);
}

void Glyph(Canvas& cv, const WidgetItem& it, float x, float y, float size, Col c, const Look& look, const Tok& t) {
    const int s = cv.P(size);
    std::vector<DWORD> own;
    if (!it.iconFile.empty() && icon_image::Load(it.iconFile, s, own) && own.size() >= (size_t)s * s) {
        const float a = it.dim ? 0.5f : 1;
        for (int j = 0; j < s; ++j)
            for (int i = 0; i < s; ++i) cv.Put(cv.P(x) + i, cv.P(y) + j, kui::Fade(own[(size_t)j * s + i], a));
        return;
    }
    const char* name = IconName(it);
    const Col tint = it.dim || Low(it) ? 0 : Own(it, look.dark);
    if (it.glow || (it.accent != Accent::None && it.color < 0))
        if (tint)
            for (int r = 3; r > 0; --r) Draw(cv, it, name, x, y, size, kui::Fade(tint, 0.10f), 2.0f + r * 2.2f);
    if (it.charging && !it.full && look.animate) {  // off colour, filling with blue from below
        Draw(cv, it, name, x, y, size, t.off);
        const float part = std::floor(g_clock % kFillMs * 24.0f / kFillMs + 1) / 24;
        cv.Clip(x - 1, y + size * (0.86f - 0.86f * part), size + 2, size);
        Draw(cv, it, name, x, y, size, t.skyF);
        cv.Unclip();
        return;
    }
    Draw(cv, it, name, x, y, size, tint ? tint : c);
}

// The value, its small % and the mark after it. Draws only with `cv`'s colour; returns the width.
float Reading(Canvas& cv, const WidgetItem& it, float x, float y, float h, float size, const Look& look, const Tok& t, bool draw) {
    const Col fg = it.dim ? t.off : Low(it) ? t.bad : t.fg;
    const std::wstring v = Value(it);
    float at;
    if (look.smaller) {  // thin, with a % of the same size
        const std::wstring all = look.percentSign && Percent(it) ? v + L"%" : v;
        at = cv.Width(all, size, 400);
        if (draw) cv.Text(all, x, y, 0, h, size, 400, fg);
    } else {
        at = cv.Width(v, size, 700, kui::Display);
        if (draw) cv.Text(v, x, y, 0, h, size, 700, fg, kui::Left, kui::Display);
    }
    if (look.percentSign && Percent(it) && !look.smaller) {
        const float u = std::max(7.0f, size * 0.55f);
        if (draw) cv.Text(L"%", x + at + 1, y + size * 0.12f, 0, h, u, 600, it.dim ? t.off : Low(it) ? t.bad : t.sub);
        at += 1 + cv.Width(L"%", u, 600);
    }
    const float my = y + h / 2;
    if (it.full) {
        if (draw) cv.Icon("check", x + at + 2.5f, my - 4.5f, 9, t.good, 3);
        at += 11.5f;
    } else if (it.charging) {
        if (draw) cv.Bolt(x + at + 2.5f, my - 4, 8, t.sky);
        at += 10.5f;
    } else if (it.asleep) {
        if (draw) cv.Icon("moon", x + at + 2.5f, my - 3.5f, 7, t.off, 2.2f);
        at += 9.5f;
    } else if (look.links && (it.link || it.wirelessLink)) {
        if (draw) cv.Icon(Link(it.link ? it.link : 1), x + at + 2.5f, my - 4, 8, t.sub);
        at += 10.5f;
    }
    return at;
}

void Bar(Canvas& cv, const WidgetItem& it, float x, float y, float w, const Look& look, const Tok& t) {
    const Col own = it.dim || Low(it) || it.charging ? 0 : Own(it, look.dark);
    cv.Box(x, y, w, 2.5f, 1.5f, t.track);
    if (it.percent > 0 && !it.offline) cv.Box(x, y, std::max(2.0f, w * std::min(it.percent, 100) / 100), 2.5f, 1.5f, own ? own : Level(it, t));
}

std::wstring Key(const WidgetItem& it) {  // the parts of a pair of earbuds share their name
    std::wstring k = it.name;
    for (const char* c = it.icon; c && *c; ++c) k += (wchar_t)*c;
    return k;
}

struct Spot { float x = 0, y = 0, w = 0, h = 0; };

// ---- Pixel and Christmas ----

const char* SceneId(const WidgetItem& it) {
    const char* n = IconName(it);
    return std::string(n) == "bt" ? "device" : n;
}
gear::St SceneState(const WidgetItem& it) {
    using gear::St;
    return it.offline ? St::Off : it.asleep || (it.dim && it.percent >= 0) ? St::Asleep : it.low ? St::Low : it.full ? St::Full : it.charging ? St::Charging
         : it.steps ? St::Steps : it.percent < 0 && !Mic(it) ? St::Unknown : St::Ok;
}
// The number and the full-size drawing side by side; the tile gets as wide as both need.
void Fit(gear::Cfg& c) {
    static Canvas probe(1, 1, 1);
    const char* rows = gear::Rows(c.id);
    if (!rows) rows = gear::Rows("device");
    const char* end = std::strchr(rows, '/');
    const float art = end ? (float)(end - rows) : 13.0f;  // in cells
    const std::wstring v = c.ownValue ? c.value : c.st == gear::St::Unknown ? std::wstring(L"?") : std::to_wstring((int)(c.v + 0.5f));
    float text = probe.Width(v, c.fs, 800);
    if (!c.ownValue && !c.noPercent) text += 3 + probe.Width(L"%", std::floor(c.fs * 0.55f + 0.5f), 800);
    if (!c.tag.empty()) text = std::max(text, probe.Width(c.tag, c.tagSize, 700));
    const float mark = c.st == gear::St::Charging ? 7.0f : c.st == gear::St::Low ? 3.0f : 1.0f;  // the bolt or "!" before it
    const float after = c.st == gear::St::Asleep || c.st == gear::St::Charging ? 4.0f : 2.0f;
    const float cells = std::max(32.0f, std::ceil((14 + text) / c.c) + mark + art + after);
    c.w = cells * c.c, c.sx = cells - after - art / 2, c.bigArt = true;
}

gear::Cfg Tile(const WidgetItem& it, const Look& look, bool vertical, float barH) {
    gear::Cfg c;
    c.id = SceneId(it), c.st = SceneState(it), c.xmas = look.style == kui::kXmas;
    c.v = Mic(it) ? (it.alert ? 0.0f : 100.0f) : (float)std::max(0, it.percent);
    c.seed = 1;
    for (wchar_t ch : it.name) c.seed = (c.seed * 7 + ch) % 97;
    c.steps = it.steps;
    c.edge = 7, c.fs = 36;
    if (!it.text.empty() || it.offline) c.ownValue = true, c.value = it.offline ? L"\u2013" : it.text, c.fs = it.text.size() > 6 ? 24.0f : it.text.size() > 1 ? 30.0f : 36.0f;
    if (!look.percentSign) c.noPercent = true;
    if (!it.label.empty()) c.tag = it.label;
    else if (look.links && it.link) c.tag = it.link == 2 ? L"Bluetooth" : it.link == 3 ? L"USB" : L"2.4 GHz";
    if (const std::string part = c.id; part == "budL" || part == "budR") c.tag = part == "budL" ? L"L" : L"R";
    c.tagSize = 16;
    if (const Col own = it.dim || Low(it) ? 0 : Own(it, true)) {
        c.mid = own, c.deep = kui::Mix(own, 0xFF000000, 0.27f), c.dark = kui::Mix(own, 0xFF000000, 0.52f), c.foam = kui::Mix(own, 0xFFFFFFFF, 0.7f);
    }
    if (vertical) {
        c.w = 72, c.h = 56, c.sx = 13, c.fs = c.ownValue ? 18 : 26, c.vx = 6, c.vy = 50, c.noPercent = true, c.tag.clear();
    } else if (look.ring) {
        c.w = c.h = 64, c.r = 32, c.fs = c.v >= 100 ? 28 : 34, c.vx = c.v >= 100 ? 7 : 12, c.vy = 44, c.noSprite = c.noPercent = true, c.tag.clear();
        if (c.ownValue) c.fs = 18, c.vx = 8, c.value = c.value.substr(0, 5);
    } else if (look.stacked && barH >= 46) {
        c.noValue = look.barOnly && Percent(it) && !Mic(it);
        c.w = c.ownValue ? 84 : 64, c.h = 88, c.r = 12, c.sx = std::floor(c.w / 8), c.fs = c.ownValue ? 22 : 26, c.vx = 8, c.vy = 80, c.tag.clear();
        if (c.v >= 100) c.noPercent = true;
    } else {
        Fit(c);
    }
    return c;
}

std::unique_ptr<Canvas> PixelStrip(const std::vector<const WidgetItem*>& shown, int barW, int barH, bool vertical, const Look& look, std::vector<Spot>& spots) {
    const Tok& t = kui::Tokens(look.style, true);
    float k = look.scale;
    const float across = (vertical ? barW : barH) / k;
    const float fit = std::min(1.0f, vertical ? (across - 4) / 36 : (across - 4) / 32);  // a small taskbar: smaller tiles
    WidgetItem none;
    none.offline = true;
    std::vector<const WidgetItem*> list = shown.empty() ? std::vector<const WidgetItem*>{ &none } : shown;
    const float scale = 0.5f * fit, gap = vertical ? 3.0f : 4.0f, edge = look.plate || look.ghost ? 4.0f : 2.0f;
    std::vector<gear::Cfg> cfg;
    float along = edge;
    for (const WidgetItem* it : list) {
        cfg.push_back(Tile(*it, look, vertical, across));
        Spot s;
        s.w = cfg.back().w * scale, s.h = cfg.back().h * scale;
        s.x = vertical ? (across - s.w) / 2 : along, s.y = vertical ? along : (across - s.h) / 2;
        along += (vertical ? s.h : s.w) + gap;
        spots.push_back(s);
    }
    along += edge - gap;
    const int len = (int)std::ceil(along * k);
    auto cv = std::make_unique<Canvas>(vertical ? barW : len, vertical ? len : barH, k);
    cv->Clear(look.clear);
    const float top = vertical ? 0 : look.shift / k;
    if (look.plate) cv->Box(0, vertical ? 0 : 2, cv->w / k, vertical ? along : across - 4, 9, t.bar);
    for (size_t i = 0; i < list.size(); ++i) {
        gear::State& s = g_scenes[Key(*list[i])];
        if (look.hover >= 0) s.hot = i < shown.size() && (int)i == look.hover;
        spots[i].y += top;
        gear::Draw(*cv, spots[i].x, spots[i].y, scale, cfg[i], s);
    }
    if (look.ghost) cv->Dash(0.5f, vertical ? 0.5f : 2.5f, cv->w / k - 1, vertical ? along - 1 : across - 5, 8, 2, 6, 4, t.skyF);
    return cv;
}

// ---- Classic ----

// The devices stand on the taskbar itself: nothing behind them, but a light wash under the mouse and the plate when it
// floats or is asked for.
constexpr float kGlyph = 20, kPad = 4;
float ValueSize(const WidgetItem& it, const Look& look) { return look.smaller ? 13.0f : (it.text.size() > 1 ? 12.0f : 14.0f) + (look.levelBar ? 0 : 2); }
float BarWidth(const WidgetItem& it) { return it.text.empty() ? 32.0f : 36.0f; }

std::unique_ptr<Canvas> ClassicStrip(const std::vector<const WidgetItem*>& shown, int barW, int barH, bool vertical, const Look& look, std::vector<Spot>& spots) {
    const Tok& t = kui::Tokens(kui::kClassic, look.dark);
    Canvas probe(1, 1, look.scale);
    const float k0 = look.scale, room = (vertical ? barW : barH) / k0;
    const float fit = std::min(1.0f, (room - 4) / 32), k = k0 * fit, across = (vertical ? barW : barH) / k;
    probe.k = k;
    const float gap = look.smaller && !look.ring && !look.stacked ? 6.0f : 3.0f, edge = look.plate || look.ghost ? 4.0f : 2.0f;
    const float big = look.smaller ? 16.0f : kGlyph;
    WidgetItem none;
    none.dim = true, none.text = L"\u2013";
    std::vector<const WidgetItem*> list = shown.empty() ? std::vector<const WidgetItem*>{ &none } : shown;

    if (vertical) {  // a block for each device: glyph, value, short bar
        const float w = std::min(36.0f, across - 4), x = (across - w) / 2;
        float y = 2;
        for (size_t i = 0; i < list.size(); ++i) spots.push_back({ x, y, w, 38 }), y += 38;
        const float len = y + 2;
        auto cv = std::make_unique<Canvas>(barW, (int)std::ceil(len * k), k);
        cv->Clear(look.clear);
        if (look.plate) cv->Card(x, 2, w, len - 4, 7, t, t.cap, true);
        for (size_t i = 0; i < list.size(); ++i) {
            const WidgetItem& it = *list[i];
            const float cy = spots[i].y, cx = across / 2;
            if ((int)i == look.hover && !shown.empty()) cv->Box(x + 1, cy + 1, w - 2, 36, 6, kui::Fade(t.fg, 0.08f));
            const Col fg = it.dim ? t.off : Low(it) ? t.bad : t.fg;
            if (look.barOnly && Percent(it) && !Mic(it)) {
                Glyph(*cv, it, cx - 9, cy + 5, 18, fg, look, t);
                Bar(*cv, it, cx - 11, cy + 28, 22, look, t);
                continue;
            }
            Glyph(*cv, it, cx - 8.5f, cy + 2, 17, fg, look, t);
            float size = 12;
            while (size > 6.5f && cv->Width(Value(it), size, 700, kui::Display) > w - 3) size -= 0.5f;
            cv->Text(Value(it), x, cy + 19, w, 13, size, 700, fg, kui::Center, kui::Display);
            if (look.levelBar && !Mic(it)) Bar(*cv, it, cx - 11, cy + 33, 22, look, t);
        }
        return cv;
    }

    const bool stacked = look.stacked && !look.ring;
    float along = edge;
    for (const WidgetItem* it : list) {
        Spot s;
        s.x = along;
        s.h = 32;
        if (look.ring && Percent(*it)) s.w = 32;
        else if (stacked && look.barOnly && Percent(*it) && !Mic(*it)) s.w = 2 * kPad + 22;
        else if (stacked) s.w = 2 * kPad + std::max(17.0f, Reading(probe, *it, 0, 0, 0, 12, look, t, false));
        else {
            const float glyph = it->label.empty() || look.smaller ? big : std::max(18.0f, probe.Width(it->label, 9, 600));
            float text = Reading(probe, *it, 0, 0, 0, ValueSize(*it, look), look, t, false);
            if (look.levelBar && !look.smaller && it->percent >= 0 && !Mic(*it)) text = std::max(text, BarWidth(*it));
            s.w = 2 * kPad + glyph + (look.smaller ? 5 : 6) + text;
        }
        along += s.w + gap;
        spots.push_back(s);
    }
    along += edge - gap;
    auto cv = std::make_unique<Canvas>((int)std::ceil(along * k), barH, k);
    cv->Clear(look.clear);
    const float top = (across - 32) / 2 + look.shift / k;
    if (look.plate) cv->Card(1, top - 3, along - 2, 38, 11, t, t.card);
    for (size_t i = 0; i < list.size(); ++i) {
        const WidgetItem& it = *list[i];
        Spot& s = spots[i];
        s.y = top;
        const bool hot = (int)i == look.hover && !shown.empty();
        const Col fg = it.dim ? t.off : Low(it) ? t.bad : t.fg;
        if (hot) cv->Box(s.x, s.y - 2, s.w, s.h + 4, 6, kui::Fade(t.fg, 0.10f));
        if (look.ring && Percent(it)) {
            const float cx = s.x + 16, cy = s.y + 16;
            const Col own = it.dim || Low(it) || it.charging ? 0 : Own(it, look.dark);
            cv->Arc(cx, cy, 15, 2.5f, 1, t.track);
            if (it.percent > 0) cv->Arc(cx, cy, 15, 2.5f, std::min(it.percent, 100) / 100.0f, own ? own : Level(it, t));
            const float g = look.smaller ? 14.0f : 16.0f;
            Glyph(*cv, it, cx - g / 2, cy - g / 2, g, fg, look, t);
        } else if (stacked && look.barOnly && Percent(it) && !Mic(it)) {
            Glyph(*cv, it, s.x + s.w / 2 - 9, s.y + 2, 18, fg, look, t);
            Bar(*cv, it, s.x + kPad, s.y + 25, 22, look, t);
        } else if (stacked) {
            const float w = Reading(*cv, it, 0, 0, 0, 12, look, t, false);
            Glyph(*cv, it, s.x + s.w / 2 - 8.5f, s.y, 17, fg, look, t);
            Reading(*cv, it, s.x + (s.w - w) / 2, s.y + 18, 14, 12, look, t, true);
        } else {
            float x = s.x + kPad;
            if (it.label.empty() || look.smaller) {
                Glyph(*cv, it, x, s.y + 16 - big / 2, big, fg, look, t);
                x += big;
                if (!it.label.empty())  // two of a kind: a tiny name on the corner of the icon
                    cv->Edged(it.label, x + 3, s.y + 16 + big / 2 + 2.5f, 7, 600, fg, t.bar, 2, kui::Right);
            } else {  // two of a kind: a short name under the glyph
                const float w = std::max(18.0f, cv->Width(it.label, 9, 600));
                Glyph(*cv, it, x + w / 2 - 9, s.y + 1, 18, fg, look, t);
                cv->Text(it.label, x, s.y + 20, w + 1, 11, 9, 600, it.dim ? t.off : t.sub, kui::Center);
                x += w;
            }
            x += look.smaller ? 5 : 6;
            const bool bar = look.levelBar && it.percent >= 0 && !Mic(it);
            Reading(*cv, it, x, s.y + (bar ? 5 : 7), 16, ValueSize(it, look), look, t, true);
            if (bar) Bar(*cv, it, x, s.y + 24, look.smaller ? cv->Width(Value(it) + (look.percentSign && Percent(it) ? L"%" : L""), 13, 400) : BarWidth(it), look, t);
        }
    }
    if (look.ghost) cv->Dash(0, top - 4, along, 40, 12, 1.2f, 4, 3, t.sky);
    return cv;
}

}  // namespace

const char* IconName(const WidgetItem& it) {
    if (it.icon) return it.icon;
    switch (it.kind) {
        case DeviceKind::Mouse: return "mouse";
        case DeviceKind::Headset: return "headset";
        case DeviceKind::Keyboard: return "keyboard";
        case DeviceKind::Gamepad: return "gamepad";
        case DeviceKind::Phone: return "phone";
        case DeviceKind::Microphone: return it.alert ? "micoff" : "mic";
        case DeviceKind::Speaker: return "speaker";
        case DeviceKind::Touchpad: return "touchpad";
        default: return it.bluetooth ? "bt" : "device";
    }
}

const char* DeviceIcon(const DeviceStatus& d) {
    WidgetItem it;
    it.kind = d.kind, it.bluetooth = d.via == L"Bluetooth";
    for (const auto& b : d.batteries)
        if (b.name == L"Left" || b.name == L"Right") it.icon = "buds";
    return IconName(it);
}

std::vector<float> Levels(const std::vector<battery_history::Sample>& p, long long since, long long now, int n) {
    std::vector<float> out;
    if (p.size() < 2 || n < 2) return out;
    size_t j = 0;
    for (int i = 0; i < n; ++i) {
        const double at = since + (double)(now - since) * i / (n - 1);
        while (j + 1 < p.size() && (double)p[j + 1].timestamp <= at) ++j;
        const auto &a = p[j], &b = p[std::min(j + 1, p.size() - 1)];
        const double gap = (double)(b.timestamp - a.timestamp), part = gap > 0 ? std::min(1.0, std::max(0.0, (at - a.timestamp) / gap)) : 0;
        out.push_back((float)(a.percent + (b.percent - a.percent) * part));
    }
    return out;
}

std::unique_ptr<Canvas> Strip(const std::vector<WidgetItem>& items, int barW, int barH, const Look& look, const std::wstring& monitor, std::vector<RECT>& rects) {
    rects.assign(items.size(), RECT{});
    const bool vertical = barH > barW;
    std::vector<const WidgetItem*> shown;
    std::vector<int> index;
    Look l = look;
    l.hover = -1;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& h = items[i].hiddenOn;
        if (!monitor.empty() && std::find(h.begin(), h.end(), monitor) != h.end()) continue;
        if ((int)i == look.hover) l.hover = (int)shown.size();
        shown.push_back(&items[i]), index.push_back((int)i);
    }
    if (vertical) l.ring = l.stacked = false;
    std::vector<Spot> spots;
    auto cv = look.style == kui::kClassic ? ClassicStrip(shown, barW, barH, vertical, l, spots) : PixelStrip(shown, barW, barH, vertical, l, spots);
    // Neighbouring areas meet halfway, so there is no dead gap under the mouse.
    for (size_t i = 0; i < shown.size(); ++i) {
        const Spot& s = spots[i];
        const bool first = i == 0, last = i + 1 == shown.size();
        const float a = vertical ? s.y : s.x, b = a + (vertical ? s.h : s.w);
        const int from = first ? 0 : cv->P((a + (vertical ? spots[i - 1].y + spots[i - 1].h : spots[i - 1].x + spots[i - 1].w)) / 2);
        const int to = last ? (vertical ? cv->h : cv->w) : cv->P((b + (vertical ? spots[i + 1].y : spots[i + 1].x)) / 2);
        rects[index[i]] = vertical ? RECT{ 0, from, cv->w, to } : RECT{ from, 0, to, cv->h };
    }
    return cv;
}

// ---- the hover card ----

namespace {

constexpr float kCardW = 314;

// Levels of the last day at even steps, for the scenes: the last known one between two readings.
std::vector<float> Even(const WidgetItem& it, int n) {
    std::vector<float> out;
    if (it.trend.empty() || it.percent < 0) return out;
    std::vector<std::pair<double, double>> p;
    for (const auto& q : it.trend) p.push_back({ (double)q.first, (double)q.second });
    p.push_back({ 0, (double)it.percent });
    for (int i = 0; i < n; ++i) {
        const double at = -86400.0 * (n - 1 - i) / (n - 1);
        size_t j = 0;
        while (j + 1 < p.size() && p[j + 1].first < at) ++j;
        if (at <= p.front().first || j + 1 >= p.size()) out.push_back((float)(at <= p.front().first ? p.front().second : p.back().second));
        else {
            const double d = p[j + 1].first - p[j].first;
            out.push_back((float)(d > 0 ? p[j].second + (p[j + 1].second - p[j].second) * (at - p[j].first) / d : p[j + 1].second));
        }
    }
    return out;
}

std::wstring Joined(const std::vector<std::wstring>& parts) {
    std::wstring s;
    for (const auto& p : parts)
        if (!p.empty()) s += (s.empty() ? L"" : L" \u00B7 ") + p;
    return s;
}

std::unique_ptr<Canvas> PixelCard(const WidgetItem* it, const std::wstring& message, bool chart, const Look& look, RECT& body) {
    gear::Cfg c;
    c.w = kCardW, c.h = 400, c.c = 6, c.live = true, c.xmas = look.style == kui::kXmas;
    c.sub = message;
    std::wstring name = L"\x1";
    if (!it) {
        c.h = 192, c.scene = gear::Scene::Radar, c.cx = 0.76f, c.id = "device", c.st = gear::St::Unknown, c.noValue = true;
        c.title = T(L"No devices"), c.sub = T(L"No battery info found");
    } else {
        name += it->name;
        c.id = SceneId(*it), c.st = SceneState(*it), c.v = (float)std::max(0, it->percent), c.steps = it->steps;
        c.title = it->name, c.note = it->side;
        std::vector<std::wstring> sub{ it->via };
        for (const auto& r : it->rows)
            if (sub.size() < 2) sub.push_back(r.first + L" " + r.second);
        if (it->full && !it->side.empty()) sub = { it->via, it->side }, c.note.clear();  // the device floats where the note is
        c.sub = Joined(sub);
        if (Mic(*it)) {
            c.h = 192, c.v = it->alert ? 18.0f : 100.0f, c.ownValue = true, c.value = it->text, c.fs = 44, c.vy = 118, c.noHat = true, c.sx = 42, c.sub = it->side;
        } else if (!it->buds.empty()) {
            c.scene = gear::Scene::Trio, c.id = "buds", c.ownValue = false;
            c.note.clear();
            for (const auto& b : it->buds) c.parts.push_back({ b.icon, std::max(0, b.percent), b.charging });
            if (!it->side.empty()) c.sub = Joined({ it->via, it->side });
        } else if (it->steps || (!it->text.empty() && it->percent < 0)) {
            c.ownValue = true, c.value = it->offline ? L"\u2013" : it->text, c.fs = 52, c.top = 0.36f;
        } else if (chart && (c.hist = Even(*it, 24)).size() > 1 && !it->asleep) {
            c.axis = true, c.top = 0.42f;
            if (it->hoursLeft > 0 && !it->charging) c.fore = "x";
        } else {
            c.hist.clear(), c.top = 0.44f;
        }
    }
    float size = c.titleSize;
    Canvas probe(1, 1, look.scale);
    while (size > 15 && probe.Width(c.title, size, 800, kui::Display) > c.w - 40) size -= 1;
    c.titleSize = size;
    auto cv = std::make_unique<Canvas>((int)(c.w * look.scale + 0.5f), (int)(c.h * look.scale + 0.5f), look.scale);
    cv->Clear(0);
    gear::Draw(*cv, 0, 0, 1, c, g_scenes[name]);
    body = { 0, 0, cv->w, cv->h };
    return cv;
}

// Runs twice: without a canvas to draw on (`draw` false) for the height, then to draw.
struct CardPen {
    Canvas& cv;
    const Tok& t;
    const Look& look;
    float x, y, w;
    bool draw;

    void Head(const char* icon, const WidgetItem* it, const std::wstring& name, const std::wstring& right, bool low) {
        const float rw = right.empty() ? 0 : cv.Width(right, 12, 400);
        if (draw) {
            WidgetItem plain = it ? *it : WidgetItem{};
            plain.dim = plain.charging = false, plain.icon = icon;
            Glyph(cv, plain, x + 4, y + 4, 18, low ? t.bad : t.fg, look, t);
            cv.Text(name, x + 30, y + 3, w - 34 - (rw ? rw + 10 : 0), 20, 14, 700, t.fg);
            cv.Text(right, x + w - 4 - rw, y + 3, 0, 20, 12, 400, t.sub);
        }
        y += 23;
    }
    void Gap(float g) { y += g; }
    void Rows(const std::vector<std::pair<std::wstring, std::wstring>>& r) {
        for (size_t i = 0; i < r.size(); ++i) {
            if (draw) {
                const float lw = std::min(cv.Width(r[i].first, 13, 400), w * 0.6f);
                cv.Text(r[i].first, x + 4, y + 9, lw + 1, 17, 13, 400, t.sub);
                cv.Text(r[i].second, x + 16 + lw, y + 9, w - 20 - lw, 17, 13, 600, t.fg, kui::Right);
                if (i + 1 < r.size()) cv.Box(x + 4, y + 35, w - 8, 1, 0, t.line);
            }
            y += i + 1 < r.size() ? 36.0f : 35.0f;
        }
    }
    void Chart(const WidgetItem& it, Col c) {
        const float X = x + 10, Y = y + 10, W = w - 20, H = 72;
        const bool fore = it.hoursLeft > 0 && !it.charging;
        const float pw = fore ? W * 0.45f : W - 4;
        if (draw) {
            cv.Box(x, y, w, 112, 8, t.well);
            for (float g : { 4.0f, H / 2, H - 4 }) cv.Box(X, Y + g - 0.5f, W, 1, 0, t.line);
            auto py = [&](double v) { return Y + 4 + (float)(100 - v) / 100 * (H - 8); };
            std::vector<POINTFLOAT> run;
            double before = 0;
            auto flush = [&] {
                if (run.size() > 1) {
                    std::vector<POINTFLOAT> area = run;
                    area.push_back({ run.back().x, Y + H - 4 }), area.push_back({ run.front().x, Y + H - 4 });
                    cv.Poly(area, kui::Fade(c, 0.18f));
                    cv.Polyline(run, 2, c);
                }
                run.clear();
            };
            auto add = [&](double at, double v) {  // readings more than 12 hours apart are not joined
                if (!run.empty() && at - before > 12 * 3600) flush();
                run.push_back({ X + (float)(1 + std::max(at, -86400.0) / 86400) * pw, py(v) });
                before = at;
            };
            for (const auto& p : it.trend) add((double)p.first, p.second);
            add(0, it.percent);
            flush();
            const float nx = X + pw, ny = py(it.percent);
            if (fore) {
                const float ex = X + W - 5, ey = Y + H - 4, len = std::hypot(ex - nx, ey - ny);
                for (float d = 0; d < len; d += 8) {
                    const float e = std::min(d + 4, len);
                    cv.Line(nx + (ex - nx) * d / len, ny + (ey - ny) * d / len, nx + (ex - nx) * e / len, ny + (ey - ny) * e / len, 2, c);
                }
                cv.Disc(ex, ey - 1, 3, c);
            }
            cv.Disc(nx, ny, 4, c);
            const float ly = Y + H + 5, a = cv.Width(T(L"24h ago"), 11, 400), n = cv.Width(T(L"Now"), 11, 400);
            cv.Text(T(L"24h ago"), X, ly, 0, 15, 11, 400, t.sub);
            cv.Text(T(L"Now"), fore ? std::max(X + a + 8, nx - n / 2) : X + W - n, ly, 0, 15, 11, 400, t.sub);
            if (fore) cv.Text(it.hoursLeftText, X + W - cv.Width(it.hoursLeftText, 11, 400), ly, 0, 15, 11, 400, t.sub);
        }
        y += 112;
    }
};

float ClassicCardBody(Canvas& cv, const WidgetItem* it, const std::wstring& message, bool chart, const Look& look, const Tok& t, float x0, float y0, bool draw) {
    CardPen p{ cv, t, look, x0 + 16, y0 + 16, kCardW - 32, draw };
    if (!it) {
        std::wstring head = T(L"No devices with battery info found"), sub = T(L"Right-click to request support");
        (void)message;
        const float h = p.cv.Para(head, 0, 0, p.w - 44, 13, 18, 700, 0);
        if (draw) {
            cv.Icon("device", p.x + 4, p.y + 4 + (h + 18 - 24) / 2, 24, t.sub);
            cv.Para(head, p.x + 40, p.y + 4, p.w - 44, 13, 18, 700, t.fg);
            cv.Text(sub, p.x + 40, p.y + 4 + h, p.w - 44, 18, 13, 400, t.sub);
        }
        return p.y + h + 26 + 16 - y0;
    }
    const bool low = Low(*it);
    p.Head(IconName(*it), it, it->name, Mic(*it) ? std::wstring() : it->via, low);
    if (Mic(*it)) {
        p.Gap(10);
        if (draw) cv.Text(it->text, p.x + 4, p.y, p.w - 8, 29, 22, 700, low ? t.bad : t.fg);
        p.Gap(29);
        if (draw) cv.Text(it->side, p.x + 4, p.y + 4, p.w - 8, 17, 12, 400, t.sub);
        return p.y + 21 + 16 - y0;
    }
    const Col c = Level(*it, t);
    p.Gap(14);
    if (!it->buds.empty()) {
        const float n = (float)it->buds.size(), w = (p.w - 8 * (n - 1)) / n;
        for (size_t i = 0; draw && i < it->buds.size(); ++i) {
            const auto& b = it->buds[i];
            const float bx = p.x + i * (w + 8), by = p.y;
            cv.Box(bx, by, w, 75, 8, t.well);
            cv.Text(b.name, bx + 10, by + 12, w - 38, 16, 12, 600, t.sub);
            if (b.charging) cv.Bolt(bx + w - 23, by + 13.5f, 13, t.sky);
            else cv.Icon(b.icon, bx + w - 26, by + 12, 16, t.fg);
            const std::wstring v = b.percent >= 0 ? std::to_wstring(b.percent) : L"?";
            const float vw = cv.Edged(v, bx + 10, by + 56 - 0.5f, 22, 700, b.percent >= 0 ? t.fg : t.off, 0, 0);
            if (b.percent >= 0) cv.Edged(L"%", bx + 13 + vw, by + 55.5f, 12, 600, t.sub, 0, 0);
            cv.Box(bx + 10, by + 63, w - 20, 5, 3, t.track);
            if (b.percent > 0) cv.Box(bx + 10, by + 63, (w - 20) * b.percent / 100, 5, 3, b.charging ? t.skyF : b.percent <= 30 ? t.warnF : t.goodF);
        }
        p.Gap(79);
    } else if (it->steps) {
        if (draw) {
            cv.Text(it->text, p.x + 4, p.y, p.w - 8, 44, 34, 700, low ? t.bad : it->dim ? t.off : t.fg);
            const float w = (p.w - 8 - 8) / 3;
            for (int i = 0; i < 3; ++i) cv.Box(p.x + 4 + i * (w + 4), p.y + 56, w, 6, 3, i < it->steps ? c : t.track);
        }
        p.Gap(62);
    } else {
        if (draw) {
            const std::wstring v = Value(*it);
            const Col vc = low ? t.bad : it->dim ? t.off : t.fg;
            const float size = v.size() > 5 ? 30.0f : 44.0f, vw = cv.Edged(v, p.x + 4, p.y + 40, size, 700, vc, 0, 0, kui::Left, -0.02f * size);
            float used = vw;
            if (Percent(*it)) used += 4 + cv.Edged(L"%", p.x + 8 + vw, p.y + 40, 16, 600, low ? t.bad : t.sub, 0, 0);
            const Col rc = low ? t.bad : it->full ? t.good : it->charging ? t.sky : t.sub;
            const std::wstring& side = it->side;
            const float mark = it->full ? 18.0f : it->charging ? 17.0f : 0.0f, room = p.w - 8 - used - 12 - mark, sw = std::min(room, cv.Width(side, 12, 600));
            if (!side.empty() && room > 30) {
                cv.Text(side, p.x + p.w - 4 - sw, p.y + 26, sw + 1, 18, 12, 600, rc);
                if (it->full) cv.Icon("check", p.x + p.w - 4 - sw - 18, p.y + 28, 14, t.good, 3);
                else if (it->charging) cv.Bolt(p.x + p.w - 4 - sw - 17, p.y + 28.5f, 13, t.sky);
            }
            cv.Box(p.x + 4, p.y + 54, p.w - 8, 6, 3, t.track);
            if (it->percent > 0) cv.Box(p.x + 4, p.y + 54, std::max(6.0f, (p.w - 8) * std::min(it->percent, 100) / 100), 6, 3, c);
        }
        p.Gap(60);
        if (chart && it->percent >= 0 && !it->asleep && !it->full && (!it->trend.empty() || it->hoursLeft > 0)) {
            p.Gap(14);
            p.Chart(*it, c);
        }
    }
    if (!it->buds.empty() && chart && !it->trend.empty() && it->percent >= 0) {
        p.Gap(14);
        p.Chart(*it, c);
    }
    if (!it->rows.empty()) {
        p.Gap(10);
        p.Rows(it->rows);
        p.Gap(-4);
    }
    return p.y + 16 - y0;
}

}  // namespace

std::unique_ptr<Canvas> Card(const WidgetItem* it, const std::wstring& message, bool chart, const Look& look, RECT& body) {
    if (look.style != kui::kClassic) return PixelCard(it, message, chart, look, body);
    const Tok& t = kui::Tokens(kui::kClassic, look.dark);
    Canvas probe(1, 1, look.scale);
    const float h = ClassicCardBody(probe, it, message, chart, look, t, 0, 0, false), m = 28;  // room for the shadow
    auto cv = std::make_unique<Canvas>((int)std::ceil((kCardW + 2 * m) * look.scale), (int)std::ceil((h + 2 * m + 8) * look.scale), look.scale);
    cv->Clear(0);
    cv->Card(m, m - 8, kCardW, h, 24, t, t.card, true);
    ClassicCardBody(*cv, it, message, chart, look, t, m, m - 8, true);
    body = { cv->P(m), cv->P(m - 8), cv->P(m + kCardW), cv->P(m - 8 + h) };
    return cv;
}

// ---- motion ----

void Step(unsigned ms) {
    g_clock += ms;
    for (auto& s : g_scenes) s.second.t += ms / 1000.0;
}

unsigned Next(const std::vector<WidgetItem>& items, const Look& look, bool card) {
    if (look.style == kui::kClassic) {
        for (const auto& it : items)
            if (look.animate && it.charging && !it.full) return 100;
        return 0;
    }
    if (kui::MotionOff()) return 0;
    return card || look.hover >= 0 ? 80 : 140;
}

void Splash(const WidgetItem& it) {
    gear::State& s = g_scenes[Key(it)];
    s.splash = true, s.splashX = 14, s.splashY = 8, s.splashAt = s.t;
}

void Forget() { g_scenes.clear(); }

}  // namespace strip_view
