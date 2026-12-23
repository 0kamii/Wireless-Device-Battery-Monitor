#include "small_art.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "i18n.h"

namespace small_art {
namespace {

using kui::Canvas;
using kui::Col;

int g_overlayStyle = 0;

HICON ToIcon(const Canvas& c) {
    const int n = c.w;
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), n, -n, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    void* bits = nullptr;
    HBITMAP color = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color) return nullptr;
    auto* out = static_cast<std::uint32_t*>(bits);
    for (int i = 0; i < n * n; ++i) {  // icons take straight alpha
        const std::uint32_t p = c.px[i], a = p >> 24;
        const auto ch = [&](int s) { return a ? std::min<std::uint32_t>(255, (((p >> s) & 255) * 255 + a / 2) / a) << s : 0u; };
        out[i] = a << 24 | ch(16) | ch(8) | ch(0);
    }
    const std::vector<unsigned char> none((size_t)((n + 15) / 16 * 2) * n, 0);
    HBITMAP mask = CreateBitmap(n, n, 1, 1, none.data());
    ICONINFO ii{ TRUE, 0, 0, mask, color };
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

// A square scene `size` px large in about `cells` cells, each a whole number of px. Returns the scale to draw it at.
float Square(gear::Cfg& g, int size, int cells) {
    const int cell = std::max(1, (int)std::lround((double)size / cells));
    g.c = 4, g.w = g.h = size * 4.0f / cell;
    return cell / 4.0f;
}

}  // namespace

HICON TrayIcon(const Tray& t, int size, int style, bool dark) {
    const float S = (float)size;
    Canvas c(size, size, 1);
    if (!c.px) return nullptr;
    c.Clear(0);
    if (style != kui::kClassic) {
        gear::Cfg g;
        const float scale = Square(g, size, t.icon ? 16 : 12);
        g.st = t.st, g.v = (float)std::max(0, t.level), g.xmas = style == kui::kXmas, g.r = g.w / 6, g.noPercent = g.noSnow = g.noHat = true;
        if (t.icon) {
            g.id = t.icon, g.noValue = true, g.sx = g.w / 8;
        } else {
            g.noSprite = true, g.ownValue = true, g.value = t.text;
            // As large as fits: at 16 px the board's own size could not be read.
            const float w = c.Width(t.text, 100, 800, kui::Display) / 100;
            const float px = std::min(S * 0.72f, (S - 1) / std::max(0.3f, w));
            g.fs = px / scale, g.vx = (g.w - w * g.fs) / 2 + 0.5f, g.vy = g.w / 2 + g.fs * 0.36f;
        }
        gear::State s;
        gear::Draw(c, 0, 0, scale, g, s);
    } else {
        const auto& k = kui::Tokens(style, dark);
        // The level is a slim bar at the bottom, with nothing behind it; the rest is for the number or the drawing.
        const float bar = t.level > 0 ? std::max(2.0f, std::round(S / 8)) : 0, top = S - bar, room = bar ? top - std::round(S / 16) : S;
        const Col ink = t.bad ? k.bad : t.ink ? t.ink : k.fg;
        if (t.icon) {
            const float n = bar ? top + std::round(S / 16) : S;  // a drawing has some air of its own
            c.Icon(t.icon, std::floor((S - n) / 2), std::floor((room - n) / 2), n, ink, 2.2f);
        } else {
            float px = std::min(room / 0.72f, S * 1.1f);  // as high as a digit can be
            const float w = c.Width(t.text, 100, 700, kui::Display) / 100 - 0.03f * t.text.size();
            px = std::min(px, S / std::max(0.3f, w));
            c.Edged(t.text, S / 2, std::round(room / 2 + px * 0.36f), px, 700, ink, 0, 0, kui::Center, -0.03f * px);
        }
        const Col fill = t.bar ? t.bar : t.st == gear::St::Charging ? k.sky : t.st == gear::St::Low ? k.bad : k.good;
        if (t.level > 0) c.Box(0, top, std::max(1.0f, std::round(S * std::min(100, t.level) / 100)), bar, 0, fill);
        if (t.dim) c.Dim(0.6f);
    }
    return ToIcon(c);
}

HICON Notice(const char* icon, Tone tone, int level, int size, int style, bool dark) {
    Canvas c(size, size, 1);
    if (!c.px) return nullptr;
    c.Clear(0);
    const float S = (float)size;
    if (style != kui::kClassic) {
        gear::Cfg g;
        const float scale = Square(g, size, 18);
        g.id = icon, g.v = (float)std::max(0, level), g.r = g.w * 14 / 72, g.noValue = true, g.xmas = style == kui::kXmas;
        g.st = tone == Tone::Low || tone == Tone::Mute ? gear::St::Low : tone == Tone::Full ? gear::St::Full : tone == Tone::Charging ? gear::St::Charging
             : tone == Tone::Off ? gear::St::Asleep : gear::St::Ok;
        const bool narrow = !std::strcmp(icon, "mouse") || !std::strcmp(icon, "micoff") || !std::strcmp(icon, "mic") || !std::strcmp(icon, "phone");
        g.sx = (narrow ? 9.0f : 8.5f) * g.w / 72;
        gear::State s;
        gear::Draw(c, 0, 0, scale, g, s);
    } else {
        const auto& k = kui::Tokens(style, dark);
        const bool bad = tone == Tone::Low || tone == Tone::Mute;
        c.Box(0, 0, S, S, S / 4, k.card);
        c.Box(0, 0, S, S, S / 4, bad ? k.badBg : tone == Tone::Charging ? k.skyBg : k.btn);
        const float n = std::round(S * 26 / 48);
        c.Icon(icon, std::floor((S - n) / 2), std::floor((S - n) / 2), n,
               bad ? k.bad : tone == Tone::Full ? k.good : tone == Tone::Charging ? k.sky : tone == Tone::Off ? k.sub : k.warn);
    }
    return ToIcon(c);
}

void SetOverlayStyle(int style) { g_overlayStyle = style; }

game_overlay::Picture Overlay(const std::vector<game_overlay::Line>& list, const game_overlay::LookArgs& how) {
    static const float kSizes[] = { 0.8f, 1.0f, 1.3f };
    const float s = kSizes[std::min(2, std::max(0, how.size))], fs = std::round(15 * s), lh = std::round(fs * 1.35f), icon = std::round(19 * s);
    const float gap = std::round(5 * s), space = std::round(8 * s), most = 320 * s;
    const bool pixel = g_overlayStyle != kui::kClassic, bare = how.opacity <= 0 && !how.moving;
    const float ring = how.moving ? 6.0f : 0, padX = ring + (bare ? 3 : std::round(13 * s)), padY = ring + (bare ? 3 : std::round(10 * s));
    const std::wstring hint = how.moving ? T(L"Drag to move, right-click when done") : L"";
    const auto ink = [](COLORREF c) { return kui::X((std::uint32_t)GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c)); };

    Canvas probe(1, 1, how.scale);
    float w = 0;
    for (const auto& l : list) {
        const float right = l.right.empty() ? 0 : probe.Width(l.right, fs, 700) + (l.text.empty() ? 0 : space + std::round(6 * s));
        w = std::max(w, (l.icon ? icon + space : 0) + std::min(most, probe.Width(l.text, fs, 600)) + right);
    }
    w += 1;
    if (!hint.empty()) w = std::max(w, probe.Width(hint, 13, 600));
    const float h = list.size() * (lh + gap) - gap + (hint.empty() ? 0 : gap + 18), W = w + 2 * padX, H = h + 2 * padY;
    Canvas c((int)std::ceil(W * how.scale), (int)std::ceil(H * how.scale), how.scale);
    game_overlay::Picture out;
    if (!c.px) return out;
    c.Clear(0);
    const auto rtl = i18n::Rtl();
    if (rtl) c.mirror = W;
    if (!bare) {
        const float r = pixel ? 4.0f : 10.0f, a = how.moving ? 0.85f : std::min(100, how.opacity) / 100.0f;
        c.Box(ring, ring, W - 2 * ring, H - 2 * ring, r, kui::XA(0x0a0a0e, a));
        if (how.moving) c.Dash(0, 0, W, H, r + 4, 2, 6, 4, kui::X(0x7dd3fc));
    }
    float y = padY;
    for (const auto& l : list) {
        const Col text = ink(l.color), mark = ink(l.glyphColor);
        float x = padX;
        if (l.icon) {
            if (pixel) gear::Sprite(c, (std::string("m_") + l.icon).c_str(), x, y + (lh - icon) / 2, icon,
                                    { { 'a', mark }, { 'b', mark }, { 'k', kui::X(0x15161b) }, { 'w', kui::X(0x15161b) }, { 'g', kui::X(0x15161b) } });
            else c.Icon(l.icon, x, y + (lh - icon) / 2, icon, mark, 2.2f);
            x += icon + space;
        }
        if (!l.text.empty()) c.Text(l.text, x, y, most + 1, lh, fs, 600, text);
        if (!l.right.empty()) c.Text(l.right, padX + w, y, 0, lh, fs, 700, text, kui::Right);
        y += lh + gap;
    }
    if (!hint.empty()) c.Text(hint, padX, y, w, 18, 13, 600, kui::X(0xffffff), kui::Center);

    out.w = c.w, out.h = c.h;
    out.px.assign(c.px, c.px + (size_t)c.w * c.h);
    if (bare) {  // no plate: a dark outline instead, so it can be read over anything
        const int r = std::max(1, (int)std::lround(1.3f * how.scale));
        for (int yy = 0; yy < c.h; ++yy)
            for (int xx = 0; xx < c.w; ++xx) {
                const std::uint32_t p = c.px[(size_t)yy * c.w + xx], a = p >> 24;
                if (a == 255) continue;
                std::uint32_t edge = 0;
                for (int j = std::max(0, yy - r); j <= std::min(c.h - 1, yy + r); ++j)
                    for (int i = std::max(0, xx - r); i <= std::min(c.w - 1, xx + r); ++i) edge = std::max(edge, c.px[(size_t)j * c.w + i] >> 24);
                edge = edge * 215 / 255;
                out.px[(size_t)yy * c.w + xx] = (p & 0xFFFFFF) | std::min<std::uint32_t>(255, a + edge * (255 - a) / 255) << 24;
            }
    }
    return out;
}

}  // namespace small_art
