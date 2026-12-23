#include "xmas_tree.h"

#include <d2d1.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "i18n.h"
#include "memory_trim.h"
#include "xmas_common.h"
#include "xmas_lights.h"

namespace xmas_tree {
namespace {

using xmas_common::Load;
using xmas_common::Save;

constexpr const wchar_t* kClass = L"KrispyXmasTree";
constexpr const wchar_t* kMutexName = L"Local\\KrispyXmasTree";
constexpr UINT_PTR kFrameTimer = 1, kSeasonTimer = 2;
// 15 frames a second while it turns by itself; while it is spun by hand or slows down from a flick, a frame every
// timer tick (about 64 a second), and while dragging also a frame for each mouse move, so it follows the hand.
constexpr UINT kIdleMs = 66, kActiveMs = 15;
constexpr float kPi = 3.14159265f;

// Canvas in logical pixels (scaled by size and DPI).
constexpr float kW = 170, kH = 250;
constexpr float kCx = kW / 2, kTop = 36, kConeH = 160, kRadius = 66, kTilt = 0.18f;
constexpr float kPotTop = 204, kPotBottom = 232;

enum Pattern : DWORD { Twinkle = 0, Chase, Fade, Steady, PatternCount };
enum Cmd : UINT { CMD_PATTERN = 100, CMD_SNOW = 110, CMD_SIZE = 120, CMD_TOP = 130, CMD_HIDE = 140, CMD_GROUND = 150 };
const float kSizes[] = { 0.75f, 1.0f, 1.4f };

// ---- settings (HKCU\Software\WirelessBattery, shared by every app) -------------------------------

bool Wanted() { return Load(L"XmasTree", 1) != 0; }

// ---- the tree model (fixed per run: a seeded random so it looks the same every time) -------------

struct Rng {
    unsigned s = 0x4B5249u;
    float Next() { s = s * 1664525u + 1013904223u; return (s >> 8) * (1.0f / 16777216.0f); }
    float Range(float a, float b) { return a + (b - a) * Next(); }
};

struct Needle { float h, th, rr, len, g; bool frost; };
struct Light { float h, th, speed, phase; int color; };
struct Bauble { float h, th; int color; };
struct Flake { float x, y, speed, size, phase; };

struct Color3 { float r, g, b; };
const Color3 kLightColors[] = { { 1.0f, 0.28f, 0.25f }, { 1.0f, 0.80f, 0.28f }, { 0.38f, 0.62f, 1.0f },
                                { 0.45f, 1.0f, 0.55f }, { 0.95f, 0.50f, 1.0f } };
constexpr int kLightColorCount = 5;
const Color3 kBaubleColors[] = { { 0.85f, 0.12f, 0.16f }, { 0.95f, 0.72f, 0.22f }, { 0.80f, 0.84f, 0.90f }, { 0.20f, 0.42f, 0.90f } };

// Cone radius at height h (0 = top, 1 = bottom), with four tiers that flare out.
float Profile(float h) {
    float local = h * 4 + 0.35f;
    local -= std::floor(local);
    return kRadius * h * (0.72f + 0.28f * local);
}

// ---- state (one tree per process at most) -------------------------------------------------------

struct State {
    HWND wnd = nullptr;
    HANDLE mutex = nullptr;
    ID2D1Factory* factory = nullptr;
    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    ID2D1RadialGradientBrush* glow[kLightColorCount] = {};
    ID2D1RadialGradientBrush* starGlow = nullptr;
    ID2D1StrokeStyle* round = nullptr;
    ID2D1PathGeometry* star = nullptr;
    ID2D1PathGeometry* pot = nullptr;
    ID2D1PathGeometry* body = nullptr;  // the dark inside of the tree, so it never looks see-through
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int bw = 0, bh = 0;

    std::vector<Needle> needles;
    std::vector<Light> lights;
    std::vector<Bauble> baubles;
    std::vector<Flake> flakes;
    Rng rng;

    float yaw = 0, spin = 0.35f, t = 0;
    LARGE_INTEGER last{}, freq{};
    bool dragging = false, moving = false, moved = false;
    POINT dragStart{}, winStart{};
    int lastX = 0;
    LARGE_INTEGER lastMove{};

    DWORD pattern = Twinkle, snow = 1, ground = 1, size = 1, top = 0;
    float scale = 1;
    UINT frameMs = 0;
    LARGE_INTEGER lastRender{};
} g;

template <class T> void Release(T*& p) { if (p) { p->Release(); p = nullptr; } }

void BuildModel() {
    Rng r;
    g.needles.clear();
    for (int i = 0; i < 680; ++i) {
        Needle n;
        n.h = 0.04f + 0.96f * std::sqrt(r.Next());
        n.th = r.Range(0, 2 * kPi);
        n.rr = r.Range(0.55f, 1.0f);
        n.len = r.Range(4.5f, 8.0f);
        n.g = r.Next();
        n.frost = r.Next() < 0.07f;
        g.needles.push_back(n);
    }
    g.lights.clear();
    for (int i = 0; i < 56; ++i) {
        float t = (i + 0.5f) / 56;
        Light l;
        l.h = 0.08f + 0.89f * t;
        l.th = t * 4.6f * 2 * kPi + 2.6f;
        l.speed = r.Range(1.4f, 3.4f);
        l.phase = r.Range(0, 2 * kPi);
        l.color = i % kLightColorCount;
        g.lights.push_back(l);
    }
    g.baubles.clear();
    for (int i = 0; i < 13; ++i) g.baubles.push_back({ r.Range(0.2f, 0.95f), r.Range(0, 2 * kPi), i % 4 });
    g.flakes.clear();
    for (int i = 0; i < 38; ++i) g.flakes.push_back({ r.Range(0, kW), r.Range(0, kH), r.Range(7, 18), r.Range(0.8f, 2.0f), r.Range(0, 2 * kPi) });
}

// ---- Direct2D resources -------------------------------------------------------------------------

void FreeTarget() {
    for (auto*& b : g.glow) Release(b);
    Release(g.starGlow);
    Release(g.brush);
    Release(g.rt);
}

void FreeAll() {
    FreeTarget();
    Release(g.round);
    Release(g.star);
    Release(g.pot);
    Release(g.body);
    Release(g.factory);
    if (g.dc) {
        SelectObject(g.dc, g.oldBmp);
        DeleteDC(g.dc);
        g.dc = nullptr;
    }
    if (g.bmp) { DeleteObject(g.bmp); g.bmp = nullptr; }
    g.bw = g.bh = 0;
}


bool EnsureResources() {
    if (!g.factory && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g.factory))) return false;
    if (!g.round) {
        g.factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND),
                                     nullptr, 0, &g.round);
    }
    if (!g.star && SUCCEEDED(g.factory->CreatePathGeometry(&g.star))) {
        ID2D1GeometrySink* s = nullptr;
        if (SUCCEEDED(g.star->Open(&s))) {
            for (int i = 0; i < 10; ++i) {
                float a = -kPi / 2 + i * kPi / 5, rad = (i % 2) ? 4.6f : 11.0f;
                D2D1_POINT_2F p = D2D1::Point2F(std::cos(a) * rad, std::sin(a) * rad);
                if (i == 0) s->BeginFigure(p, D2D1_FIGURE_BEGIN_FILLED);
                else s->AddLine(p);
            }
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
            s->Release();
        }
    }
    if (!g.pot && SUCCEEDED(g.factory->CreatePathGeometry(&g.pot))) {
        ID2D1GeometrySink* s = nullptr;
        if (SUCCEEDED(g.pot->Open(&s))) {
            s->BeginFigure(D2D1::Point2F(kCx - 22, kPotTop), D2D1_FIGURE_BEGIN_FILLED);
            s->AddLine(D2D1::Point2F(kCx + 22, kPotTop));
            s->AddLine(D2D1::Point2F(kCx + 16, kPotBottom));
            s->AddLine(D2D1::Point2F(kCx - 16, kPotBottom));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
            s->Release();
        }
    }
    if (!g.body && SUCCEEDED(g.factory->CreatePathGeometry(&g.body))) {
        ID2D1GeometrySink* s = nullptr;
        if (SUCCEEDED(g.body->Open(&s))) {
            constexpr int kSteps = 64;
            s->BeginFigure(D2D1::Point2F(kCx, kTop), D2D1_FIGURE_BEGIN_FILLED);
            for (int i = 1; i <= kSteps; ++i) {
                float h = (float)i / kSteps;
                s->AddLine(D2D1::Point2F(kCx + Profile(h) * 0.8f, kTop + h * kConeH));
            }
            for (int i = kSteps; i >= 1; --i) {
                float h = (float)i / kSteps;
                s->AddLine(D2D1::Point2F(kCx - Profile(h) * 0.8f, kTop + h * kConeH));
            }
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
            s->Release();
        }
    }
    if (!g.rt) {
        // On the graphics card where there is one (far less CPU than drawing in software, which also spreads each
        // frame over several cores), else in software.
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                  D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(g.factory->CreateDCRenderTarget(&props, &g.rt))) return false;
        g.rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &g.brush);
        for (int i = 0; i < kLightColorCount; ++i) g.glow[i] = xmas_common::MakeGlow(g.rt, kLightColors[i].r, kLightColors[i].g, kLightColors[i].b);
        g.starGlow = xmas_common::MakeGlow(g.rt, 1.0f, 0.88f, 0.50f);
    }
    return g.brush && g.round && g.star && g.pot && g.body;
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

float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

void SetColor(float r, float gg, float b, float a = 1) { g.brush->SetColor(D2D1::ColorF(r, gg, b, a)); }

void Circle(float x, float y, float rad) { g.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), rad, rad), g.brush); }

void Glow(ID2D1RadialGradientBrush* b, float x, float y, float rad, float opacity) {
    if (!b || opacity <= 0.01f) return;
    b->SetCenter(D2D1::Point2F(x, y));
    b->SetRadiusX(rad);
    b->SetRadiusY(rad);
    b->SetOpacity(Clamp01(opacity));
    g.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), rad, rad), b);
}

float LightLevel(const Light& l, int i) {
    float b = 1;
    switch (g.pattern) {
        case Twinkle: { float s = std::max(0.0f, std::sin(g.t * l.speed + l.phase)); b = 0.3f + 0.7f * s * s; break; }
        case Chase: b = 0.15f + 0.85f * std::pow(0.5f + 0.5f * std::cos(i * 0.55f - g.t * 4.0f), 4.0f); break;
        case Fade: b = 0.2f + 0.8f * (0.5f + 0.5f * std::sin(g.t * 1.6f + l.color * 2 * kPi / kLightColorCount)); break;
        default: b = 0.92f + 0.08f * std::sin(g.t * 7 + l.phase); break;
    }
    // When the tree appears its lights come on from the bottom up.
    return b * Clamp01((g.t - (1 - l.h) * 0.9f) / 0.4f);
}

struct Item { float z; int kind, index; };

void DrawSnow(bool front) {
    if (!g.snow) return;
    for (size_t i = front ? 1 : 0; i < g.flakes.size(); i += 2) {
        const Flake& f = g.flakes[i];
        SetColor(0.94f, 0.97f, 1.0f, front ? 0.9f : 0.55f);
        Circle(f.x + std::sin(g.t * 0.9f + f.phase) * 4, f.y, f.size * (front ? 1.0f : 0.8f));
    }
}

void Render() {
    if (!EnsureResources()) return;
    const float s = g.scale;
    int w = (int)std::ceil(kW * s), h = (int)std::ceil(kH * s);
    if (!EnsureBitmap(w, h)) return;
    RECT rc{ 0, 0, w, h };
    if (FAILED(g.rt->BindDC(g.dc, &rc))) return;

    g.rt->BeginDraw();
    g.rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    g.rt->SetTransform(D2D1::Matrix3x2F::Scale(s, s));

    DrawSnow(false);
    // Snow on the ground (optional), trunk and pot.
    if (g.ground) {
        SetColor(0.90f, 0.94f, 1.0f, 0.92f);
        g.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kCx, kPotBottom + 3), 60, 9), g.brush);
    }
    SetColor(0.38f, 0.23f, 0.12f);
    g.rt->FillRectangle(D2D1::RectF(kCx - 7, kTop + kConeH - 14, kCx + 7, kPotTop + 2), g.brush);
    SetColor(0.70f, 0.11f, 0.14f);
    g.rt->FillGeometry(g.pot, g.brush);
    SetColor(0.95f, 0.74f, 0.25f);
    g.rt->FillRectangle(D2D1::RectF(kCx - 24, kPotTop - 1, kCx + 24, kPotTop + 5), g.brush);
    SetColor(1, 1, 1, 0.18f);
    g.rt->FillRectangle(D2D1::RectF(kCx - 13, kPotTop + 7, kCx - 9, kPotBottom - 4), g.brush);

    // Everything on the cone, back to front.
    const float cy = std::cos(g.yaw), sy = std::sin(g.yaw);
    auto project = [&](float hh, float th, float rad, float& x, float& y, float& z) {
        float c = std::cos(th), sn = std::sin(th);
        float a = sn * cy + c * sy, b = c * cy - sn * sy;  // sin(th + yaw), cos(th + yaw)
        x = kCx + rad * a;
        z = rad * b;
        y = kTop + hh * kConeH + z * kTilt;
    };
    static std::vector<Item> items;
    items.clear();
    float x, y, z;
    for (size_t i = 0; i < g.needles.size(); ++i) {
        const Needle& n = g.needles[i];
        project(n.h, n.th, Profile(n.h) * n.rr, x, y, z);
        items.push_back({ z, 0, (int)i });
    }
    constexpr int kGarland = 110;
    for (int i = 0; i < kGarland; ++i) {
        float t = 0.05f + 0.93f * (i + 0.5f) / kGarland;
        project(t, t * 3.2f * 2 * kPi + 1.0f, Profile(t) * 1.02f, x, y, z);
        items.push_back({ z + 0.5f, 1, i });
    }
    for (size_t i = 0; i < g.baubles.size(); ++i) {
        const Bauble& b = g.baubles[i];
        project(b.h, b.th, Profile(b.h) * 1.0f, x, y, z);
        items.push_back({ z + 0.8f, 2, (int)i });
    }
    for (size_t i = 0; i < g.lights.size(); ++i) {
        const Light& l = g.lights[i];
        project(l.h, l.th, Profile(l.h) * 1.04f, x, y, z);
        items.push_back({ z + 1.0f, 3, (int)i });
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.z < b.z; });
    SetColor(0.04f, 0.17f, 0.09f);
    g.rt->FillGeometry(g.body, g.brush);

    for (const Item& it : items) {
        if (it.kind == 0) {
            const Needle& n = g.needles[it.index];
            float rad = Profile(n.h) * n.rr;
            project(n.h, n.th, rad, x, y, z);
            float facing = rad > 0.01f ? z / rad : 0;      // -1 back .. 1 front
            float side = rad > 0.01f ? (kCx - x) / rad : 0;  // lit from the upper left
            float light = Clamp01(0.32f + 0.5f * (0.5f + 0.5f * facing) + 0.18f * side) * (0.6f + 0.4f * n.rr);
            float r = 0.07f + 0.13f * n.g, gg = 0.34f + 0.24f * n.g, b = 0.17f + 0.12f * n.g;
            if (n.frost && facing > -0.2f) { r = 0.86f; gg = 0.92f; b = 0.97f; }
            SetColor(r * light, gg * light, b * light);
            float out = rad > 0.01f ? (x - kCx) / rad : 0;
            g.rt->DrawLine(D2D1::Point2F(x, y), D2D1::Point2F(x + out * n.len * 0.8f, y + n.len * 0.55f), g.brush, 2.8f, g.round);
        } else if (it.kind == 1) {
            float t0 = 0.05f + 0.93f * it.index / kGarland, t1 = 0.05f + 0.93f * (it.index + 1.0f) / kGarland;
            float x0, y0, z0, x1, y1, z1;
            project(t0, t0 * 3.2f * 2 * kPi + 1.0f, Profile(t0) * 1.02f, x0, y0, z0);
            project(t1, t1 * 3.2f * 2 * kPi + 1.0f, Profile(t1) * 1.02f, x1, y1, z1);
            float rad = Profile((t0 + t1) / 2) + 0.01f;
            float l = 0.35f + 0.65f * (0.5f + 0.5f * (z0 + z1) / (2 * rad));
            SetColor(1.0f * l, 0.83f * l, 0.40f * l);
            g.rt->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), g.brush, 1.7f, g.round);
        } else if (it.kind == 2) {
            const Bauble& b = g.baubles[it.index];
            float rad = Profile(b.h);
            project(b.h, b.th, rad, x, y, z);
            float l = 0.4f + 0.6f * (0.5f + 0.5f * z / (rad + 0.01f));
            const Color3& c = kBaubleColors[b.color];
            SetColor(c.r * l, c.g * l, c.b * l);
            Circle(x, y + 3, 3.8f);
            SetColor(1, 1, 1, 0.75f * l);
            Circle(x - 1.2f, y + 1.8f, 1.1f);
        } else {
            const Light& lt = g.lights[it.index];
            float rad = Profile(lt.h) * 1.04f;
            project(lt.h, lt.th, rad, x, y, z);
            float vis = 0.3f + 0.7f * (0.5f + 0.5f * z / (rad + 0.01f));
            float lv = LightLevel(lt, it.index);
            const Color3& c = kLightColors[lt.color];
            Glow(g.glow[lt.color], x, y, 7.5f * (0.8f + 0.2f * vis), lv * vis * 0.85f);
            float wmix = lv * 0.55f;
            float dim = 0.35f + 0.65f * std::max(lv, 0.25f);
            SetColor((c.r + (1 - c.r) * wmix) * dim, (c.g + (1 - c.g) * wmix) * dim, (c.b + (1 - c.b) * wmix) * dim, 0.5f + 0.5f * vis);
            Circle(x, y, 2.1f);
        }
    }

    // The star turns with the tree: a flat star seen side-on is thin.
    float face = std::cos(g.yaw * 1.0f);
    float starY = kTop - 6;
    Glow(g.starGlow, kCx, starY, 26, (0.45f + 0.2f * std::sin(g.t * 2.2f)) * Clamp01(g.t / 1.2f + 0.3f));
    g.rt->SetTransform(D2D1::Matrix3x2F::Scale(std::max(0.16f, std::fabs(face)), 1) * D2D1::Matrix3x2F::Translation(kCx, starY) *
                       D2D1::Matrix3x2F::Scale(s, s));
    if (face >= 0) SetColor(1.0f, 0.86f, 0.32f);
    else SetColor(0.86f, 0.66f, 0.20f);
    g.rt->FillGeometry(g.star, g.brush);
    SetColor(1, 0.97f, 0.8f, 0.8f);
    g.rt->DrawGeometry(g.star, g.brush, 0.8f);
    g.rt->SetTransform(D2D1::Matrix3x2F::Scale(s, s));

    DrawSnow(true);

    if (g.rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) { FreeTarget(); return; }

    RECT wr;
    GetWindowRect(g.wnd, &wr);
    POINT pos{ wr.left, wr.top }, src{ 0, 0 };
    SIZE sz{ w, h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g.wnd, nullptr, &pos, &sz, g.dc, &src, 0, &bf, ULW_ALPHA);
    QueryPerformanceCounter(&g.lastRender);
}

void Step() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)(now.QuadPart - g.last.QuadPart) / (float)g.freq.QuadPart;
    g.last = now;
    if (dt > 0.1f) dt = 0.1f;
    if (dt < 0) dt = 0;
    g.t += dt;
    if (!g.dragging || g.moving) {
        const float idle = 0.35f;
        g.spin += (idle - g.spin) * std::min(1.0f, dt * 1.2f);  // a flick slows back to the idle turn
        g.yaw += g.spin * dt;
    }
    if (g.yaw > 2 * kPi) g.yaw -= 2 * kPi;
    if (g.yaw < 0) g.yaw += 2 * kPi;
    for (Flake& f : g.flakes) {
        f.y += f.speed * dt;
        if (f.y > kH + 3) { f.y = -3; f.x = g.rng.Range(0, kW); }
    }
}

// ---- window -------------------------------------------------------------------------------------

// False while windows cover the tree (or the screen is locked): then the frames are not drawn at all.
// Checks the star, the middle of the tree and the pot, which are never transparent.
bool OnScreen() {
    RECT r;
    GetWindowRect(g.wnd, &r);
    const float ys[] = { kTop - 6, kTop + kConeH * 0.6f, (kPotTop + kPotBottom) / 2 };
    for (float y : ys) {
        POINT p{ r.left + (LONG)(kCx * g.scale), r.top + (LONG)(y * g.scale) };
        HWND w = WindowFromPoint(p);
        if (w && GetAncestor(w, GA_ROOT) == g.wnd) return true;
    }
    return false;
}

void Settle() { xmas_common::Settle(g.wnd, g.top != 0); }

void SetFrameRate(UINT ms) {
    if (g.frameMs == ms) return;
    g.frameMs = ms;
    SetTimer(g.wnd, kFrameTimer, ms, nullptr);
}

int Px(float v) { return (int)std::ceil(v * g.scale); }

void UpdateScale(UINT dpi) { g.scale = kSizes[std::min<DWORD>(g.size, 2)] * (dpi ? dpi : 96) / 96.0f; }

void SavePosition() {
    RECT r;
    GetWindowRect(g.wnd, &r);
    Save(L"XmasTreeX", (DWORD)r.left);
    Save(L"XmasTreeY", (DWORD)r.top);
}

void ShowMenu(POINT pt) {
    HMENU m = CreatePopupMenu(), lights = CreatePopupMenu(), size = CreatePopupMenu();
    const wchar_t* patterns[] = { T(L"Twinkle"), T(L"Chase"), T(L"Fade"), T(L"Steady") };
    for (UINT i = 0; i < PatternCount; ++i)
        AppendMenuW(lights, MF_STRING | (g.pattern == i ? MF_CHECKED : 0), CMD_PATTERN + i, patterns[i]);
    const wchar_t* sizes[] = { T(L"Small"), T(L"Medium"), T(L"Large") };
    for (UINT i = 0; i < 3; ++i) AppendMenuW(size, MF_STRING | (g.size == i ? MF_CHECKED : 0), CMD_SIZE + i, sizes[i]);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)lights, T(L"Lights"));
    AppendMenuW(m, MF_POPUP, (UINT_PTR)size, T(L"Size"));
    AppendMenuW(m, MF_STRING | (g.snow ? MF_CHECKED : 0), CMD_SNOW, T(L"Falling snow"));
    AppendMenuW(m, MF_STRING | (g.ground ? MF_CHECKED : 0), CMD_GROUND, T(L"Snow under the pot"));
    AppendMenuW(m, MF_STRING | (g.top ? MF_CHECKED : 0), CMD_TOP, T(L"Always on top"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CMD_HIDE, T(L"Hide Christmas tree"));
    HWND before = GetForegroundWindow();
    SetForegroundWindow(g.wnd);  // so the menu closes when clicked away
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g.wnd, nullptr);
    // Give the focus back to the app that had it, and the tree back to its place.
    if (before && before != g.wnd && IsWindow(before)) SetForegroundWindow(before);
    Settle();
    DestroyMenu(m);
    if (cmd >= CMD_PATTERN && cmd < CMD_PATTERN + PatternCount) {
        g.pattern = cmd - CMD_PATTERN;
        Save(L"XmasTreePattern", g.pattern);
    } else if (cmd >= CMD_SIZE && cmd < CMD_SIZE + 3) {
        RECT r;
        GetWindowRect(g.wnd, &r);
        g.size = cmd - CMD_SIZE;
        Save(L"XmasTreeSize", g.size);
        UpdateScale(GetDpiForWindow(g.wnd));
        // Keep the pot where it stands.
        SetWindowPos(g.wnd, nullptr, (r.left + r.right) / 2 - Px(kW) / 2, r.bottom - Px(kH), Px(kW), Px(kH), SWP_NOZORDER | SWP_NOACTIVATE);
        SavePosition();
    } else if (cmd == CMD_GROUND) {
        g.ground = !g.ground;
        Save(L"XmasTreeGround", g.ground);
    } else if (cmd == CMD_SNOW) {
        g.snow = !g.snow;
        Save(L"XmasTreeSnow", g.snow);
    } else if (cmd == CMD_TOP) {
        g.top = !g.top;
        Save(L"XmasTreeTop", g.top);
        Settle();
    } else if (cmd == CMD_HIDE) {
        PostMessageW(g.wnd, WM_CLOSE, 0, 0);
    }
    memory_trim::Soon();
}

LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kFrameTimer) {
                Step();
                if (g.dragging || OnScreen()) Render();
                SetFrameRate((g.dragging && !g.moving) || std::fabs(g.spin - 0.35f) > 0.05f ? kActiveMs : kIdleMs);
            } else if (wp == kSeasonTimer && !InSeason()) {
                DestroyWindow(w);  // the season is over; still wanted next December
            }
            return 0;
        case WM_LBUTTONDOWN: {
            SetCapture(w);
            g.dragging = true;
            g.moved = false;
            GetCursorPos(&g.dragStart);
            RECT r;
            GetWindowRect(w, &r);
            g.winStart = { r.left, r.top };
            float ly = (short)HIWORD(lp) / g.scale;
            g.moving = (wp & MK_CONTROL) || ly >= kPotTop - 2;
            g.lastX = g.dragStart.x;
            QueryPerformanceCounter(&g.lastMove);
            if (!g.moving) SetFrameRate(kActiveMs);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (g.dragging) {
                POINT p;
                GetCursorPos(&p);
                if (g.moving) {
                    SetWindowPos(w, nullptr, g.winStart.x + p.x - g.dragStart.x, g.winStart.y + p.y - g.dragStart.y, 0, 0,
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    g.moved = true;
                } else {
                    LARGE_INTEGER now;
                    QueryPerformanceCounter(&now);
                    float dt = std::max(0.001f, (float)(now.QuadPart - g.lastMove.QuadPart) / (float)g.freq.QuadPart);
                    float dYaw = (p.x - g.lastX) / g.scale * 0.03f;
                    g.yaw += dYaw;
                    g.spin = g.spin * 0.5f + std::max(-12.0f, std::min(12.0f, dYaw / dt)) * 0.5f;
                    g.lastX = p.x;
                    g.lastMove = now;
                    // Draw now instead of at the next tick, at most about 120 times a second (fast mice send more).
                    if ((now.QuadPart - g.lastRender.QuadPart) * 1000 >= g.freq.QuadPart * 8) Render();
                }
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (g.dragging) {
                g.dragging = false;
                if (msg == WM_LBUTTONUP) ReleaseCapture();
                if (g.moved) SavePosition();
                // Let go after holding still: it stops, then picks up the idle turn again.
                LARGE_INTEGER now;
                QueryPerformanceCounter(&now);
                if (!g.moving && (now.QuadPart - g.lastMove.QuadPart) > g.freq.QuadPart / 10) g.spin = 0;
                g.moving = false;
            }
            return 0;
        case WM_MOUSEACTIVATE:  // clicking or dragging the tree never brings it over your apps
            return MA_NOACTIVATE;
        case WM_LBUTTONDBLCLK:
            g.pattern = (g.pattern + 1) % PatternCount;
            Save(L"XmasTreePattern", g.pattern);
            return 0;
        case WM_SETCURSOR: {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w, &p);
            bool pot = p.y / g.scale >= kPotTop - 2 || (GetKeyState(VK_CONTROL) & 0x8000);
            SetCursor(LoadCursorW(nullptr, pot ? IDC_SIZEALL : IDC_HAND));
            return TRUE;
        }
        case WM_CONTEXTMENU: {
            POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
            if (pt.x == -1 && pt.y == -1) GetCursorPos(&pt);
            ShowMenu(pt);
            return 0;
        }
        case WM_DPICHANGED: {
            UpdateScale(HIWORD(wp));
            auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(w, nullptr, r->left, r->top, Px(kW), Px(kH), SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_CLOSE:  // hidden on purpose (its menu, or another app's): stays hidden in every app
            Save(L"XmasTree", 0);
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            KillTimer(w, kFrameTimer);
            KillTimer(w, kSeasonTimer);
            FreeAll();
            g.wnd = nullptr;
            if (g.mutex) { CloseHandle(g.mutex); g.mutex = nullptr; }
            memory_trim::Soon();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

HWND FindTree() { return FindWindowW(kClass, nullptr); }

void Create() {
    if (g.wnd || FindTree()) return;
    HANDLE m = CreateMutexW(nullptr, FALSE, kMutexName);
    if (!m) return;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(m); return; }  // another app is showing it
    g.mutex = m;

    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        wc.lpszClassName = kClass;
        registered = RegisterClassExW(&wc) != 0;
        if (!registered) { CloseHandle(g.mutex); g.mutex = nullptr; return; }
    }

    g.pattern = std::min<DWORD>(Load(L"XmasTreePattern", Twinkle), PatternCount - 1);
    g.snow = Load(L"XmasTreeSnow", 1);
    g.ground = Load(L"XmasTreeGround", 1);
    g.size = std::min<DWORD>(Load(L"XmasTreeSize", 1), 2);
    g.top = Load(L"XmasTreeTop", 0);
    if (g.needles.empty()) BuildModel();
    g.t = 0;
    g.spin = 0.35f;
    QueryPerformanceFrequency(&g.freq);
    QueryPerformanceCounter(&g.last);

    // Where it stood last time, if that is still on a screen; else the bottom right corner above the taskbar.
    POINT saved{ (LONG)Load(L"XmasTreeX", 0x80000000u), (LONG)Load(L"XmasTreeY", 0x80000000u) };
    HMONITOR mon = MonitorFromPoint(saved, MONITOR_DEFAULTTONULL);
    if (saved.x == (LONG)0x80000000 || !mon) mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = xmas_common::MonitorDpi(mon);
    UpdateScale(dpiX);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    int x = mi.rcWork.right - Px(kW) - Px(20), y = mi.rcWork.bottom - Px(kH) - Px(6);
    if (saved.x != (LONG)0x80000000 && MonitorFromPoint(saved, MONITOR_DEFAULTTONULL)) { x = saved.x; y = saved.y; }

    g.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | (g.top ? WS_EX_TOPMOST : 0), kClass,
                            L"Christmas tree", WS_POPUP, x, y, Px(kW), Px(kH), nullptr, nullptr, inst, nullptr);
    if (!g.wnd) { CloseHandle(g.mutex); g.mutex = nullptr; return; }
    UINT dpi = GetDpiForWindow(g.wnd);
    if (dpi && dpi != dpiX) {
        UpdateScale(dpi);
        SetWindowPos(g.wnd, nullptr, 0, 0, Px(kW), Px(kH), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    Render();
    Settle();  // before it shows, so it never flashes over your apps
    ShowWindow(g.wnd, SW_SHOWNOACTIVATE);
    Settle();
    g.frameMs = 0;
    SetFrameRate(kIdleMs);
    SetTimer(g.wnd, kSeasonTimer, 30 * 60 * 1000, nullptr);
}

}  // namespace

bool InSeason() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return (st.wMonth == 12 && st.wDay >= 22) || (st.wMonth == 1 && st.wDay <= 10);
}

void AddMenuItem(HMENU menu, UINT id) {
    if (!InSeason()) return;
    AppendMenuW(menu, MF_STRING | (FindTree() ? MF_CHECKED : 0), id, T(L"Christmas tree"));
    AppendMenuW(menu, MF_STRING | (xmas_lights::Showing() ? MF_CHECKED : 0), id + 1, T(L"String lights"));
}

bool Command(UINT id) {
    if (id == kMenuId) Toggle();
    else if (id == kLightsMenuId) xmas_lights::Toggle();
    else return false;
    return true;
}

bool Showing() { return FindTree() != nullptr; }

void Toggle() {
    if (HWND w = FindTree()) {
        PostMessageW(w, WM_CLOSE, 0, 0);
        return;
    }
    Save(L"XmasTree", 1);
    Create();
}

void Start() {
    if (!InSeason()) return;
    if (Wanted()) Create();
    xmas_lights::Start();
}

}  // namespace xmas_tree
