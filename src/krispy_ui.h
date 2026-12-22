#pragma once
// Drawing for the suite's redesigned look: the colours of the three styles, and a canvas that
// draws boxes, SVG paths, icons and text in design pixels at any scaling. Plain GDI bitmaps and a small rasteriser of
// its own: no GDI+, no Direct2D, nothing kept but a few fonts and icon masks.
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace kui {

using Col = std::uint32_t;  // 0xAARRGGBB, straight alpha
constexpr Col X(std::uint32_t rgb) { return 0xFF000000u | rgb; }
constexpr Col XA(std::uint32_t rgb, float a) { return ((std::uint32_t)(a * 255.0f + 0.5f) << 24) | rgb; }
constexpr Col Fade(Col c, float a) { return ((std::uint32_t)((c >> 24) * a + 0.5f) << 24) | (c & 0xFFFFFF); }
Col Mix(Col a, Col b, float t);
inline COLORREF Ref(Col c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

// ---- the styles ----
enum Style : int { kClassic = 0, kPixel = 1, kXmas = 2, kStyleCount = 3 };

struct Tok {
    Col page, bar, cap, card, win, well, panel, fg, sub, off, track, line, acc, sky, skyBg, good, warn, bad, badBg, btn, pri,
        priFg, field, sel, wall, goodF, skyF, warnF, badF;  // ...F: the shade for fills; the plain one is for text
    bool dark, flat;                                        // flat: no edges or shadows (Pixel, Christmas)
};
const Tok& Tokens(int style, bool dark);  // Pixel and Christmas have one look for both themes

// The style kept in `name` (REG_DWORD under HKCU\Software\WirelessBattery); before it was ever chosen, the one Krispy
// Widgets uses (WidgetsStyle), so the suite matches from the start.
int LoadStyle(const wchar_t* name);
void SaveStyle(const wchar_t* name, int style);
bool AppsDark();  // Windows' "app mode"

bool MotionOff();  // Windows' animation effects are off

// ---- paths ----
struct Xf {  // x' = a x + c y + e, y' = b x + d y + f
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Xf Then(const Xf& o) const;
    static Xf Move(float x, float y) { return { 1, 0, 0, 1, x, y }; }
    static Xf Scale(float x, float y) { return { x, 0, 0, y, 0, 0 }; }
    static Xf Turn(float degrees);
};

// The 24 unit stroke icons of the design, by name ("mouse", "check", ...); null when there is none.
const char* IconPath(const char* name);
extern const char* const kBolt;  // the filled charging bolt, 24 units

enum Align : int { Left = 0, Center = 1, Right = 2 };
enum Face : int { Auto = 0, Display = 1, Body = 2 };

// ---- the canvas ----
// Every coordinate is in design px (96 dpi), scaled by `k`. Pixels are premultiplied, so the bitmap can go straight to
// UpdateLayeredWindow; Blit() copies an opaque one to a window.
class Canvas {
public:
    int w, h;  // real px
    float k;
    HDC dc = nullptr;
    std::uint32_t* px = nullptr;
    // Right-to-left languages: everything is drawn mirrored across this width (design px); 0: not.
    float mirror = 0;

    Canvas(int width, int height, float scale);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    void Clear(Col c);
    void Clip(float x, float y, float cw, float ch);  // from here on only inside; Unclip(): everywhere
    void Unclip();

    void Box(float x, float y, float bw, float bh, float r, Col c);
    void Ring(float x, float y, float bw, float bh, float r, float t, Col c);  // an outline `t` wide, inside the box
    void Dash(float x, float y, float bw, float bh, float r, float t, float on, float off, Col c);
    void Shadow(float x, float y, float bw, float bh, float r, float blur, float dy, Col c);
    // A card as the style has it: the plate, with an edge, and a shadow when `floating`.
    void Card(float x, float y, float bw, float bh, float r, const Tok& t, Col fill, bool floating = false);
    void Disc(float cx, float cy, float r, Col c);
    // Part 0..1 of a circle from 12 o'clock, `t` wide, `r` to its middle line, with round ends.
    void Arc(float cx, float cy, float r, float t, float part, Col c, float from = 0);
    void Line(float x0, float y0, float x1, float y1, float t, Col c);
    // An SVG path placed by `m` (into design px). Stroke 0: filled; else its width in the path's units.
    void Path(const char* d, const Xf& m, Col c, float stroke = 0);
    void Poly(const std::vector<POINTFLOAT>& p, Col c);  // filled, design px
    void Polyline(const std::vector<POINTFLOAT>& p, float t, Col c);
    void Icon(const char* name, float x, float y, float size, Col c, float stroke = 2);
    void Bolt(float x, float y, float size, Col c);
    void Hicon(HICON icon, float x, float y, float size, float alpha = 1);

    // One line of text, its middle at the middle of (y, bh); cut with an ellipsis at bw (0: no limit). Returns its width.
    float Text(const std::wstring& s, float x, float y, float bw, float bh, float size, int weight, Col c, Align a = Left,
               Face face = Auto);
    // Wrapped text; returns its height. Transparent colour: only measured.
    float Para(const std::wstring& s, float x, float y, float bw, float size, float lineHeight, int weight, Col c, Align a = Left,
               int maxLines = 99);
    float Width(const std::wstring& s, float size, int weight, Face face = Auto) const;

    // Text on a baseline with an outline `edge` wide around it (the pixel scenes' numbers). x is its left, middle or right.
    float Edged(const std::wstring& s, float x, float baseline, float size, int weight, Col c, Col edgeCol, float edge, Align a = Left,
                float tracking = 0);
    // Another canvas's picture (real px), its corners rounded by `r` design px.
    void Stamp(const Canvas& from, float x, float y, float r, float alpha = 1);

    void Put(int x, int y, Col c);  // one real px, blended
    void FillPx(int x, int y, int cw, int ch, Col c);  // a real px rectangle, blended
    void Dim(float alpha);          // the whole picture's opacity
    void Blit(HDC to, int x, int y) const;
    bool Save(const wchar_t* bmpPath) const;  // for the render tests
    int P(float v) const { return (int)(v * k + (v < 0 ? -0.5f : 0.5f)); }

private:
    HBITMAP bmp_ = nullptr;
    HGDIOBJ old_ = nullptr;
    RECT clip_;
    void Cover(int x, int y, int cw, int ch, const std::vector<unsigned char>& mask, Col c);
    void Shape(const std::vector<std::vector<POINTFLOAT>>& polys, Col c);
};

// A box with a cell of `cell` px cut out of each corner.
void Notched(Canvas& c, float x, float y, float w, float h, float cell, Col col);
// Classic 40 x 22, Pixel 44 x 24, ending at `right`, its middle at `cy`. `on`: 0..1 on its way.
void Switch(Canvas& c, float right, float cy, float on, int style, const Tok& t);
void Radio(Canvas& c, float x, float cy, bool on, int style, const Tok& t);  // 18 (Pixel: 20) wide

// Devices as Windows' own symbols (Segoe Fluent Icons) instead of our drawings: Canvas::Icon's "mouse", "keyboard"...
void WindowsIcons(bool on);
float TextWidth(const std::wstring& s, float px, int weight, Face face = Auto);  // in real px
// Drops the kept fonts, masks and scratch bitmap (a window that used many has closed).
void Trim();

}  // namespace kui
