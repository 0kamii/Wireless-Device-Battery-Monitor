#include "xmas_lights.h"

#include <d2d1.h>

#include <algorithm>
#include <string>
#include <cmath>
#include <vector>

#include "i18n.h"
#include "memory_trim.h"
#include "xmas_common.h"
#include "xmas_tree.h"

namespace xmas_lights {
namespace {

using xmas_common::kSettingsKey;
using xmas_common::Load;
using xmas_common::Save;

constexpr const wchar_t* kClass = L"KrispyXmasLights";
constexpr const wchar_t* kMutexName = L"Local\\KrispyXmasLights";
constexpr UINT_PTR kFrameTimer = 1, kSeasonTimer = 2;
// About 64 frames a second while the strand moves (or the cursor is on it); 12 while it only twinkles; none at all
// while it hangs still with steady lights.
constexpr UINT kActiveMs = 15, kTwinkleMs = 80;

// Logical pixels (times bulb size and DPI). The strand hangs in swags from hooks along the top edge.
constexpr float kH = 120;          // window height
constexpr float kHookY = 3;
constexpr float kSwagWidth = 420;  // about this wide each
constexpr float kSlack = 0.014f;   // wire longer than the straight line by this much: the sag
constexpr float kSeg = 8;          // wire segment, about
constexpr int kBulbEvery = 4;      // segments between bulbs
constexpr float kStem = 13;        // from the wire to the bulb's middle
constexpr float kGravity = 1400, kStep = 1.0f / 120;
constexpr float kStretch = 1.6f;  // how far the wire gives when a bulb is pulled

enum Scheme : DWORD { Warm = 0, Classic, Cafe, Ice, SchemeCount };
enum Style : DWORD { Glass3D = 0, Simple, StyleCount };
enum Cmd : UINT { CMD_SCHEME = 100, CMD_TWINKLE = 110, CMD_SIZE = 120, CMD_TOP = 130, CMD_HIDE = 140, CMD_STYLE = 150, CMD_SCREEN = 200 };
constexpr int kMaxScreens = 16;
const float kSizes[] = { 0.8f, 1.0f, 1.3f };

struct Color3 { float r, g, b; };
struct Palette { int count; Color3 c[4]; };
const Palette kPalettes[SchemeCount] = {
    { 1, { { 1.0f, 0.68f, 0.34f } } },                                                                          // warm white
    { 4, { { 1.0f, 0.20f, 0.17f }, { 0.18f, 0.82f, 0.32f }, { 0.25f, 0.48f, 1.0f }, { 1.0f, 0.64f, 0.14f } } },   // classic
    { 2, { { 1.0f, 0.56f, 0.20f }, { 1.0f, 0.68f, 0.34f } } },                                                    // café amber
    { 2, { { 0.58f, 0.84f, 1.0f }, { 0.86f, 0.95f, 1.0f } } },                                                    // ice
};

struct Pt { float x, y, px, py, inv; };  // inv: 1 / mass, 0 = held (a hook, or the bulb in the hand)
struct Bulb { int node; Pt p; int color; float phase, speed, at; };

struct State {
    HWND wnd = nullptr;
    HANDLE mutex = nullptr;
    ID2D1Factory* factory = nullptr;
    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    ID2D1Bitmap* glow[4] = {};  // each colour's soft glow, drawn once (a bitmap is far cheaper to draw than a gradient)
    ID2D1RadialGradientBrush* glass[4] = {};
    ID2D1PathGeometry* bulbShape = nullptr;
    ID2D1StrokeStyle* roundStroke = nullptr;
    ID2D1Bitmap* sprite[4][2] = {};  // 3D glass bulbs, per colour: unlit, lit
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int bw = 0, bh = 0;

    std::vector<Pt> wire;
    std::vector<Bulb> bulbs;
    float w = 0;          // logical width
    float seg = kSeg;     // wire segment length of this layout
    float scale = 1;
    float maxH = kH;      // logical height of the work area: how far down a bulb can be pulled
    float t = 0;          // seconds since shown
    float acc = 0;        // physics time not yet stepped
    int still = 0;        // frames in a row without movement
    LARGE_INTEGER last{}, freq{};
    UINT frameMs = 0;

    int held = -1;        // bulb in the hand
    float handX = 0, handY = 0, handVx = 0, handVy = 0;
    bool watching = false;  // the cursor is over the strand: brushes the bulbs
    float curX = 0, curY = 0;

    DWORD scheme = Warm, twinkle = 0, size = 1, top = 0, style = Glass3D;
    std::wstring screen;  // the screen it hangs on (its device name, \\.\DISPLAY2); empty = the main one
} g;

template <class T> void Release(T*& p) { if (p) { p->Release(); p = nullptr; } }
float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// ---- the strand ---------------------------------------------------------------------------------

void Simulate(float dt) {
    const float damp = 0.993f;
    auto move = [&](Pt& p) {
        if (p.inv == 0) return;
        float vx = (p.x - p.px) * damp, vy = (p.y - p.py) * damp;
        p.px = p.x;
        p.py = p.y;
        p.x += vx;
        p.y += vy + kGravity * dt * dt;
    };
    for (Pt& p : g.wire) move(p);
    for (Bulb& b : g.bulbs) move(b.p);
    if (g.held >= 0) {
        Pt& p = g.bulbs[g.held].p;
        p.px = p.x;
        p.py = p.y;
        p.x = g.handX;
        p.y = g.handY;
    }
    auto link = [](Pt& a, Pt& b, float len) {
        float dx = b.x - a.x, dy = b.y - a.y, d = std::sqrt(dx * dx + dy * dy), w = a.inv + b.inv;
        if (d < 1e-4f || w == 0) return;
        float k = (d - len) / (d * w);
        a.x += dx * k * a.inv;
        a.y += dy * k * a.inv;
        b.x -= dx * k * b.inv;
        b.y -= dy * k * b.inv;
    };
    // The socket clips onto the wire: each bulb is pulled gently toward hanging square off it, so it tilts with
    // the wire instead of flopping around its stem. Once a step, as a soft spring: the damping still brings the
    // strand to rest.
    for (Bulb& b : g.bulbs) {
        if (b.p.inv == 0 || b.node == 0 || b.node + 1 >= (int)g.wire.size()) continue;
        const Pt &n = g.wire[b.node], &l = g.wire[b.node - 1], &r = g.wire[b.node + 1];
        float tx = r.x - l.x, ty = r.y - l.y, d = std::sqrt(tx * tx + ty * ty);
        if (d < 1e-4f) continue;
        float nx = -ty / d, ny = tx / d;
        if (ny < 0) { nx = -nx; ny = -ny; }
        float hx = nx * 0.5f, hy = ny * 0.5f + 0.5f, hd = std::sqrt(hx * hx + hy * hy);  // half square, half down
        b.p.x += (n.x + hx / hd * kStem - b.p.x) * 0.08f;
        b.p.y += (n.y + hy / hd * kStem - b.p.y) * 0.08f;
    }
    for (int it = 0; it < 12; ++it) {
        for (size_t i = 0; i + 1 < g.wire.size(); ++i) link(g.wire[i], g.wire[i + 1], g.seg);
        for (Bulb& b : g.bulbs) link(g.wire[b.node], b.p, kStem);
    }
}

float Motion() {
    float m = 0;
    for (const Pt& p : g.wire) m = std::max(m, std::fabs(p.x - p.px) + std::fabs(p.y - p.py));
    for (const Bulb& b : g.bulbs) m = std::max(m, std::fabs(b.p.x - b.p.px) + std::fabs(b.p.y - b.p.py));
    return m;
}

// Hooks every kSwagWidth or so along the top, wire between them, a bulb every few segments; then lets it settle,
// so it shows already hanging.
void Layout(int widthPx) {
    g.w = widthPx / g.scale;
    g.wire.clear();
    g.bulbs.clear();
    g.held = -1;
    int swags = std::max(1, (int)std::lround(g.w / kSwagWidth));
    float span = g.w / swags;
    int segs = std::max(kBulbEvery * 2, (int)std::lround(span / kSeg / kBulbEvery) * kBulbEvery);
    float step = span / segs;  // laid out straight first; the wire is a little longer, so it sags as it settles
    g.seg = step * (1 + kSlack);
    unsigned seed = 0x4C494748u;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) * (1.0f / 16777216.0f); };
    int bulbIndex = 0;
    for (int s = 0; s < swags; ++s) {
        for (int i = (s == 0 ? 0 : 1); i <= segs; ++i) {
            float x = s * span + i * step;
            float inv = (i == 0 || i == segs) ? 0.0f : 0.6f;
            g.wire.push_back({ x, kHookY, x, kHookY, inv });
            if (i % kBulbEvery == kBulbEvery / 2) {
                int node = (int)g.wire.size() - 1;
                Pt p{ x, kHookY + kStem, x, kHookY + kStem, 1.0f };
                const Palette& pal = kPalettes[g.scheme];
                g.bulbs.push_back({ node, p, bulbIndex % pal.count, rnd() * 6.28f, 0.8f + rnd() * 1.6f, 0 });
                ++bulbIndex;
            }
        }
    }
    for (int i = 0; i < 600; ++i) Simulate(kStep);
    for (Pt& p : g.wire) { p.px = p.x; p.py = p.y; }
    for (Bulb& b : g.bulbs) {
        b.p.px = b.p.x;
        b.p.py = b.p.y;
        b.at = b.p.x / std::max(1.0f, g.w) * 1.4f;  // when it lights up, left to right
    }
    g.acc = 0;
}

// ---- Direct2D -----------------------------------------------------------------------------------

void FreeTarget() {
    for (auto*& b : g.glow) Release(b);
    for (auto*& b : g.glass) Release(b);
    for (auto& pair : g.sprite) { Release(pair[0]); Release(pair[1]); }
    Release(g.brush);
    Release(g.rt);
}

void FreeAll() {
    FreeTarget();
    Release(g.bulbShape);
    Release(g.roundStroke);
    Release(g.factory);
    if (g.dc) {
        SelectObject(g.dc, g.oldBmp);
        DeleteDC(g.dc);
        g.dc = nullptr;
    }
    if (g.bmp) { DeleteObject(g.bmp); g.bmp = nullptr; }
    g.bw = g.bh = 0;
}

ID2D1RadialGradientBrush* MakeGlass(Color3 c) {
    auto mix = [&](float k, float a) { return D2D1::ColorF(c.r + (1 - c.r) * k, c.g + (1 - c.g) * k, c.b + (1 - c.b) * k, a); };
    D2D1_GRADIENT_STOP stops[] = { { 0.0f, mix(0.85f, 1.0f) }, { 0.45f, mix(0.35f, 0.97f) },
                                   { 1.0f, D2D1::ColorF(c.r * 0.72f, c.g * 0.72f, c.b * 0.72f, 0.94f) } };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1RadialGradientBrush* b = nullptr;
    if (SUCCEEDED(g.rt->CreateGradientStopCollection(stops, 3, &coll))) {
        g.rt->CreateRadialGradientBrush(
            D2D1::RadialGradientBrushProperties(D2D1::Point2F(0, 17), D2D1::Point2F(0, -2), 7.5f, 13), coll, &b);
        coll->Release();
    }
    return b;
}


// ---- 3D glass bulbs -----------------------------------------------------------------------------
// Each bulb is shaded once per colour, pixel by pixel, as a real surface of revolution seen from the front: a C9
// glass bulb and a ribbed plastic socket, lit by a filament inside and a soft room light. Two pictures per colour
// (off and on) are kept as bitmaps; a frame only draws them, turned with the bulb, the "on" one faded by its level.

struct V3 { float x, y, z; };
V3 Norm(V3 v) { float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); return l > 1e-6f ? V3{ v.x / l, v.y / l, v.z / l } : V3{ 0, 0, 1 }; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Smooth(float a, float b, float x) { float t = Clamp01((x - a) / (b - a)); return t * t * (3 - 2 * t); }

// A profile: half-width at local y (down the bulb), from a table, smoothed (Catmull-Rom); 0 outside.
struct Profile { const float (*pts)[2]; int n; };
float Half(const Profile& p, float y) {
    if (y <= p.pts[0][0] || y >= p.pts[p.n - 1][0]) return 0;
    int i = 0;
    while (i < p.n - 2 && y > p.pts[i + 1][0]) ++i;
    float y1 = p.pts[i][0], y2 = p.pts[i + 1][0], t = (y - y1) / (y2 - y1);
    float r0 = p.pts[i > 0 ? i - 1 : i][1], r1 = p.pts[i][1], r2 = p.pts[i + 1][1], r3 = p.pts[i + 2 < p.n ? i + 2 : i + 1][1];
    float t2 = t * t, t3 = t2 * t;
    return std::max(0.0f, 0.5f * (2 * r1 + (r2 - r0) * t + (2 * r0 - 5 * r1 + 4 * r2 - r3) * t2 + (3 * r1 - r0 - 3 * r2 + r3) * t3));
}
float Slope(const Profile& p, float y) { return (Half(p, y + 0.02f) - Half(p, y - 0.02f)) / 0.04f; }

// Local units: y from the wire down; the glass from 7 to 28, the socket from -1 to 7.6.
const float kGlassPts[][2] = { { 6.6f, 3.1f }, { 7.0f, 3.3f }, { 9.0f, 5.1f }, { 11.0f, 6.2f }, { 13.5f, 6.8f }, { 16.0f, 6.7f },
                               { 18.5f, 6.0f }, { 21.0f, 4.9f }, { 23.5f, 3.5f }, { 25.5f, 2.2f }, { 27.0f, 1.0f }, { 28.0f, 0.0f } };
const float kSocketPts[][2] = { { -1.4f, 2.2f }, { -0.6f, 2.9f }, { 1.0f, 3.2f }, { 2.0f, 3.25f }, { 2.6f, 2.95f }, { 3.2f, 3.35f },
                                { 4.4f, 3.4f }, { 5.0f, 3.05f }, { 5.6f, 3.5f }, { 7.0f, 3.7f }, { 7.6f, 3.55f }, { 7.8f, 0.0f } };
const Profile kGlass{ kGlassPts, (int)(sizeof(kGlassPts) / sizeof(kGlassPts[0])) };
const Profile kSocket{ kSocketPts, (int)(sizeof(kSocketPts) / sizeof(kSocketPts[0])) };
constexpr float kFilY = 14.5f;  // the filament, on the axis

float Lin(float c) { return std::pow(c, 2.2f); }

// Radiance (premultiplied) and coverage of one point of the bulb as seen from the front.
void ShadeBulb(float x, float y, Color3 c, bool lit, float out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    const V3 key = Norm({ -0.6f, -0.35f, 0.75f }), fill = Norm({ 0.7f, -0.25f, 0.65f });
    const float lc[3] = { Lin(c.r), Lin(c.g), Lin(c.b) };
    float sh = Half(kSocket, y);
    if (sh > 0 && std::fabs(x) < sh) {  // the plastic socket
        float z = std::sqrt(sh * sh - x * x);
        V3 n = Norm({ x, -sh * Slope(kSocket, y), z });
        V3 h = Norm({ key.x, key.y, key.z + 1 });
        float diff = std::max(0.0f, Dot(n, key)), spec = std::pow(std::max(0.0f, Dot(n, h)), 40.0f);
        float fres = 0.04f + 0.96f * std::pow(1 - n.z, 5.0f);
        const float base[3] = { 0.008f, 0.020f, 0.010f };
        for (int i = 0; i < 3; ++i) out[i] = base[i] * (0.6f + 2.2f * diff) + spec * 0.22f + fres * 0.03f;
        if (lit) {  // its own bulb lights it from below
            V3 toF = Norm({ -x, kFilY - y, -z });
            float d2 = (x * x + (kFilY - y) * (kFilY - y) + z * z) / 40;
            float nl = std::max(0.0f, Dot(n, toF)), sp = std::pow(std::max(0.0f, Dot(n, Norm({ toF.x, toF.y, toF.z + 1 }))), 24.0f);
            for (int i = 0; i < 3; ++i) out[i] += lc[i] * 2.2f / (1 + d2) * (base[i] * 6 * nl + sp * 0.5f);
        }
        out[3] = 1;
        return;
    }
    float w = Half(kGlass, y);
    if (w <= 0 || std::fabs(x) >= w) return;
    float z = std::sqrt(w * w - x * x);
    V3 n = Norm({ x, -w * Slope(kGlass, y), z });
    float ndv = Clamp01(n.z), rim = (1 - ndv) * (1 - ndv), fres = 0.04f + 0.96f * std::pow(1 - ndv, 5.0f);
    V3 r{ 2 * ndv * n.x, 2 * ndv * n.y, 2 * ndv * n.z - 1 };  // reflected view ray
    float env = 0.012f + 0.03f * Smooth(-0.4f, 0.9f, -r.y) + std::exp((Dot(r, key) - 1) * 22) * 3.0f +
                std::exp((Dot(r, fill) - 1) * 9) * 0.45f;
    float k = 0.12f + 0.62f * rim;  // how much tinted glass the eye looks through: more at the edges
    float col[3];
    for (int i = 0; i < 3; ++i) col[i] = std::pow(std::max(lc[i], 0.001f), 1 + 1.5f * rim) * k * (lit ? 0.5f : 0.22f);
    if (lit) {
        float dx = x, dy = y - kFilY, d2 = (dx * dx + dy * dy) / (6.5f * 6.5f);
        float core = std::exp(-d2 * 36), halo = std::exp(-d2 * 7);
        float irr = 1 / (1 + (x * x + dy * dy + z * z) / (6.5f * 6.5f) * 2.6f);  // filament light on the glass
        float tip = std::exp(-((y - 27.2f) / 3.2f) * ((y - 27.2f) / 3.2f));
        for (int i = 0; i < 3; ++i)
            col[i] += lc[i] * halo * 0.9f + (lc[i] + (1 - lc[i]) * 0.7f) * core * 2.2f + lc[i] * irr * (0.5f + 1.9f * rim) +
                      lc[i] * tip * 0.5f * (0.4f + rim);
    }
    // The filament and its two support wires, faint through the glass.
    bool wire = std::fabs(std::fabs(x) - 0.55f) < 0.2f && y > 7.2f && y < 13.9f;
    bool coil = std::fabs(x) < 1.3f && std::fabs(y - 14.3f) < 0.42f;
    if (wire || coil) {
        const float hot[3] = { 1.0f, 0.55f, 0.25f };
        for (int i = 0; i < 3; ++i) col[i] = lit ? col[i] + (hot[i] + (lc[i] - hot[i]) * 0.4f) * 1.6f : col[i] * 0.4f + 0.004f;
        k = std::max(k, 0.55f);
    }
    for (int i = 0; i < 3; ++i) out[i] = col[i] + env * fres * 1.4f;
    out[3] = Clamp01(k + fres * 0.9f);
}

// Light to screen: bright parts roll off into white instead of clipping, then sRGB.
void ToneMap(float v[4]) {
    float m = std::max(v[0], std::max(v[1], v[2]));
    if (m > 1e-5f) {
        float t = 1 - std::exp(-1.5f * m), white = Smooth(0.9f, 3.5f, m) * 0.85f;
        for (int i = 0; i < 3; ++i) v[i] = std::pow((v[i] / m + (1 - v[i] / m) * white) * t, 1 / 2.2f);
    }
    float a = Clamp01(std::max(v[3], std::max(v[0], std::max(v[1], v[2]))));
    for (int i = 0; i < 3; ++i) v[i] = std::min(v[i], a);
    v[3] = a;
}

// Local area of a sprite, and its pixels per local unit (twice the screen's, drawn smaller: smooth edges).
constexpr float kSprX0 = -9, kSprX1 = 9, kSprY0 = -2, kSprY1 = 30;

ID2D1Bitmap* MakeSprite(Color3 c, bool lit) {
    float ppu = g.scale * 2;
    int w = (int)std::ceil((kSprX1 - kSprX0) * ppu), h = (int)std::ceil((kSprY1 - kSprY0) * ppu);
    std::vector<unsigned> px((size_t)w * h);
    constexpr int kSub = 3;  // 3x3 samples a pixel
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            float acc[4] = {};
            for (int sj = 0; sj < kSub; ++sj)
                for (int si = 0; si < kSub; ++si) {
                    float v[4];
                    ShadeBulb(kSprX0 + (i + (si + 0.5f) / kSub) / ppu, kSprY0 + (j + (sj + 0.5f) / kSub) / ppu, c, lit, v);
                    if (v[3] <= 0) continue;
                    ToneMap(v);
                    for (int k = 0; k < 4; ++k) acc[k] += v[k];
                }
            auto b = [&](float f) { return (unsigned)std::lround(Clamp01(f / (kSub * kSub)) * 255); };
            px[(size_t)j * w + i] = b(acc[2]) | (b(acc[1]) << 8) | (b(acc[0]) << 16) | (b(acc[3]) << 24);
        }
    ID2D1Bitmap* bmp = nullptr;
    g.rt->CreateBitmap(D2D1::SizeU(w, h), px.data(), w * 4,
                       D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bmp);
    return bmp;
}

// A round glow fading out from the middle (as xmas_common::MakeGlow), at the screen's pixel size.
ID2D1Bitmap* MakeGlowSprite(Color3 c) {
    int n = std::max(8, (int)std::ceil(60 * g.scale));
    std::vector<unsigned> px((size_t)n * n);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            float dx = (i + 0.5f) / n * 2 - 1, dy = (j + 0.5f) / n * 2 - 1, d = std::sqrt(dx * dx + dy * dy);
            float a = d < 0.35f ? 0.9f - 0.45f * d / 0.35f : (d < 1 ? 0.45f * (1 - d) / 0.65f : 0);
            auto b = [&](float f) { return (unsigned)std::lround(Clamp01(f) * 255); };
            px[(size_t)j * n + i] = b(c.b * a) | (b(c.g * a) << 8) | (b(c.r * a) << 16) | (b(a) << 24);
        }
    ID2D1Bitmap* bmp = nullptr;
    g.rt->CreateBitmap(D2D1::SizeU(n, n), px.data(), n * 4,
                       D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bmp);
    return bmp;
}

bool EnsureResources() {
    if (!g.factory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g.factory))) return false;
    if (!g.bulbShape && SUCCEEDED(g.factory->CreatePathGeometry(&g.bulbShape))) {
        // A C9 bulb pointing down from its socket (local y down, socket at 0..7).
        ID2D1GeometrySink* s = nullptr;
        if (SUCCEEDED(g.bulbShape->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(-3.2f, 7), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-6.6f, 9), D2D1::Point2F(-7.3f, 14), D2D1::Point2F(-5.4f, 19.5f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-4.0f, 23.5f), D2D1::Point2F(-1.6f, 27), D2D1::Point2F(0, 28)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(1.6f, 27), D2D1::Point2F(4.0f, 23.5f), D2D1::Point2F(5.4f, 19.5f)));
            s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(7.3f, 14), D2D1::Point2F(6.6f, 9), D2D1::Point2F(3.2f, 7)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
            s->Release();
        }
    }
    if (!g.roundStroke)
        g.factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                                 D2D1_LINE_JOIN_ROUND),
                                     nullptr, 0, &g.roundStroke);
    if (!g.rt) {
        // On the graphics card where there is one (about a fifth of the CPU time of drawing in software, which also
        // spreads each frame over several cores), else in software. Released whenever the strand hangs still.
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                  D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(g.factory->CreateDCRenderTarget(&props, &g.rt))) return false;
        g.rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &g.brush);
        const Palette& pal = kPalettes[g.scheme];
        for (int i = 0; i < pal.count; ++i) {
            g.glow[i] = MakeGlowSprite(pal.c[i]);
            g.glass[i] = MakeGlass(pal.c[i]);
            if (g.style == Glass3D) {
                g.sprite[i][0] = MakeSprite(pal.c[i], false);
                g.sprite[i][1] = MakeSprite(pal.c[i], true);
            }
        }
    }
    return g.brush && g.bulbShape;
}

bool EnsureBitmap(int w, int h) {
    if (g.dc && g.bw == w && g.bh == h) return true;
    if (!g.dc) {
        g.dc = CreateCompatibleDC(nullptr);
        if (!g.dc) return false;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(g.dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!b) return false;
    HGDIOBJ old = SelectObject(g.dc, b);
    if (g.bmp) DeleteObject(g.bmp);
    else g.oldBmp = old;
    g.bmp = b;
    g.bw = w;
    g.bh = h;
    return true;
}

// ---- drawing ------------------------------------------------------------------------------------

void SetColor(float r, float gg, float b, float a = 1) { g.brush->SetColor(D2D1::ColorF(r, gg, b, a)); }

float Level(const Bulb& b) {
    float on = Clamp01((g.t - b.at) / 0.25f);
    if (g.twinkle) on *= 0.62f + 0.38f * (0.5f + 0.5f * std::sin(g.t * b.speed * 2.2f + b.phase));
    return on;
}

// The bulb's frame: origin at its wire node, y along the stem.
D2D1::Matrix3x2F BulbFrame(const Bulb& b) {
    const Pt& n = g.wire[b.node];
    float dx = b.p.x - n.x, dy = b.p.y - n.y, d = std::sqrt(dx * dx + dy * dy);
    float ux = d > 1e-4f ? dx / d : 0, uy = d > 1e-4f ? dy / d : 1;
    // D2D rotates (0, 1) to (-sin a, cos a).
    float deg = std::atan2(-ux, uy) * 57.29578f;
    return D2D1::Matrix3x2F::Rotation(deg) * D2D1::Matrix3x2F::Translation(n.x, n.y) * D2D1::Matrix3x2F::Scale(g.scale, g.scale);
}

// Two plastic strands twisted round each other: each one weaves side to side along the wire, the half of each turn
// in front drawn over the other strand, with a sheen on top.
void DrawTwistedWire() {
    constexpr float kPitch = 15, kOff = 0.85f, kWidth = 2.0f;
    struct S { float x, y, nx, ny, s; };
    static std::vector<S> pts;
    pts.clear();
    float arc = 0;
    for (size_t i = 0; i + 1 < g.wire.size(); ++i) {
        const Pt &a = g.wire[i], &b = g.wire[i + 1];
        float dx = b.x - a.x, dy = b.y - a.y, d = std::sqrt(dx * dx + dy * dy) + 1e-5f;
        float nx = dy / d, ny = -dx / d;  // the side that faces up
        if (ny > 0) { nx = -nx; ny = -ny; }
        for (int k = 0; k < 3; ++k) {
            float t = k / 3.0f;
            pts.push_back({ a.x + dx * t, a.y + dy * t, nx, ny, arc + d * t });
        }
        arc += d;
        if (i + 2 == g.wire.size()) pts.push_back({ b.x, b.y, nx, ny, arc });
    }
    ID2D1PathGeometry* geo[3] = {};  // back halves, front halves, sheen on the front halves
    ID2D1GeometrySink* sink[3] = {};
    for (int k = 0; k < 3; ++k)
        if (FAILED(g.factory->CreatePathGeometry(&geo[k])) || FAILED(geo[k]->Open(&sink[k]))) {
            for (auto*& x : sink) Release(x);
            for (auto*& x : geo) Release(x);
            return;
        }
    for (int strand = 0; strand < 2; ++strand) {
        int open = -1;  // which figure is open: 0 back, 1 front
        D2D1_POINT_2F last{};
        for (const S& q : pts) {
            float ph = q.s / kPitch * 6.2831853f + strand * 3.1415927f;
            float o = std::cos(ph) * kOff;
            D2D1_POINT_2F p = D2D1::Point2F(q.x + q.nx * o, q.y + q.ny * o);
            D2D1_POINT_2F sheen = D2D1::Point2F(p.x + q.nx * 0.55f, p.y + q.ny * 0.55f);
            int side = std::sin(ph) > 0 ? 1 : 0;
            if (side != open) {
                if (open >= 0) {
                    sink[open]->AddLine(p);
                    sink[open]->EndFigure(D2D1_FIGURE_END_OPEN);
                    if (open == 1) { sink[2]->AddLine(sheen); sink[2]->EndFigure(D2D1_FIGURE_END_OPEN); }
                }
                sink[side]->BeginFigure(open >= 0 ? last : p, D2D1_FIGURE_BEGIN_HOLLOW);
                if (side == 1) sink[2]->BeginFigure(sheen, D2D1_FIGURE_BEGIN_HOLLOW);
                open = side;
            }
            sink[side]->AddLine(p);
            if (side == 1) sink[2]->AddLine(sheen);
            last = p;
        }
        if (open >= 0) {
            sink[open]->EndFigure(D2D1_FIGURE_END_OPEN);
            if (open == 1) sink[2]->EndFigure(D2D1_FIGURE_END_OPEN);
        }
    }
    for (auto*& x : sink) { x->Close(); Release(x); }
    SetColor(0.035f, 0.055f, 0.04f);
    g.rt->DrawGeometry(geo[0], g.brush, kWidth, g.roundStroke);
    SetColor(0.075f, 0.115f, 0.085f);
    g.rt->DrawGeometry(geo[1], g.brush, kWidth, g.roundStroke);
    SetColor(0.42f, 0.50f, 0.42f, 0.55f);
    g.rt->DrawGeometry(geo[2], g.brush, 0.6f, g.roundStroke);
    for (auto*& x : geo) Release(x);
}

void Render() {
    if (!EnsureResources()) return;
    RECT wr;
    GetWindowRect(g.wnd, &wr);
    // As tall as the strand needs: pulled down it hangs lower, so the window grows (and shrinks back once it hangs
    // again), in steps so it is not resized on every frame.
    float low = 0;
    for (const Pt& p : g.wire) low = std::max(low, p.y + 4);
    for (const Bulb& b : g.bulbs) low = std::max(low, std::max(g.wire[b.node].y, b.p.y) + 50);
    float need = std::min(g.maxH, std::max(kH, std::ceil(low / 24) * 24));
    int w = wr.right - wr.left, h = (int)std::ceil(need * g.scale);
    if (w <= 0 || h <= 0 || !EnsureBitmap(w, h)) return;
    RECT rc{ 0, 0, w, h };
    if (FAILED(g.rt->BindDC(g.dc, &rc))) return;

    const auto base = D2D1::Matrix3x2F::Scale(g.scale, g.scale);
    g.rt->BeginDraw();
    g.rt->Clear(D2D1::ColorF(0, 0, 0, 0));

    // Glows first, so they sit behind the wire and the other bulbs.
    g.rt->SetTransform(D2D1::Matrix3x2F::Identity());
    for (const Bulb& b : g.bulbs) {
        float lv = Level(b);
        if (lv < 0.02f || !g.glow[b.color]) continue;
        // Round, so drawn upright (much cheaper than turned) at its turned centre, in whole screen pixels.
        float cy = g.style == Glass3D ? kFilY + 1 : 17;
        D2D1_POINT_2F c = BulbFrame(b).TransformPoint(D2D1::Point2F(0, cy));
        D2D1_SIZE_U gs = g.glow[b.color]->GetPixelSize();
        float x0 = std::floor(c.x - gs.width / 2.0f), y0 = std::floor(c.y - gs.height / 2.0f);
        g.rt->DrawBitmap(g.glow[b.color], D2D1::RectF(x0, y0, x0 + gs.width, y0 + gs.height),
                         (g.style == Glass3D ? 0.5f : 0.55f) * lv, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }

    g.rt->SetTransform(base);
    if (g.style == Glass3D) DrawTwistedWire();
    else {
    // The twisted wire: a dark line with a sheen that swaps sides every segment.
    SetColor(0.06f, 0.08f, 0.06f);
    for (size_t i = 0; i + 1 < g.wire.size(); ++i)
        g.rt->DrawLine(D2D1::Point2F(g.wire[i].x, g.wire[i].y), D2D1::Point2F(g.wire[i + 1].x, g.wire[i + 1].y), g.brush, 2.4f);
    SetColor(0.30f, 0.34f, 0.26f, 0.8f);
    for (size_t i = 0; i + 1 < g.wire.size(); ++i) {
        const Pt &a = g.wire[i], &b = g.wire[i + 1];
        float dx = b.x - a.x, dy = b.y - a.y, d = std::sqrt(dx * dx + dy * dy) + 1e-4f;
        float side = (i % 2) ? 0.7f : -0.7f, nx = -dy / d * side, ny = dx / d * side;
        g.rt->DrawLine(D2D1::Point2F(a.x + dx * 0.15f + nx, a.y + dy * 0.15f + ny),
                       D2D1::Point2F(a.x + dx * 0.75f + nx, a.y + dy * 0.75f + ny), g.brush, 0.9f);
    }
    }
    // Hooks.
    SetColor(0.12f, 0.14f, 0.12f);
    for (const Pt& p : g.wire)
        if (p.inv == 0) g.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), 2.6f, 2.6f), g.brush);

    // Bulbs: socket, glass (unlit, then lit on top by its level), shine.
    for (const Bulb& b : g.bulbs) {
        g.rt->SetTransform(BulbFrame(b));
        if (g.style == Glass3D && g.sprite[b.color][0]) {
            const auto area = D2D1::RectF(kSprX0, kSprY0, kSprX1, kSprY1);
            float lv = Level(b);
            g.rt->DrawBitmap(g.sprite[b.color][0], area, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            if (lv > 0.01f && g.sprite[b.color][1])
                g.rt->DrawBitmap(g.sprite[b.color][1], area, lv, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            continue;
        }
        const Color3& c = kPalettes[g.scheme].c[b.color];
        float lv = Level(b);
        SetColor(c.r * 0.28f + 0.06f, c.g * 0.28f + 0.06f, c.b * 0.28f + 0.06f, 0.94f);
        g.rt->FillGeometry(g.bulbShape, g.brush);
        if (lv > 0.01f && g.glass[b.color]) {
            g.glass[b.color]->SetOpacity(lv);
            g.rt->FillGeometry(g.bulbShape, g.glass[b.color]);
        }
        SetColor(1, 1, 1, 0.16f + 0.1f * lv);
        g.rt->DrawGeometry(g.bulbShape, g.brush, 0.6f);
        SetColor(1, 1, 1, 0.45f);
        g.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-3.0f, 13), 1.1f, 3.4f), g.brush);
        SetColor(0.09f, 0.15f, 0.09f);
        g.rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(-3.4f, -0.5f, 3.4f, 7.6f), 1.2f, 1.2f), g.brush);
        SetColor(0.22f, 0.30f, 0.20f);
        g.rt->DrawLine(D2D1::Point2F(-3.2f, 2.6f), D2D1::Point2F(3.2f, 2.6f), g.brush, 0.7f);
        g.rt->DrawLine(D2D1::Point2F(-3.2f, 5.0f), D2D1::Point2F(3.2f, 5.0f), g.brush, 0.7f);
    }
    g.rt->SetTransform(D2D1::Matrix3x2F::Identity());

    if (g.rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) { FreeTarget(); return; }
    POINT pos{ wr.left, wr.top }, src{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g.wnd, nullptr, &pos, &sz, g.dc, &src, 0, &bf, ULW_ALPHA);
}

// ---- window -------------------------------------------------------------------------------------

void SetFrameRate(UINT ms) {
    if (g.frameMs == ms) return;
    g.frameMs = ms;
    if (ms) SetTimer(g.wnd, kFrameTimer, ms, nullptr);
    else KillTimer(g.wnd, kFrameTimer);
}

void Wake() {
    g.still = 0;
    if (g.frameMs != kActiveMs) QueryPerformanceCounter(&g.last);
    SetFrameRate(kActiveMs);
}

// False while windows cover the strand (or the screen is locked).
bool OnScreen() {
    RECT r;
    GetWindowRect(g.wnd, &r);
    size_t n = g.bulbs.size();
    if (!n) return false;
    for (size_t i : { (size_t)0, n / 4, n / 2, 3 * n / 4, n - 1 }) {
        const Bulb& b = g.bulbs[i];
        POINT p{ r.left + (LONG)(b.p.x * g.scale), r.top + (LONG)(b.p.y * g.scale) };
        HWND w = WindowFromPoint(p);
        if (w && GetAncestor(w, GA_ROOT) == g.wnd) return true;
    }
    return false;
}

// The cursor brushing past: bulbs near the line it moved along this frame get its speed.
void Brush(float x0, float y0, float x1, float y1, float dt) {
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    if (len2 < 0.25f || dt <= 0) return;
    float vx = dx / dt, vy = dy / dt, sp = std::sqrt(vx * vx + vy * vy), cap = 900;
    if (sp > cap) { vx *= cap / sp; vy *= cap / sp; }
    for (Bulb& b : g.bulbs) {
        float t = Clamp01(((b.p.x - x0) * dx + (b.p.y - y0) * dy) / len2);
        float ex = x0 + dx * t - b.p.x, ey = y0 + dy * t - b.p.y;
        if (ex * ex + ey * ey > 13 * 13) continue;
        b.p.px -= vx * kStep * 0.35f;
        b.p.py -= vy * kStep * 0.15f;
    }
}

void CursorLogical(float& x, float& y) {
    POINT p;
    GetCursorPos(&p);
    RECT r;
    GetWindowRect(g.wnd, &r);
    x = (p.x - r.left) / g.scale;
    y = (p.y - r.top) / g.scale;
}

bool CursorOverStrand() {
    POINT p;
    GetCursorPos(&p);
    RECT r;
    GetWindowRect(g.wnd, &r);
    if (!PtInRect(&r, p)) return false;
    HWND w = WindowFromPoint(p);
    HWND root = w ? GetAncestor(w, GA_ROOT) : nullptr;
    return root == g.wnd || root == xmas_common::DesktopHost();
}

// Keeps the hand where the wire can reach: the wire gives like a rubbery cable, up to kStretch times its length
// between the bulb and each of its two hooks, and no farther (it snaps back into a swing when let go).
void Reach(int bulb, float& x, float& y) {
    int node = g.bulbs[bulb].node, l = node, r = node, n = (int)g.wire.size();
    while (l > 0 && g.wire[l].inv != 0) --l;
    while (r < n - 1 && g.wire[r].inv != 0) ++r;
    const float hooks[2][3] = { { g.wire[l].x, g.wire[l].y, ((node - l) * g.seg + kStem) * kStretch },
                                { g.wire[r].x, g.wire[r].y, ((r - node) * g.seg + kStem) * kStretch } };
    for (int it = 0; it < 6; ++it)
        for (const auto& h : hooks) {
            float dx = x - h[0], dy = y - h[1], d = std::sqrt(dx * dx + dy * dy);
            if (d > h[2] && d > 1e-4f) { x = h[0] + dx * h[2] / d; y = h[1] + dy * h[2] / d; }
        }
}

void Frame() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)(now.QuadPart - g.last.QuadPart) / (float)g.freq.QuadPart;
    g.last = now;
    dt = std::max(0.0f, std::min(dt, 0.1f));
    g.t += dt;

    if (g.frameMs == kActiveMs) {
        if (g.held >= 0) {
            float x, y;
            CursorLogical(x, y);
            x = std::max(4.0f, std::min(g.w - 4, x));
            y = std::max(6.0f, std::min(g.maxH - 50, y));
            Reach(g.held, x, y);
            if (dt > 0) { g.handVx = (x - g.handX) / dt; g.handVy = (y - g.handY) / dt; }
            g.handX = x;
            g.handY = y;
        } else if (g.watching) {
            if (CursorOverStrand()) {
                float x, y;
                CursorLogical(x, y);
                Brush(g.curX, g.curY, x, y, dt);
                g.curX = x;
                g.curY = y;
            } else {
                g.watching = false;
            }
        }
        g.acc += dt;
        int steps = 0;
        while (g.acc >= kStep && steps < 8) { Simulate(kStep); g.acc -= kStep; ++steps; }
        if (steps == 8) g.acc = 0;
    }

    bool lighting = g.t < 1.8f;  // lights still coming on
    bool moving = g.held >= 0 || g.watching || Motion() > 0.02f;
    g.still = moving ? 0 : g.still + 1;
    bool asleep = !lighting && g.still > 30;
    if (g.held >= 0 || OnScreen() || asleep) Render();  // the last frame always, so a still strand looks right
    if (!asleep) SetFrameRate(kActiveMs);
    else if (g.twinkle) SetFrameRate(kTwinkleMs);
    else if (g.frameMs) {  // hangs still with steady lights: nothing runs, and the drawing resources go
        SetFrameRate(0);
        FreeTarget();
        memory_trim::Soon();
    }
}

int Px(float v) { return (int)std::ceil(v * g.scale); }

// The screens, left to right.
struct Screen { HMONITOR mon; std::wstring device; RECT rc; bool main; };
std::vector<Screen> Screens() {
    std::vector<Screen> list;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(m, &mi))
            reinterpret_cast<std::vector<Screen>*>(p)->push_back({ m, mi.szDevice, mi.rcMonitor, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0 });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&list));
    std::sort(list.begin(), list.end(), [](const Screen& a, const Screen& b) {
        return a.rc.left != b.rc.left ? a.rc.left < b.rc.left : a.rc.top < b.rc.top;
    });
    return list;
}

// Along the top edge of the chosen screen (below a taskbar there), as wide as it; the main screen when the chosen
// one is not connected.
void Place() {
    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    if (!g.screen.empty())
        for (const Screen& sc : Screens())
            if (sc.device == g.screen) mon = sc.mon;
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    g.scale = kSizes[std::min<DWORD>(g.size, 2)] * xmas_common::MonitorDpi(mon) / 96.0f;
    int w = mi.rcWork.right - mi.rcWork.left;
    g.maxH = (mi.rcWork.bottom - mi.rcWork.top) / g.scale;
    SetWindowPos(g.wnd, nullptr, mi.rcWork.left, mi.rcWork.top, w, Px(kH), SWP_NOZORDER | SWP_NOACTIVATE);
    FreeTarget();  // the 3D bulbs are drawn for this scale
    Layout(w);
}

void Settle() { xmas_common::Settle(g.wnd, g.top != 0); }

void ShowMenu(POINT pt) {
    HMENU m = CreatePopupMenu(), colors = CreatePopupMenu(), size = CreatePopupMenu();
    const wchar_t* schemes[] = { T(L"Warm"), T(L"Classic"), T(L"Café"), T(L"Ice") };
    for (UINT i = 0; i < SchemeCount; ++i)
        AppendMenuW(colors, MF_STRING | (g.scheme == i ? MF_CHECKED : 0), CMD_SCHEME + i, schemes[i]);
    const wchar_t* sizes[] = { T(L"Small"), T(L"Medium"), T(L"Large") };
    for (UINT i = 0; i < 3; ++i) AppendMenuW(size, MF_STRING | (g.size == i ? MF_CHECKED : 0), CMD_SIZE + i, sizes[i]);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)colors, T(L"Colours"));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)size, T(L"Bulb size"));
    HMENU style = CreatePopupMenu();
    AppendMenuW(style, MF_STRING | (g.style == Glass3D ? MF_CHECKED : 0), CMD_STYLE + Glass3D, T(L"3D glass"));
    AppendMenuW(style, MF_STRING | (g.style == Simple ? MF_CHECKED : 0), CMD_STYLE + Simple, T(L"Simple"));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)style, T(L"Bulb style"));
    std::vector<Screen> screens = Screens();
    if (screens.size() > 1) {
        HMONITOR now = MonitorFromWindow(g.wnd, MONITOR_DEFAULTTOPRIMARY);
        HMENU sm = CreatePopupMenu();
        for (size_t i = 0; i < screens.size() && i < (size_t)kMaxScreens; ++i) {
            const Screen& sc = screens[i];
            std::wstring label = TF(L"Screen {n}", { { L"n", std::to_wstring(i + 1) } }) + L"  (" +
                                 std::to_wstring(sc.rc.right - sc.rc.left) + L"\u00D7" + std::to_wstring(sc.rc.bottom - sc.rc.top) + L")";
            if (sc.main) label += L"  " + std::wstring(T(L"main"));
            AppendMenuW(sm, MF_STRING | (sc.mon == now ? MF_CHECKED : 0), CMD_SCREEN + (UINT)i, label.c_str());
        }
        AppendMenuW(m, MF_POPUP, (UINT_PTR)sm, T(L"Screen"));
    }
    AppendMenuW(m, MF_STRING | (g.twinkle ? MF_CHECKED : 0), CMD_TWINKLE, T(L"Twinkle"));
    AppendMenuW(m, MF_STRING | (g.top ? MF_CHECKED : 0), CMD_TOP, T(L"Always on top"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CMD_HIDE, T(L"Hide string lights"));
    HWND before = GetForegroundWindow();
    SetForegroundWindow(g.wnd);  // so the menu closes when clicked away
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g.wnd, nullptr);
    if (before && before != g.wnd && IsWindow(before)) SetForegroundWindow(before);
    DestroyMenu(m);
    if (cmd >= CMD_SCHEME && cmd < CMD_SCHEME + SchemeCount) {
        g.scheme = cmd - CMD_SCHEME;
        Save(L"XmasLightsColors", g.scheme);
        int n = kPalettes[g.scheme].count, i = 0;
        for (Bulb& b : g.bulbs) b.color = i++ % n;
        FreeTarget();  // brushes of the new colours
    } else if (cmd >= CMD_SIZE && cmd < CMD_SIZE + 3) {
        g.size = cmd - CMD_SIZE;
        Save(L"XmasLightsSize", g.size);
        Place();
    } else if (cmd >= CMD_SCREEN && cmd < CMD_SCREEN + kMaxScreens && cmd - CMD_SCREEN < screens.size()) {
        const Screen& sc = screens[cmd - CMD_SCREEN];
        g.screen = sc.main ? L"" : sc.device;
        RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"XmasLightsScreen", REG_SZ, g.screen.c_str(),
                        (DWORD)((g.screen.size() + 1) * sizeof(wchar_t)));
        Place();
        g.t = 0;  // light up again, one by one, on the new screen
    } else if (cmd >= CMD_STYLE && cmd < CMD_STYLE + StyleCount) {
        g.style = cmd - CMD_STYLE;
        Save(L"XmasLightsStyle", g.style);
        FreeTarget();
    } else if (cmd == CMD_TWINKLE) {
        g.twinkle = !g.twinkle;
        Save(L"XmasLightsTwinkle", g.twinkle);
    } else if (cmd == CMD_TOP) {
        g.top = !g.top;
        Save(L"XmasLightsTop", g.top);
    } else if (cmd == CMD_HIDE) {
        PostMessageW(g.wnd, WM_CLOSE, 0, 0);
    }
    Settle();
    Wake();
    memory_trim::Soon();
}

int NearestBulb(float x, float y) {
    int best = -1;
    float bestD = 18 * 18;
    for (size_t i = 0; i < g.bulbs.size(); ++i) {
        float dx = g.bulbs[i].p.x - x, dy = g.bulbs[i].p.y - y, d = dx * dx + dy * dy;
        if (d < bestD) { bestD = d; best = (int)i; }
    }
    return best;
}

LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kFrameTimer) Frame();
            else if (wp == kSeasonTimer && !xmas_tree::InSeason()) DestroyWindow(w);  // still wanted next December
            return 0;
        case WM_MOUSEACTIVATE:  // using the strand never brings it over your apps
            return MA_NOACTIVATE;
        case WM_MOUSEMOVE:
            if (g.held < 0 && !g.watching) {
                g.watching = true;
                CursorLogical(g.curX, g.curY);
                Wake();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            float x = (short)LOWORD(lp) / g.scale, y = (short)HIWORD(lp) / g.scale;
            int b = NearestBulb(x, y);
            if (b < 0) return 0;
            g.held = b;
            g.bulbs[b].p.inv = 0;
            g.handX = g.bulbs[b].p.x;
            g.handY = g.bulbs[b].p.y;
            g.handVx = g.handVy = 0;
            SetCapture(w);
            Wake();
            return 0;
        }
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (g.held >= 0) {
                Bulb& b = g.bulbs[g.held];
                b.p.inv = 1;
                // Let go with the hand's speed: it swings on from there.
                float cap = 1500, sp = std::sqrt(g.handVx * g.handVx + g.handVy * g.handVy);
                float k = sp > cap ? cap / sp : 1;
                b.p.px = b.p.x - g.handVx * k * kStep;
                b.p.py = b.p.y - g.handVy * k * kStep;
                g.held = -1;
                if (msg == WM_LBUTTONUP) ReleaseCapture();
                Wake();
            }
            return 0;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        case WM_CONTEXTMENU: {
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            if (pt.x == -1 && pt.y == -1) GetCursorPos(&pt);
            ShowMenu(pt);
            return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            Place();
            Wake();
            return 0;
        case WM_SETTINGCHANGE:
            if (wp == SPI_SETWORKAREA) { Place(); Wake(); }
            return 0;
        case WM_CLOSE:  // hidden on purpose (its menu, or another app's): stays hidden in every app
            Save(L"XmasLights", 0);
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            KillTimer(w, kFrameTimer);
            KillTimer(w, kSeasonTimer);
            FreeAll();
            g.wire.clear();
            g.bulbs.clear();
            g.wire.shrink_to_fit();
            g.bulbs.shrink_to_fit();
            g.wnd = nullptr;
            g.frameMs = 0;
            g.held = -1;
            g.watching = false;
            if (g.mutex) { CloseHandle(g.mutex); g.mutex = nullptr; }
            memory_trim::Soon();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

HWND FindLights() { return FindWindowW(kClass, nullptr); }

void Create() {
    if (g.wnd || FindLights()) return;
    HANDLE m = CreateMutexW(nullptr, FALSE, kMutexName);
    if (!m) return;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(m); return; }  // another app shows them
    g.mutex = m;

    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        wc.lpszClassName = kClass;
        registered = RegisterClassExW(&wc) != 0;
        if (!registered) { CloseHandle(g.mutex); g.mutex = nullptr; return; }
    }
    g.scheme = std::min<DWORD>(Load(L"XmasLightsColors", Warm), SchemeCount - 1);
    g.style = std::min<DWORD>(Load(L"XmasLightsStyle", Glass3D), StyleCount - 1);
    wchar_t dev[64] = {};
    DWORD devSize = sizeof(dev);
    g.screen = RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"XmasLightsScreen", RRF_RT_REG_SZ, nullptr, dev, &devSize) ==
                       ERROR_SUCCESS ? dev : L"";
    g.twinkle = Load(L"XmasLightsTwinkle", 0);
    g.size = std::min<DWORD>(Load(L"XmasLightsSize", 1), 2);
    g.top = Load(L"XmasLightsTop", 0);
    g.t = 0;
    QueryPerformanceFrequency(&g.freq);

    g.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | (g.top ? WS_EX_TOPMOST : 0), kClass, L"String lights",
                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    if (!g.wnd) { CloseHandle(g.mutex); g.mutex = nullptr; return; }
    Place();
    Render();
    Settle();  // before it shows, so it never flashes over your apps
    ShowWindow(g.wnd, SW_SHOWNOACTIVATE);
    Settle();
    Wake();
    SetTimer(g.wnd, kSeasonTimer, 30 * 60 * 1000, nullptr);
}

}  // namespace

bool Showing() { return FindLights() != nullptr; }

void Toggle() {
    if (HWND w = FindLights()) {
        PostMessageW(w, WM_CLOSE, 0, 0);
        return;
    }
    Save(L"XmasLights", 1);
    Create();
}

void Start() {
    if (xmas_tree::InSeason() && Load(L"XmasLights", 0)) Create();
}

}  // namespace xmas_lights
