// Small flags for the Language menu, drawn with GDI instead of shipped as images, so the exe stays tiny.
// Each flag is drawn 4x larger and scaled down with HALFTONE, which smooths the edges of stars and circles.
// A language file a user adds has no flag here and is listed with its name only.
#include "flags.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>

namespace {

constexpr int kScale = 4;

struct Canvas {
    HDC dc;
    int w, h;  // in the 4x drawing
    void Rect(double x0, double y0, double x1, double y1, COLORREF c) const {
        RECT r{ (int)std::lround(x0 * w), (int)std::lround(y0 * h), (int)std::lround(x1 * w), (int)std::lround(y1 * h) };
        HBRUSH b = CreateSolidBrush(c);
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    void Poly(const POINT* p, int n, COLORREF c) const {
        HBRUSH b = CreateSolidBrush(c);
        HPEN pen = CreatePen(PS_SOLID, 1, c);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
        Polygon(dc, p, n);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(pen);
    }
    // A circle centred at (cx, cy) with radius r as a fraction of the height.
    void Circle(double cx, double cy, double r, COLORREF c) const {
        int x = (int)std::lround(cx * w), y = (int)std::lround(cy * h), rr = (int)std::lround(r * h);
        HBRUSH b = CreateSolidBrush(c);
        HPEN pen = CreatePen(PS_SOLID, 1, c);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
        Ellipse(dc, x - rr, y - rr, x + rr + 1, y + rr + 1);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(pen);
    }
    // A five-pointed star centred at (cx, cy), outer radius r as a fraction of the height.
    void Star(double cx, double cy, double r, COLORREF c, double turn = 0) const {
        POINT p[10];
        for (int i = 0; i < 10; i++) {
            double a = -3.14159265358979 / 2 + turn + i * 3.14159265358979 / 5;
            double rad = (i % 2 ? r * 0.4 : r) * h;
            p[i] = { (LONG)std::lround(cx * w + rad * std::cos(a)), (LONG)std::lround(cy * h + rad * std::sin(a)) };
        }
        Poly(p, 10, c);
    }
    void Line(double x0, double y0, double x1, double y1, double width, COLORREF c) const {
        HPEN pen = CreatePen(PS_SOLID, (int)std::lround(width * h), c);
        HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, (int)std::lround(x0 * w), (int)std::lround(y0 * h), nullptr);
        LineTo(dc, (int)std::lround(x1 * w), (int)std::lround(y1 * h));
        SelectObject(dc, op);
        DeleteObject(pen);
    }
    void Stripes(std::initializer_list<COLORREF> colors, bool vertical) const {
        double n = (double)colors.size(), i = 0;
        for (COLORREF c : colors) {
            if (vertical) Rect(i / n, 0, (i + 1) / n, 1, c);
            else Rect(0, i / n, 1, (i + 1) / n, c);
            i++;
        }
    }
};

constexpr COLORREF White = RGB(255, 255, 255), Red = RGB(206, 17, 38), Blue = RGB(0, 56, 168),
                   Green = RGB(0, 135, 81), Yellow = RGB(255, 206, 0), Black = RGB(20, 20, 20);

// Returns false for a code without a flag.
bool Draw(const std::wstring& code, const Canvas& c) {
    if (code == L"en") {  // United Kingdom
        c.Rect(0, 0, 1, 1, RGB(1, 33, 105));
        c.Line(0, 0, 1, 1, 0.2, White);
        c.Line(1, 0, 0, 1, 0.2, White);
        c.Line(0, 0, 1, 1, 0.07, RGB(200, 16, 46));
        c.Line(1, 0, 0, 1, 0.07, RGB(200, 16, 46));
        c.Rect(0.42, 0, 0.58, 1, White);
        c.Rect(0, 0.36, 1, 0.64, White);
        c.Rect(0.45, 0, 0.55, 1, RGB(200, 16, 46));
        c.Rect(0, 0.41, 1, 0.59, RGB(200, 16, 46));
    } else if (code == L"ar") {  // Saudi Arabia: the script and sword reduced to two white strokes
        c.Rect(0, 0, 1, 1, RGB(0, 108, 53));
        c.Rect(0.25, 0.3, 0.75, 0.48, White);
        c.Rect(0.25, 0.64, 0.75, 0.7, White);
    } else if (code == L"cs") {  // Czechia
        c.Stripes({ White, RGB(215, 20, 26) }, false);
        POINT p[] = { { 0, 0 }, { c.w / 2, c.h / 2 }, { 0, c.h } };
        c.Poly(p, 3, RGB(17, 69, 126));
    } else if (code == L"de") {
        c.Stripes({ Black, RGB(221, 0, 0), RGB(255, 206, 0) }, false);
    } else if (code == L"es") {
        c.Rect(0, 0, 1, 1, RGB(170, 21, 27));
        c.Rect(0, 0.25, 1, 0.75, RGB(241, 191, 0));
    } else if (code == L"fa") {  // Iran
        c.Stripes({ RGB(35, 159, 64), White, RGB(218, 0, 0) }, false);
        c.Circle(0.5, 0.5, 0.1, RGB(218, 0, 0));
    } else if (code == L"fr") {
        c.Stripes({ RGB(0, 35, 149), White, RGB(237, 41, 57) }, true);
    } else if (code == L"he") {  // Israel
        const COLORREF b = RGB(0, 56, 184);
        c.Rect(0, 0, 1, 1, White);
        c.Rect(0, 0.1, 1, 0.24, b);
        c.Rect(0, 0.76, 1, 0.9, b);
        for (int up = 0; up < 2; up++) {  // Star of David: two outlined triangles
            double s = up ? -1 : 1, r = 0.2;
            POINT t[4];
            for (int i = 0; i < 3; i++) {
                double a = s * (-3.14159265358979 / 2) + i * 2 * 3.14159265358979 / 3;
                t[i] = { (LONG)std::lround(0.5 * c.w + r * c.h * std::cos(a)), (LONG)std::lround(0.5 * c.h + r * c.h * std::sin(a)) };
            }
            t[3] = t[0];
            HPEN pen = CreatePen(PS_SOLID, std::max(1, c.h / 16), b);
            HGDIOBJ op = SelectObject(c.dc, pen);
            Polyline(c.dc, t, 4);
            SelectObject(c.dc, op);
            DeleteObject(pen);
        }
    } else if (code == L"hu") {
        c.Stripes({ RGB(206, 41, 57), White, RGB(71, 112, 80) }, false);
    } else if (code == L"id") {
        c.Stripes({ RGB(206, 17, 38), White }, false);
    } else if (code == L"it-it" || code == L"it") {
        c.Stripes({ RGB(0, 146, 70), White, RGB(206, 43, 55) }, true);
    } else if (code == L"ja") {
        c.Rect(0, 0, 1, 1, White);
        c.Circle(0.5, 0.5, 0.3, RGB(188, 0, 45));
    } else if (code == L"ko") {  // South Korea: the taegeuk and four short bars for the trigrams
        c.Rect(0, 0, 1, 1, White);
        c.Circle(0.5, 0.5, 0.25, RGB(0, 71, 160));
        int x = c.w / 2, y = c.h / 2, r = c.h / 4;
        HBRUSH b = CreateSolidBrush(RGB(205, 46, 58));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(205, 46, 58));
        HGDIOBJ ob = SelectObject(c.dc, b), op = SelectObject(c.dc, pen);
        Chord(c.dc, x - r, y - r, x + r + 1, y + r + 1, x + r, y, x - r, y);  // top half red
        SelectObject(c.dc, ob);
        SelectObject(c.dc, op);
        DeleteObject(b);
        DeleteObject(pen);
        c.Line(0.17, 0.2, 0.27, 0.12, 0.1, Black);
        c.Line(0.73, 0.12, 0.83, 0.2, 0.1, Black);
        c.Line(0.17, 0.8, 0.27, 0.88, 0.1, Black);
        c.Line(0.73, 0.88, 0.83, 0.8, 0.1, Black);
    } else if (code == L"nl") {
        c.Stripes({ RGB(174, 28, 40), White, RGB(33, 70, 139) }, false);
    } else if (code == L"pl") {
        c.Stripes({ White, RGB(220, 20, 60) }, false);
    } else if (code == L"pt-br") {  // Brazil
        c.Rect(0, 0, 1, 1, RGB(0, 156, 59));
        POINT p[] = { { c.w / 2, c.h / 10 }, { c.w * 9 / 10, c.h / 2 }, { c.w / 2, c.h * 9 / 10 }, { c.w / 10, c.h / 2 } };
        c.Poly(p, 4, RGB(255, 223, 0));
        c.Circle(0.5, 0.5, 0.22, RGB(0, 39, 118));
    } else if (code == L"ro") {
        c.Stripes({ RGB(0, 43, 127), RGB(252, 209, 22), RGB(206, 17, 38) }, true);
    } else if (code == L"ru") {
        c.Stripes({ White, RGB(0, 57, 166), RGB(213, 43, 30) }, false);
    } else if (code == L"sv") {  // Sweden
        c.Rect(0, 0, 1, 1, RGB(0, 106, 167));
        c.Rect(0.3, 0, 0.44, 1, RGB(254, 204, 0));
        c.Rect(0, 0.4, 1, 0.6, RGB(254, 204, 0));
    } else if (code == L"th") {
        c.Rect(0, 0, 1, 1, RGB(165, 25, 49));
        c.Rect(0, 1.0 / 6, 1, 5.0 / 6, White);
        c.Rect(0, 2.0 / 6, 1, 4.0 / 6, RGB(45, 42, 74));
    } else if (code == L"tr") {
        const COLORREF r = RGB(227, 10, 23);
        c.Rect(0, 0, 1, 1, r);
        c.Circle(0.38, 0.5, 0.25, White);
        c.Circle(0.43, 0.5, 0.2, r);
        c.Star(0.6, 0.5, 0.13, White, -3.14159265358979 / 2);
    } else if (code == L"uk") {  // Ukrainian (the code is the language's, not the United Kingdom's)
        c.Stripes({ RGB(0, 87, 183), RGB(255, 215, 0) }, false);
    } else if (code == L"vi") {
        c.Rect(0, 0, 1, 1, RGB(218, 37, 29));
        c.Star(0.5, 0.52, 0.32, RGB(255, 255, 0));
    } else if (code == L"zh-cn") {
        c.Rect(0, 0, 1, 1, RGB(222, 41, 16));
        c.Star(0.17, 0.27, 0.17, RGB(255, 222, 0));
        c.Star(0.33, 0.1, 0.06, RGB(255, 222, 0));
        c.Star(0.4, 0.22, 0.06, RGB(255, 222, 0));
        c.Star(0.4, 0.38, 0.06, RGB(255, 222, 0));
        c.Star(0.33, 0.48, 0.06, RGB(255, 222, 0));
    } else if (code == L"zh-tw") {
        c.Rect(0, 0, 1, 1, RGB(254, 0, 0));
        c.Rect(0, 0, 0.5, 0.5, RGB(0, 0, 149));
        c.Star(0.25, 0.25, 0.17, White);
        c.Circle(0.25, 0.25, 0.08, RGB(0, 0, 149));
        c.Circle(0.25, 0.25, 0.06, White);
    } else {
        return false;
    }
    return true;
}

HBITMAP Make(const std::wstring& code) {
    HDC screen = GetDC(nullptr);
    int dpi = GetDeviceCaps(screen, LOGPIXELSY);
    const int h = std::max(10, MulDiv(14, dpi, 96)), w = h * 3 / 2;

    HDC big = CreateCompatibleDC(screen), tiny = CreateCompatibleDC(screen);
    HBITMAP bigBmp = CreateCompatibleBitmap(screen, w * kScale, h * kScale);
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
    void* bits = nullptr;
    HBITMAP out = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    HGDIOBJ oldBig = SelectObject(big, bigBmp), oldSmall = SelectObject(tiny, out);

    bool drawn = Draw(code, Canvas{ big, w * kScale, h * kScale });
    if (drawn) {
        SetStretchBltMode(tiny, HALFTONE);
        SetBrushOrgEx(tiny, 0, 0, nullptr);
        StretchBlt(tiny, 0, 0, w, h, big, 0, 0, w * kScale, h * kScale, SRCCOPY);
        GdiFlush();
        // A thin grey edge keeps white flags visible on a light menu; GDI leaves alpha at 0, so make it opaque.
        auto* px = static_cast<DWORD*>(bits);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                DWORD& p = px[y * w + x];
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
                    BYTE r = (BYTE)(((p >> 16) & 0xFF) * 3 / 4 + 32), g = (BYTE)(((p >> 8) & 0xFF) * 3 / 4 + 32),
                         b = (BYTE)((p & 0xFF) * 3 / 4 + 32);
                    p = (r << 16) | (g << 8) | b;
                }
                p |= 0xFF000000;
            }
    }
    SelectObject(big, oldBig);
    SelectObject(tiny, oldSmall);
    DeleteObject(bigBmp);
    DeleteDC(big);
    DeleteDC(tiny);
    if (!drawn) {
        DeleteObject(out);
        return nullptr;
    }
    return out;
}

}  // namespace

HBITMAP LanguageFlag(const std::wstring& code) {
    std::wstring key = code;
    for (auto& ch : key) ch = (wchar_t)towlower(ch);
    static std::map<std::wstring, HBITMAP> cache;  // made once per language and kept for the app's lifetime
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.emplace(key, Make(key)).first;
    return it->second;
}
