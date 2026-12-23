// See krispy_ui.h.
#include "krispy_ui.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace kui {

namespace {
constexpr wchar_t kKey[] = L"Software\\WirelessBattery";
float Clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
}  // namespace

Col Mix(Col a, Col b, float t) {
    t = Clamp(t, 0, 1);
    Col out = 0;
    for (int s = 0; s < 32; s += 8) {
        const float x = (float)((a >> s) & 255), y = (float)((b >> s) & 255);
        out |= (Col)(x + (y - x) * t + 0.5f) << s;
    }
    return out;
}

// ---- the styles ----

const Tok& Tokens(int style, bool dark) {
    static const Tok classicDark = {
        X(0x0f0f11), X(0x18181b), X(0x27272a), X(0x1f1f23), X(0x18181b), X(0x18181b), X(0x1f1f23), X(0xfafafa), X(0xa1a1aa), X(0x8a8a94),
        X(0x3f3f46), X(0x2e2e33), X(0xfb923c), X(0x38bdf8), XA(0x38bdf8, 0.14f), X(0x34d399), X(0xfbbf24), X(0xf87171), XA(0xf87171, 0.14f),
        X(0x2c2c31), X(0xfafafa), X(0x18181b), X(0x141416), X(0x2c2c31), X(0x26262b), X(0x34d399), X(0x38bdf8), X(0xfbbf24), X(0xf87171), true, false };
    static const Tok classicLight = {
        X(0xe9ebef), X(0xeceef1), X(0xffffff), X(0xffffff), X(0xf4f4f6), X(0xf4f4f5), X(0xffffff), X(0x18181b), X(0x5f5f68), X(0x6b6b75),
        X(0xdcdce2), X(0xe6e6ea), X(0xb4470b), X(0x0272ad), XA(0x0272ad, 0.10f), X(0x0b7a55), X(0xa34a07), X(0xcf2222), XA(0xcf2222, 0.09f),
        X(0xececf0), X(0x18181b), X(0xffffff), X(0xffffff), X(0xececf0), X(0xd5d9e0), X(0x10b981), X(0x0ea5e9), X(0xf59e0b), X(0xef4444), false, false };
    static const Tok pixel = {
        X(0x0f0f11), X(0x141416), X(0x15161b), X(0x15161b), X(0x15161b), X(0x0f1014), X(0x20222a), X(0xf3f1ea), X(0xb0aea8), X(0x97959e),
        X(0x343741), X(0x2a2c34), X(0xfacc15), X(0x38bdf8), XA(0x38bdf8, 0.15f), X(0x4ade80), X(0xfacc15), X(0xff8a6a), XA(0xff7a45, 0.16f),
        X(0x2a2c34), X(0xf3f1ea), X(0x15161b), X(0x0f1014), X(0x2a2c34), X(0x2b3b63), X(0x4ade80), X(0x38bdf8), X(0xfacc15), X(0xff7a45), true, true };
    static const Tok xmas = {
        X(0x0e1712), X(0x0a110d), X(0x13201a), X(0x13201a), X(0x13201a), X(0x0c1611), X(0x1a2a21), X(0xfff8ef), X(0xb3c2b8), X(0x94a89b),
        X(0x2c4035), X(0x24342b), X(0xf6c945), X(0xf6c945), XA(0xf6c945, 0.14f), X(0x5fd07d), X(0xf6c945), X(0xff7a70), XA(0xff5a4f, 0.16f),
        X(0x24382d), X(0xf6c945), X(0x13201a), X(0x0c1611), X(0x24382d), X(0x1f3a2c), X(0x2fa84f), X(0xf6c945), X(0xf6c945), X(0xe23b3b), true, true };
    return style == kPixel ? pixel : style == kXmas ? xmas : dark ? classicDark : classicLight;
}

int LoadStyle(const wchar_t* name) {
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS) {
        size = sizeof(v);
        if (RegGetValueW(HKEY_CURRENT_USER, kKey, L"WidgetsStyle", RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS) v = 0;
    }
    return v < kStyleCount ? (int)v : 0;
}

void SaveStyle(const wchar_t* name, int style) {
    DWORD v = (DWORD)style;
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_DWORD, &v, sizeof(v));
}

bool AppsDark() {
    DWORD v = 1, size = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD,
                 nullptr, &v, &size);
    return v == 0;
}

bool MotionOff() {
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return !on;
}

// ---- icons ----

const char* const kBolt = "M13 2 5 13.5h5.5L10 22l9-12h-6z";

const char* IconPath(const char* name) {
    static const struct { const char* n; const char* d; } k[] = {
        { "mouse", "M12 3a5 5 0 0 1 5 5v8a5 5 0 0 1-10 0v-8a5 5 0 0 1 5-5zM12 7v4" },
        { "keyboard", "M4.5 6h15a2.5 2.5 0 0 1 2.5 2.5v7a2.5 2.5 0 0 1-2.5 2.5h-15a2.5 2.5 0 0 1-2.5-2.5v-7a2.5 2.5 0 0 1 2.5-2.5z"
                      "M6 10h.01M10 10h.01M14 10h.01M18 10h.01M7.5 14h9" },
        { "headset", "M4 14v-2a8 8 0 0 1 16 0v2M4.6 13h1.3a1.6 1.6 0 0 1 1.6 1.6v3.8a1.6 1.6 0 0 1-1.6 1.6h-1.3a1.6 1.6 0 0 1-1.6-1.6v-3.8"
                     "a1.6 1.6 0 0 1 1.6-1.6zM18.1 13h1.3a1.6 1.6 0 0 1 1.6 1.6v3.8a1.6 1.6 0 0 1-1.6 1.6h-1.3a1.6 1.6 0 0 1-1.6-1.6v-3.8a1.6 1.6 0 0 1 1.6-1.6z" },
        { "gamepad", "M7 7h10a5 5 0 0 1 4.9 5.8l-.5 3.2a2.6 2.6 0 0 1-4.6 1.2L15 15H9l-1.8 2.2A2.6 2.6 0 0 1 2.6 16l-.5-3.2A5 5 0 0 1 7 7Z"
                     "M8 9.5v3M6.5 11h3M15.5 10h.01M17.5 12h.01" },
        { "buds", "M9 5H7.5a3.5 3.5 0 0 0 0 7H9zM9 5v14M15 5h1.5a3.5 3.5 0 0 1 0 7H15zM15 5v14" },
        { "budL", "M14 4h-2.5a4.5 4.5 0 0 0 0 9H14zM14 4v16" },
        { "budR", "M10 4h2.5a4.5 4.5 0 0 1 0 9H10zM10 4v16" },
        { "budCase", "M8.5 6h7a5 5 0 0 1 5 5v3a5 5 0 0 1-5 5h-7a5 5 0 0 1-5-5v-3a5 5 0 0 1 5-5zM3.5 11h17M11 14h2" },
        { "phone", "M9.5 2.5h5a2.5 2.5 0 0 1 2.5 2.5v14a2.5 2.5 0 0 1-2.5 2.5h-5a2.5 2.5 0 0 1-2.5-2.5v-14a2.5 2.5 0 0 1 2.5-2.5zM11 18.5h2" },
        { "mic", "M12 3a3 3 0 0 1 3 3v5a3 3 0 0 1-6 0v-5a3 3 0 0 1 3-3zM5.5 11.5a6.5 6.5 0 0 0 13 0M12 18v3" },
        { "micoff", "M12 3a3 3 0 0 1 3 3v5a3 3 0 0 1-6 0v-5a3 3 0 0 1 3-3zM5.5 11.5a6.5 6.5 0 0 0 13 0M12 18v3M4 4l16 16" },
        { "speaker", "M8.5 2.5h7a2.5 2.5 0 0 1 2.5 2.5v14a2.5 2.5 0 0 1-2.5 2.5h-7a2.5 2.5 0 0 1-2.5-2.5v-14a2.5 2.5 0 0 1 2.5-2.5z"
                     "M8.8 14.5a3.2 3.2 0 1 0 6.4 0a3.2 3.2 0 1 0-6.4 0zM12 7h.01" },
        { "volume", "M4 9.5h3.5L12 5.5v13l-4.5-4H4zM15.5 9.2a4 4 0 0 1 0 5.6M18.2 6.8a7.6 7.6 0 0 1 0 10.4" },
        { "volumeoff", "M4 9.5h3.5L12 5.5v13l-4.5-4H4zM16 9.5l5 5M21 9.5l-5 5" },
        { "touchpad", "M5 5h14a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2h-14a2 2 0 0 1-2-2v-10a2 2 0 0 1 2-2zM3 14.5h18M12 14.5v4.5" },
        { "device", "M7 5h10a3 3 0 0 1 3 3v8a3 3 0 0 1-3 3h-10a3 3 0 0 1-3-3v-8a3 3 0 0 1 3-3zM10 10a2 2 0 1 1 2.6 1.9c-.4.2-.6.5-.6 1M12 15.5h.01" },
        { "wifi", "M4 10a12 12 0 0 1 16 0M7 13.5a7.5 7.5 0 0 1 10 0M12 18h.01" },
        { "bt", "M7 8l10 8-5 4V4l5 4L7 16" },
        { "usb", "M12 21V4M9 7l3-3 3 3M7 12v2.5l5 2.5 5-3.5V11" },
        { "check", "M5 12.5l4.5 4.5L19 7.5" },
        { "x", "M6 6l12 12M18 6L6 18" },
        { "min", "M6 12h12" },
        { "max", "M8 6.5h8a1.5 1.5 0 0 1 1.5 1.5v8a1.5 1.5 0 0 1-1.5 1.5h-8a1.5 1.5 0 0 1-1.5-1.5v-8a1.5 1.5 0 0 1 1.5-1.5z" },
        { "back", "M15 5l-7 7 7 7" },
        { "next", "M9 5l7 7-7 7" },
        { "down", "M6 9l6 6 6-6" },
        { "dots", "M6 12h.01M12 12h.01M18 12h.01" },
        { "refresh", "M20 11a8 8 0 1 0-2.3 5.7M20 4v7h-7" },
        { "up", "M12 20V5M6 11l6-6 6 6" },
        { "moon", "M20 14.5A8 8 0 0 1 9.5 4a8 8 0 1 0 10.5 10.5Z" },
        { "warn", "M12 4l9 16H3zM12 10v4M12 17h.01" },
        { "chart", "M5 19v-7M12 19V5M19 19v-10" },
        { "sliders", "M4 7h9M19 7h1M4 17h1M11 17h9M13.5 7a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0zM5.5 17a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0z" },
        { "bar", "M5.5 5h13a2.5 2.5 0 0 1 2.5 2.5v9a2.5 2.5 0 0 1-2.5 2.5h-13a2.5 2.5 0 0 1-2.5-2.5v-9a2.5 2.5 0 0 1 2.5-2.5zM3 15h18M7 17h.01M11 17h.01" },
        { "look", "M3.5 12a8.5 8.5 0 1 0 17 0a8.5 8.5 0 1 0-17 0zM12 3.5v17M12 8h7.5M12 12h8.5M12 16h7.5" },
        { "bell", "M6 16.5V11a6 6 0 0 1 12 0v5.5l1.5 1.5h-15zM10.5 21h3" },
        { "heart", "M12 20l-7.3-7.2a4.7 4.7 0 0 1 6.6-6.7l.7.7.7-.7a4.7 4.7 0 0 1 6.6 6.7z" },
        { "help", "M3.5 12a8.5 8.5 0 1 0 17 0a8.5 8.5 0 1 0-17 0zM9.8 9.7a2.3 2.3 0 1 1 3.2 2.1c-.7.3-1 .8-1 1.5M12 16.3h.01" },
        { "trash", "M5 7h14M10 7V4.5h4V7M7 7l1 13h8l1-13" },
    };
    for (const auto& i : k)
        if (!std::strcmp(i.n, name)) return i.d;
    return nullptr;
}

// ---- paths ----

Xf Xf::Then(const Xf& o) const {
    return { a * o.a + b * o.c, a * o.b + b * o.d, c * o.a + d * o.c, c * o.b + d * o.d, e * o.a + f * o.c + o.e, e * o.b + f * o.d + o.f };
}
Xf Xf::Turn(float degrees) {
    const float r = degrees * 0.01745329f, s = std::sin(r), q = std::cos(r);
    return { q, s, -s, q, 0, 0 };
}

namespace {

using Pt = POINTFLOAT;
using Polys = std::vector<std::vector<Pt>>;

// An SVG path's subpaths as points, placed by `m`. `closed[i]`: it ended with z.
void Flatten(const char* s, const Xf& m, Polys& out, std::vector<bool>& closed) {
    const float grow = std::sqrt(std::fabs(m.a * m.d - m.b * m.c));
    auto put = [&](float x, float y) { out.back().push_back({ x * m.a + y * m.c + m.e, x * m.b + y * m.d + m.f }); };
    auto steps = [&](float length) { return (int)Clamp(length * grow / 1.6f, 3, 48); };
    auto isNum = [](char c) { return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.'; };
    auto skip = [&] { while (*s == ' ' || *s == ',' || *s == '\n') ++s; };
    auto flag = [&] {  // an arc's flags may be written together: "a5 5 0 015 5"
        skip();
        return *s ? *s++ == '1' : false;
    };
    auto num = [&]() -> float {
        skip();
        char* end = nullptr;
        const float v = std::strtof(s, &end);
        if (end == s) return 0;
        s = end;
        return v;
    };
    float x = 0, y = 0, sx = 0, sy = 0;
    char c = 0;
    while (true) {
        skip();
        if (!*s) break;
        if (!isNum(*s)) c = *s++;
        else if (!c || c == 'z' || c == 'Z') break;
        const bool rel = c >= 'a';
        const float bx = rel ? x : 0, by = rel ? y : 0;
        switch (c) {
            case 'M': case 'm':
                x = bx + num(), y = by + num(), sx = x, sy = y;
                out.emplace_back(), closed.push_back(false);
                put(x, y);
                c = rel ? 'l' : 'L';
                continue;
            case 'z': case 'Z':
                if (!closed.empty()) closed.back() = true;
                x = sx, y = sy;
                continue;
            default: break;
        }
        if (out.empty()) return;
        if (closed.back()) out.emplace_back(), closed.push_back(false), put(x, y);
        switch (c) {
            case 'L': case 'l': x = bx + num(), y = by + num(), put(x, y); break;
            case 'H': case 'h': x = bx + num(), put(x, y); break;
            case 'V': case 'v': y = by + num(), put(x, y); break;
            case 'C': case 'c': case 'Q': case 'q': {
                float p[6];
                const bool cubic = c == 'C' || c == 'c';
                for (int i = 0; i < (cubic ? 6 : 4); ++i) p[i] = num() + (i & 1 ? by : bx);
                if (!cubic) {
                    const float qx = p[0], qy = p[1], ex = p[2], ey = p[3];
                    p[0] = x + (qx - x) * 2 / 3, p[1] = y + (qy - y) * 2 / 3, p[2] = ex + (qx - ex) * 2 / 3, p[3] = ey + (qy - ey) * 2 / 3, p[4] = ex, p[5] = ey;
                }
                const int n = steps(std::hypot(p[0] - x, p[1] - y) + std::hypot(p[2] - p[0], p[3] - p[1]) + std::hypot(p[4] - p[2], p[5] - p[3]));
                for (int i = 1; i <= n; ++i) {
                    const float t = i / (float)n, u = 1 - t, a0 = u * u * u, a1 = 3 * u * u * t, a2 = 3 * u * t * t, a3 = t * t * t;
                    put(a0 * x + a1 * p[0] + a2 * p[2] + a3 * p[4], a0 * y + a1 * p[1] + a2 * p[3] + a3 * p[5]);
                }
                x = p[4], y = p[5];
                break;
            }
            case 'A': case 'a': {
                float rx = std::fabs(num()), ry = std::fabs(num());
                num();  // x-axis-rotation: not used by any of the design's paths
                const bool large = flag(), sweep = flag();
                const float ex = bx + num(), ey = by + num();
                const float dx = (x - ex) / 2, dy = (y - ey) / 2;
                if (rx < 1e-4f || ry < 1e-4f || (dx == 0 && dy == 0)) {
                    put(x = ex, y = ey);
                    break;
                }
                const float l = dx * dx / (rx * rx) + dy * dy / (ry * ry);
                if (l > 1) rx *= std::sqrt(l), ry *= std::sqrt(l);
                const float q = rx * rx * dy * dy + ry * ry * dx * dx;
                float f = std::sqrt(std::max(0.0f, (rx * rx * ry * ry - q) / q));
                if (large == sweep) f = -f;
                const float cx0 = f * rx * dy / ry, cy0 = -f * ry * dx / rx, cx = cx0 + (x + ex) / 2, cy = cy0 + (y + ey) / 2;
                const float a0 = std::atan2((dy - cy0) / ry, (dx - cx0) / rx);
                float da = std::atan2((-dy - cy0) / ry, (-dx - cx0) / rx) - a0;
                if (sweep && da < 0) da += 6.2831853f;
                if (!sweep && da > 0) da -= 6.2831853f;
                const int n = steps(std::fabs(da) * std::max(rx, ry) * 1.5f);
                for (int i = 1; i < n; ++i) put(cx + rx * std::cos(a0 + da * i / n), cy + ry * std::sin(a0 + da * i / n));
                put(x = ex, y = ey);
                break;
            }
            default: return;
        }
    }
}

void AddDisc(Polys& out, float cx, float cy, float r) {
    const int n = (int)Clamp(r * 4, 8, 40);
    std::vector<Pt> p(n);
    for (int i = 0; i < n; ++i) p[i] = { cx + r * std::cos(i * 6.2831853f / n), cy + r * std::sin(i * 6.2831853f / n) };
    out.push_back(std::move(p));
}

// A line of width 2r with round joins and ends, as overlapping polygons that all turn the same way.
void Outline(const std::vector<Pt>& p, bool closed, float r, Polys& out) {
    const size_t n = p.size();
    for (size_t i = 0; i < n; ++i) {
        AddDisc(out, p[i].x, p[i].y, r);
        if (i + 1 == n && !closed) break;
        const Pt &a = p[i], &b = p[(i + 1) % n];
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
        if (len < 1e-4f) continue;
        const float nx = -dy / len * r, ny = dx / len * r;
        out.push_back({ { a.x - nx, a.y - ny }, { b.x - nx, b.y - ny }, { b.x + nx, b.y + ny }, { a.x + nx, a.y + ny } });
    }
}

// Coverage of `polys` (non-zero winding) in the box (x0, y0, w, h): 4 lines a pixel, exact across.
void Raster(const Polys& polys, int x0, int y0, int w, int h, std::vector<unsigned char>& out) {
    constexpr int kSub = 4;
    struct Edge { float x, y0, y1, slope; int dir; };
    static std::vector<Edge> edges;
    static std::vector<std::pair<float, int>> hits;
    static std::vector<float> row;
    edges.clear();
    for (const auto& p : polys)
        for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
            Pt a = p[j], b = p[i];
            if (a.y == b.y) continue;
            const int dir = a.y < b.y ? 1 : -1;
            if (dir < 0) std::swap(a, b);
            edges.push_back({ a.x, a.y, b.y, (b.x - a.x) / (b.y - a.y), dir });
        }
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });
    out.assign((size_t)w * h, 0);
    row.resize(w);
    for (int y = 0; y < h; ++y) {
        std::fill(row.begin(), row.end(), 0.0f);
        bool any = false;
        for (int s = 0; s < kSub; ++s) {
            const float sy = y0 + y + (s + 0.5f) / kSub;
            hits.clear();
            for (const Edge& e : edges) {
                if (e.y0 > sy) break;
                if (e.y1 > sy) hits.push_back({ e.x + (sy - e.y0) * e.slope - x0, e.dir });
            }
            if (hits.size() < 2) continue;
            std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            int wind = 0;
            for (size_t i = 0; i + 1 < hits.size(); ++i) {
                wind += hits[i].second;
                if (!wind) continue;
                const float l = Clamp(hits[i].first, 0, (float)w), r = Clamp(hits[i + 1].first, 0, (float)w);
                if (r <= l) continue;
                any = true;
                const int a = (int)l, b = std::min(w - 1, (int)r);
                if (a == b) row[a] += r - l;
                else {
                    row[a] += a + 1 - l;
                    for (int x = a + 1; x < b; ++x) row[x] += 1;
                    row[b] += r - b;
                }
            }
        }
        if (any)
            for (int x = 0; x < w; ++x) out[(size_t)y * w + x] = (unsigned char)(Clamp(row[x] / kSub, 0, 1) * 255 + 0.5f);
    }
}

// ---- fonts and text ----

struct FontKey {
    int px, weight;
    bool display;
    HFONT font;
};
std::vector<FontKey> g_fonts;
HDC g_textDc;
HBITMAP g_textBmp;
HGDIOBJ g_textOld;
std::uint32_t* g_textPx;
int g_textW, g_textH;

// GDI knows the half-bold cut only as a family of its own.
const wchar_t* FaceName(bool display, bool semi) {
    static const wchar_t* found[4] = {};
    const int at = display * 2 + semi;
    if (!found[at]) {
        static const wchar_t* const want[] = { L"Segoe UI Variable Text", L"Segoe UI Variable Text Semibold", L"Segoe UI Variable Display",
                                               L"Segoe UI Variable Display Semib" };  // as cut by GDI
        HDC dc = CreateCompatibleDC(nullptr);
        HFONT f = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, want[at]);
        HGDIOBJ old = SelectObject(dc, f);
        wchar_t got[LF_FACESIZE] = {};
        GetTextFaceW(dc, LF_FACESIZE, got);
        SelectObject(dc, old);
        DeleteObject(f);
        DeleteDC(dc);
        found[at] = _wcsicmp(got, want[at]) ? (semi ? L"Segoe UI Semibold" : L"Segoe UI") : want[at];
    }
    return found[at];
}

HFONT Font(int px, int weight, bool display) {
    for (const FontKey& f : g_fonts)
        if (f.px == px && f.weight == weight && f.display == display) return f.font;
    const bool semi = weight == 600;
    HFONT f = CreateFontW(-px, 0, 0, 0, semi ? FW_NORMAL : weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                          FaceName(display, semi));
    g_fonts.push_back({ px, weight, display, f });
    return f;
}

HDC TextDc(int w, int h) {
    if (!g_textDc) {
        g_textDc = CreateCompatibleDC(nullptr);
        SetBkMode(g_textDc, TRANSPARENT);
        SetTextColor(g_textDc, RGB(255, 255, 255));
        SetGraphicsMode(g_textDc, GM_ADVANCED);
    }
    if (w > g_textW || h > g_textH) {
        w = (std::max(w, g_textW) + 63) & ~63, h = (std::max(h, g_textH) + 15) & ~15;
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
        void* bits = nullptr;
        HBITMAP b = CreateDIBSection(g_textDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!b) return g_textDc;
        HGDIOBJ old = SelectObject(g_textDc, b);
        if (g_textBmp) DeleteObject(g_textBmp);
        else g_textOld = old;
        g_textBmp = b, g_textPx = static_cast<std::uint32_t*>(bits), g_textW = w, g_textH = h;
    }
    return g_textDc;
}

bool IsDisplay(Face f, float size) { return f == Display || (f == Auto && size >= 17); }

// Icons are asked for again and again at a few sizes: their coverage is kept.
struct IconMask {
    const char* path;
    int size, stroke;
    std::vector<unsigned char> mask;
};
std::vector<std::unique_ptr<IconMask>> g_icons;

}  // namespace

namespace {
// GDI rounds every letter to whole pixels, which spaces small text badly. So text is drawn four times as wide (the
// height keeps its hinting, so it stays sharp) and squeezed back.
constexpr int kWide = 4;
struct Ink {
    int w = 0, h = 0, pad = 0, ascent = 0;  // real px; the text starts `pad` from the left
    float width = 0;
    std::vector<unsigned char> a;
};
void Widen(HDC dc, bool on) {
    const XFORM m{ on ? (FLOAT)kWide : 1.0f, 0, 0, 1, 0, 0 };
    SetWorldTransform(dc, &m);
}
Ink DrawInk(const std::wstring& s, int fpx, int weight, bool display, int border, float tracking) {
    Ink o;
    HFONT font = Font(fpx, weight, display);
    o.width = TextWidth(s, (float)fpx, weight, display ? Display : Body) + tracking * s.size();
    o.pad = border + fpx / 4 + 1;
    o.w = (int)std::ceil(o.width) + 2 * o.pad;
    HDC dc = TextDc(o.w * kWide, fpx * 2 + 2 * border + 8);
    SelectObject(dc, font);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    o.h = std::min<int>(g_textH, tm.tmHeight + 2 * border);
    o.ascent = border + tm.tmAscent;
    const int span = std::min(g_textW, o.w * kWide);
    GdiFlush();
    for (int y = 0; y < o.h; ++y) std::memset(g_textPx + (size_t)y * g_textW, 0, (size_t)span * 4);
    Widen(dc, true);
    if (tracking == 0) TextOutW(dc, o.pad, border, s.c_str(), (int)s.size());
    else {
        Widen(dc, false);
        for (size_t i = 0; i < s.size(); ++i) {
            const float x = o.pad + (i ? TextWidth(s.substr(0, i), (float)fpx, weight, display ? Display : Body) : 0) + tracking * i;
            SelectObject(dc, font);
            const XFORM m{ (FLOAT)kWide, 0, 0, 1, x * kWide, 0 };
            SetWorldTransform(dc, &m);
            TextOutW(dc, 0, border, &s[i], 1);
        }
    }
    Widen(dc, false);
    GdiFlush();
    o.a.assign((size_t)o.w * o.h, 0);
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w && (x + 1) * kWide <= span; ++x) {
            const std::uint32_t* p = g_textPx + (size_t)y * g_textW + (size_t)x * kWide;
            unsigned v = 0;
            for (int i = 0; i < kWide; ++i) v += (p[i] >> 8) & 255;
            o.a[(size_t)y * o.w + x] = (unsigned char)(v / kWide);
        }
    return o;
}
}  // namespace

float TextWidth(const std::wstring& s, float px, int weight, Face face) {
    const int size = std::max(1, (int)(px + 0.5f)), big = size < 40 ? 8 : 2;  // measured large: no rounding
    HDC dc = TextDc(1, 1);
    SelectObject(dc, Font(size * big, weight, IsDisplay(face, px)));
    SIZE z{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z);
    float w = z.cx / (float)big;
    // Chinese, Japanese and Korean letters come from another font, which Windows draws wider at small sizes.
    if (std::any_of(s.begin(), s.end(), [](wchar_t ch) { return ch >= 0x2E80; })) {
        SelectObject(dc, Font(size, weight, IsDisplay(face, px)));
        GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z);
        w = std::max(w, (float)z.cx);
    }
    return w;
}

void Trim() {
    if (g_textDc) {
        SelectObject(g_textDc, GetStockObject(SYSTEM_FONT));
        if (g_textBmp) SelectObject(g_textDc, g_textOld), DeleteObject(g_textBmp);
        DeleteDC(g_textDc);
        g_textDc = nullptr, g_textBmp = nullptr, g_textPx = nullptr, g_textW = g_textH = 0;
    }
    for (FontKey& f : g_fonts) DeleteObject(f.font);
    g_fonts.clear();
    g_icons.clear();
}

// ---- the canvas ----

Canvas::Canvas(int width, int height, float scale) : w(std::max(1, width)), h(std::max(1, height)), k(scale) {
    if (g_fonts.size() > 64) Trim();  // many scales in one session
    BITMAPINFO bi{};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
    dc = CreateCompatibleDC(nullptr);
    bmp_ = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&px), nullptr, 0);
    old_ = SelectObject(dc, bmp_);
    clip_ = { 0, 0, px ? w : 0, px ? h : 0 };
}

Canvas::~Canvas() {
    SelectObject(dc, old_);
    if (bmp_) DeleteObject(bmp_);
    DeleteDC(dc);
}

void Canvas::Clear(Col c) {
    if (!px) return;
    const std::uint32_t a = c >> 24;
    const std::uint32_t v = (a << 24) | (((c >> 16) & 255) * a / 255 << 16) | (((c >> 8) & 255) * a / 255 << 8) | ((c & 255) * a / 255);
    std::fill(px, px + (size_t)w * h, v);
}

void Canvas::Clip(float x, float y, float cw, float ch) {
    if (mirror > 0) x = mirror - x - cw;
    clip_ = { std::max(0, P(x)), std::max(0, P(y)), std::min(w, P(x + cw)), std::min(h, P(y + ch)) };
    if (!px) clip_ = {};
}
void Canvas::Unclip() { clip_ = { 0, 0, px ? w : 0, px ? h : 0 }; }

namespace {
inline void Over(std::uint32_t& d, Col c, std::uint32_t a) {  // a: 0..255, the colour's alpha already in it
    if (a >= 255) {
        d = c | 0xFF000000u;
        return;
    }
    const std::uint32_t q = 255 - a;
    auto ch = [&](int s) { return ((((c >> s) & 255) * a + ((d >> s) & 255) * q + 127) / 255) << s; };
    d = ch(0) | ch(8) | ch(16) | (((255 * a + (d >> 24) * q + 127) / 255) << 24);
}
}  // namespace

void Canvas::Put(int x, int y, Col c) {
    if (x >= clip_.left && x < clip_.right && y >= clip_.top && y < clip_.bottom) Over(px[(size_t)y * w + x], c, c >> 24);
}

void Canvas::FillPx(int x, int y, int cw, int ch, Col c) {
    const int x0 = std::max<int>(x, clip_.left), x1 = std::min<int>(x + cw, clip_.right), y0 = std::max<int>(y, clip_.top),
              y1 = std::min<int>(y + ch, clip_.bottom);
    for (int yy = y0; yy < y1; ++yy)
        for (int xx = x0; xx < x1; ++xx) Over(px[(size_t)yy * w + xx], c, c >> 24);
}

void Canvas::Cover(int x, int y, int cw, int ch, const std::vector<unsigned char>& mask, Col c) {
    const std::uint32_t a = c >> 24;
    for (int yy = std::max<int>(0, clip_.top - y); yy < ch && y + yy < clip_.bottom; ++yy)
        for (int xx = std::max<int>(0, clip_.left - x); xx < cw && x + xx < clip_.right; ++xx)
            if (const std::uint32_t m = mask[(size_t)yy * cw + xx]) Over(px[(size_t)(y + yy) * w + x + xx], c, m * a / 255);
}

void Canvas::Box(float x, float y, float bw, float bh, float r, Col c) {
    if (!(c >> 24) || bw <= 0 || bh <= 0) return;
    if (mirror > 0) x = mirror - x - bw;
    // whole pixels, as a browser places boxes; never thinner than one
    const int l = P(x), t = P(y), rr = std::max(l + 1, P(x + bw)), b = std::max(t + 1, P(y + bh));
    const float rad = std::min(r * k, std::min(rr - l, b - t) / 2.0f);
    const std::uint32_t a = c >> 24;
    for (int yy = std::max<int>(t, clip_.top); yy < std::min<int>(b, clip_.bottom); ++yy) {
        const float dy = std::max(0.0f, std::max(t + rad - yy - 0.5f, yy + 0.5f - (b - rad)));
        std::uint32_t* row = px + (size_t)yy * w;
        for (int xx = std::max<int>(l, clip_.left); xx < std::min<int>(rr, clip_.right); ++xx) {
            const float dx = std::max(0.0f, std::max(l + rad - xx - 0.5f, xx + 0.5f - (rr - rad)));
            if (dx <= 0 || dy <= 0) {
                Over(row[xx], c, a);
                continue;
            }
            const float cov = rad - std::sqrt(dx * dx + dy * dy) + 0.5f;
            if (cov > 0) Over(row[xx], c, cov >= 1 ? a : (std::uint32_t)(a * cov));
        }
    }
}

namespace {
// Distance outside (+) or inside (-) a rounded box.
float Dist(float x, float y, float l, float t, float r, float b, float rad) {
    const float cx = (l + r) / 2, cy = (t + b) / 2, qx = std::fabs(x - cx) - (r - l) / 2 + rad, qy = std::fabs(y - cy) - (b - t) / 2 + rad;
    const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - rad;
}
}  // namespace

void Canvas::Ring(float x, float y, float bw, float bh, float r, float t, Col c) {
    if (mirror > 0) x = mirror - x - bw;
    const int l = P(x), tp = P(y), rr = P(x + bw), b = P(y + bh);
    const float th = std::max(1.0f, (float)P(t)), rad = std::min(r * k, std::min(rr - l, b - tp) / 2.0f);
    for (int yy = std::max<int>(tp, clip_.top); yy < std::min<int>(b, clip_.bottom); ++yy)
        for (int xx = std::max<int>(l, clip_.left); xx < std::min<int>(rr, clip_.right); ++xx) {
            const float d = Dist(xx + 0.5f, yy + 0.5f, (float)l, (float)tp, (float)rr, (float)b, rad);
            const float cov = Clamp(0.5f - d, 0, 1) - Clamp(0.5f - d - th, 0, 1);
            if (cov > 0) Over(px[(size_t)yy * w + xx], c, (std::uint32_t)((c >> 24) * cov));
        }
}

void Canvas::Dash(float x, float y, float bw, float bh, float r, float t, float on, float off, Col c) {
    if (mirror > 0) x = mirror - x - bw;
    x += t / 2, y += t / 2, bw -= t, bh -= t;
    r = std::min(r, std::min(bw, bh) / 2);
    std::vector<Pt> p;  // around the box, a point every design px or so
    auto corner = [&](float cx, float cy, float from) {
        for (int i = 0; i <= 8; ++i) p.push_back({ cx + r * std::cos((from + i * 11.25f) * 0.01745329f), cy + r * std::sin((from + i * 11.25f) * 0.01745329f) });
    };
    corner(x + bw - r, y + r, -90), corner(x + bw - r, y + bh - r, 0), corner(x + r, y + bh - r, 90), corner(x + r, y + r, 180);
    p.push_back(p.front());
    const float save = mirror;
    mirror = 0;
    float at = 0;
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        const float len = std::hypot(p[i + 1].x - p[i].x, p[i + 1].y - p[i].y);
        for (float d = 0; d < len;) {
            const float phase = std::fmod(at, on + off), left = (phase < on ? on : on + off) - phase, step = std::min(std::max(left, 0.05f), len - d);
            if (phase < on) {
                auto q = [&](float v) { return Pt{ p[i].x + (p[i + 1].x - p[i].x) * v / len, p[i].y + (p[i + 1].y - p[i].y) * v / len }; };
                Polyline({ q(d), q(d + step) }, t, c);
            }
            d += step, at += step;
        }
    }
    mirror = save;
}

void Canvas::Shadow(float x, float y, float bw, float bh, float r, float blur, float dy, Col c) {
    if (mirror > 0) x = mirror - x - bw;
    const float l = x * k, t = (y + dy) * k, rr = (x + bw) * k, b = (y + bh + dy) * k, s = std::max(1.0f, blur * k), rad = r * k;
    for (int yy = std::max<int>((int)(t - s), clip_.top); yy < std::min<int>((int)(b + s) + 1, clip_.bottom); ++yy)
        for (int xx = std::max<int>((int)(l - s), clip_.left); xx < std::min<int>((int)(rr + s) + 1, clip_.right); ++xx) {
            const float u = Clamp(0.5f - Dist(xx + 0.5f, yy + 0.5f, l, t, rr, b, rad) / (2 * s), 0, 1), cov = u * u * (3 - 2 * u);
            if (cov > 0.004f) Over(px[(size_t)yy * w + xx], c, (std::uint32_t)((c >> 24) * cov));
        }
}

void Canvas::Card(float x, float y, float bw, float bh, float r, const Tok& t, Col fill, bool floating) {
    const float one = 1 / k;
    if (!t.flat) {
        if (floating) Shadow(x, y, bw, bh, r, 24, 12, t.dark ? XA(0, 0.5f) : XA(0, 0.13f));
        else if (!t.dark) Shadow(x, y, bw, bh, r, 5, 1.5f, XA(0, 0.05f));
        Box(x - one, y - one, bw + 2 * one, bh + 2 * one, r + one, XA(0, t.dark ? 0.5f : 0.06f));
    }
    Box(x, y, bw, bh, r, fill);
    if (!t.flat && t.dark) {  // light along the top edge
        const float half = std::min(r, bh / 2);
        const RECT was = clip_;
        clip_.bottom = std::min<LONG>(clip_.bottom, P(y + half));
        const float m = mirror, X0 = m > 0 ? m - x - bw : x;
        const int l = P(X0), tp = P(y), rr = P(X0 + bw), b = P(y + bh);
        for (int yy = std::max<int>(tp, clip_.top); yy < clip_.bottom; ++yy)
            for (int xx = std::max<int>(l, clip_.left); xx < std::min<int>(rr, clip_.right); ++xx) {
                const float in = Clamp(0.5f - Dist(xx + 0.5f, yy + 0.5f, (float)l, (float)tp, (float)rr, (float)b, r * k), 0, 1),
                            low = Clamp(0.5f - Dist(xx + 0.5f, yy - 0.5f, (float)l, (float)tp, (float)rr, (float)b, r * k), 0, 1);
                if (in > low) Over(px[(size_t)yy * w + xx], 0xFFFFFFFFu, (std::uint32_t)(255 * 0.06f * (in - low)));
            }
        clip_ = was;
    }
}

void Canvas::Shape(const Polys& polys, Col c) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const auto& p : polys)
        for (const Pt& q : p) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
    const int l = std::max<int>(clip_.left, (int)std::floor(x0)), t = std::max<int>(clip_.top, (int)std::floor(y0)),
              r = std::min<int>(clip_.right, (int)std::ceil(x1) + 1), b = std::min<int>(clip_.bottom, (int)std::ceil(y1) + 1);
    if (r <= l || b <= t) return;
    static std::vector<unsigned char> mask;
    Raster(polys, l, t, r - l, b - t, mask);
    Cover(l, t, r - l, b - t, mask, c);
}

void Canvas::Disc(float cx, float cy, float r, Col c) {
    if (mirror > 0) cx = mirror - cx;
    Polys p;
    AddDisc(p, cx * k, cy * k, r * k);
    Shape(p, c);
}

void Canvas::Arc(float cx, float cy, float r, float t, float part, Col c, float from) {
    if (part <= 0) return;
    part = std::min(part, 1.0f);
    const int n = std::max(3, (int)(part * r * k * 2.5f));
    std::vector<Pt> p(n + 1);
    for (int i = 0; i <= n; ++i) {
        const float a = (from + part * i / n) * 6.2831853f;
        p[i] = { cx + r * std::sin(a), cy - r * std::cos(a) };
    }
    const float save = mirror;  // a gauge fills clockwise in every language
    if (mirror > 0)
        for (Pt& q : p) q.x += mirror - 2 * cx;
    mirror = 0;
    Polyline(p, t, c);
    mirror = save;
}

void Canvas::Line(float x0, float y0, float x1, float y1, float t, Col c) { Polyline({ { x0, y0 }, { x1, y1 } }, t, c); }

void Canvas::Polyline(const std::vector<Pt>& p, float t, Col c) {
    if (p.empty()) return;
    std::vector<Pt> q = p;
    for (Pt& v : q) v = { (mirror > 0 ? mirror - v.x : v.x) * k, v.y * k };
    Polys out;
    Outline(q, false, t * k / 2, out);
    Shape(out, c);
}

void Canvas::Poly(const std::vector<Pt>& p, Col c) {
    Polys out{ p };
    for (Pt& v : out[0]) v = { (mirror > 0 ? mirror - v.x : v.x) * k, v.y * k };
    Shape(out, c);
}

void Canvas::Path(const char* d, const Xf& m, Col c, float stroke) {
    Polys polys, out;
    std::vector<bool> closed;
    const Xf at = m.Then(Xf::Scale(k, k));
    Flatten(d, at, polys, closed);
    if (stroke <= 0) {
        Shape(polys, c);
        return;
    }
    const float r = stroke / 2 * std::sqrt(std::fabs(at.a * at.d - at.b * at.c));
    for (size_t i = 0; i < polys.size(); ++i) Outline(polys[i], closed[i], r, out);
    Shape(out, c);
}

namespace {
bool g_windowsIcons;
struct Symbol { const char* name; wchar_t glyph; };
const Symbol* SymbolOf(const char* name) {
    static const Symbol all[] = { { "mouse", 0xE962 }, { "keyboard", 0xE765 }, { "headset", 0xE7F6 }, { "buds", 0xE7F6 }, { "gamepad", 0xE7FC },
                                  { "phone", 0xE8EA }, { "speaker", 0xE7F5 }, { "mic", 0xE720 }, { "micoff", 0xEC54 }, { "bt", 0xE702 }, { "volume", 0xE767 }, { "volumeoff", 0xE74F }, { "touchpad", 0xEFA5 }, { "device", 0xE772 } };
    if (g_windowsIcons)
        for (const Symbol& s : all)
            if (!std::strcmp(s.name, name)) return &s;
    return nullptr;
}
// The symbol as an s x s mask, `grow` px fatter all round (the glow behind an icon is drawn with wide strokes).
bool SymbolMask(wchar_t glyph, int s, float grow, std::vector<unsigned char>& out) {
    HDC dc = CreateCompatibleDC(nullptr);
    bool ok = false;
    for (const wchar_t* face : { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" }) {  // Windows 11, Windows 10
        HFONT f = CreateFontW(-s, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, face);
        HGDIOBJ old = SelectObject(dc, f);
        wchar_t got[LF_FACESIZE] = {};
        GetTextFaceW(dc, LF_FACESIZE, got);
        const MAT2 same{ { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
        GLYPHMETRICS g{};
        const DWORD n = _wcsicmp(got, face) ? GDI_ERROR : GetGlyphOutlineW(dc, glyph, GGO_GRAY8_BITMAP, &g, 0, nullptr, &same);
        if (n != GDI_ERROR && n) {
            std::vector<unsigned char> bits(n);
            GetGlyphOutlineW(dc, glyph, GGO_GRAY8_BITMAP, &g, n, bits.data(), &same);
            const int w = (int)g.gmBlackBoxX, h = (int)g.gmBlackBoxY, row = (w + 3) / 4 * 4, left = (s - w) / 2, top = (s - h) / 2;
            const int r = (int)std::ceil(grow);
            out.assign((size_t)s * s, 0);
            for (int y = 0; y < s; ++y)
                for (int x = 0; x < s; ++x) {
                    int best = 0;
                    for (int j = -r; j <= r; ++j)
                        for (int i = -r; i <= r; ++i) {
                            const int gx = x + i - left, gy = y + j - top;
                            if (gx >= 0 && gy >= 0 && gx < w && gy < h && i * i + j * j <= grow * grow + 0.01f) best = std::max(best, (int)bits[(size_t)gy * row + gx]);
                        }
                    out[(size_t)y * s + x] = (unsigned char)std::min(255, best * 255 / 64);
                }
            ok = true;
        }
        SelectObject(dc, old);
        DeleteObject(f);
        if (ok) break;
    }
    DeleteDC(dc);
    return ok;
}
}  // namespace

void WindowsIcons(bool on) { g_windowsIcons = on; }

void Canvas::Icon(const char* name, float x, float y, float size, Col c, float stroke) {
    const Symbol* symbol = SymbolOf(name);
    const char* d = symbol ? symbol->name : !std::strcmp(name, "bolt") ? kBolt : IconPath(name);
    if (!d || !px) return;
    if (mirror > 0) x = mirror - x - size;
    const int s = std::max(1, P(size)), sw = d == kBolt ? 0 : (int)(stroke * 10 + 0.5f);
    IconMask* found = nullptr;
    for (const auto& i : g_icons)
        if (i->path == d && i->size == s && i->stroke == sw) found = i.get();
    if (!found) {
        if (g_icons.size() >= 96) g_icons.erase(g_icons.begin(), g_icons.begin() + 32);
        auto m = std::make_unique<IconMask>();
        m->path = d, m->size = s, m->stroke = sw;
        Polys polys, out;
        std::vector<bool> closed;
        if (symbol && SymbolMask(symbol->glyph, s, std::max(0.0f, (stroke - 3) / 2 * s / 24.0f), m->mask)) d = nullptr;
        else if (symbol) d = IconPath(name);  // no such font
        if (d) Flatten(d, Xf::Scale(s / 24.0f, s / 24.0f), polys, closed);
        if (sw)
            for (size_t i = 0; i < polys.size(); ++i) Outline(polys[i], closed[i], stroke / 2 * s / 24.0f, out);
        if (d) Raster(sw ? out : polys, 0, 0, s, s, m->mask);
        found = m.get();
        g_icons.push_back(std::move(m));
    }
    Cover(P(x), P(y), s, s, found->mask, c);
}

void Canvas::Bolt(float x, float y, float size, Col c) { Icon("bolt", x, y, size, c); }

void Canvas::Hicon(HICON icon, float x, float y, float size, float alpha) {
    if (!icon || !px) return;
    if (mirror > 0) x = mirror - x - size;
    const int s = std::max(1, P(size)), X0 = P(x), Y0 = P(y);
    Canvas tmp(s, s, 1);  // DrawIconEx leaves the destination's alpha alone: draw it apart, then blend
    if (!tmp.px) return;
    tmp.Clear(0);
    DrawIconEx(tmp.dc, 0, 0, icon, s, s, 0, nullptr, DI_NORMAL);
    GdiFlush();
    for (int yy = 0; yy < s; ++yy)
        for (int xx = 0; xx < s; ++xx) {
            const std::uint32_t v = tmp.px[(size_t)yy * s + xx], a = v >> 24;  // premultiplied by DrawIconEx over nothing
            if (!a || X0 + xx < clip_.left || X0 + xx >= clip_.right || Y0 + yy < clip_.top || Y0 + yy >= clip_.bottom) continue;
            auto un = [&](int sh) { return std::min<std::uint32_t>(255, ((v >> sh) & 255) * 255 / a) << sh; };
            Over(px[(size_t)(Y0 + yy) * w + X0 + xx], un(0) | un(8) | un(16), (std::uint32_t)(a * alpha));
        }
}

float Canvas::Width(const std::wstring& s, float size, int weight, Face face) const {
    return TextWidth(s, size * k, weight, IsDisplay(face, size) ? Display : Body) / k;
}

float Canvas::Text(const std::wstring& text, float x, float y, float bw, float bh, float size, int weight, Col c, Align al, Face face) {
    if (text.empty()) return 0;
    const int fpx = std::max(1, P(size));
    const bool display = IsDisplay(face, size);
    std::wstring s = text;
    float tw = TextWidth(s, (float)fpx, weight, display ? Display : Body);
    const float room = bw * k;
    if (bw > 0 && tw > room + 1) {
        while (s.size() > 1 && TextWidth(s + L"\x2026", (float)fpx, weight, display ? Display : Body) > room) s.pop_back();
        while (s.size() > 1 && s.back() == L' ') s.pop_back();
        s += L"\x2026";
        tw = TextWidth(s, (float)fpx, weight, display ? Display : Body);
    }
    if (mirror > 0) {
        x = mirror - x - (bw > 0 ? bw : al == Left ? tw / k : 0);
        al = al == Left ? Right : al == Right ? Left : Center;
        if (bw <= 0) al = Left;
    }
    const Ink ink = DrawInk(s, fpx, weight, display, 0, 0);
    const float left = x * k + (al == Center ? (room - tw) / 2 : al == Right ? room - tw : 0);
    Cover((int)std::floor(left + 0.5f) - ink.pad, (int)std::floor(y * k + (bh * k - ink.h) / 2 + 0.5f), ink.w, ink.h, ink.a, c);
    return tw / k;
}

float Canvas::Edged(const std::wstring& s, float x, float base, float size, int weight, Col c, Col edgeCol, float edge, Align al, float tracking) {
    if (s.empty() || !px) return 0;
    const int fpx = std::max(1, P(size)), r = edgeCol >> 24 ? std::max(1, P(edge / 2)) : 0;
    const Ink glyphs = DrawInk(s, fpx, weight, size * k >= 13, r, tracking * k);
    const int mw = glyphs.w, mh = glyphs.h, pad = glyphs.pad;
    const float tw = glyphs.width;
    const std::vector<unsigned char>& ink = glyphs.a;
    std::vector<unsigned char> wide(r ? ink.size() : 0);
    for (int dy = -r; r && dy <= r; ++dy) {  // the outline: the ink spread over a disc
        const int half = (int)std::sqrt((float)(r * r - dy * dy) + 0.5f);
        for (int yy = std::max(0, dy); yy < std::min(mh, mh + dy); ++yy)
            for (int xx = 0; xx < mw; ++xx)
                if (const unsigned char v = ink[(size_t)(yy - dy) * mw + xx])
                    for (int q = std::max(0, xx - half); q <= std::min(mw - 1, xx + half); ++q) {
                        unsigned char& o = wide[(size_t)yy * mw + q];
                        o = std::max(o, v);
                    }
    }
    if (mirror > 0) x = mirror - x, al = al == Left ? Right : al == Right ? Left : Center;
    const int X0 = (int)std::floor(x * k - (al == Center ? tw / 2.0f : al == Right ? tw : 0) + 0.5f) - pad, Y0 = P(base) - glyphs.ascent;
    if (r) Cover(X0, Y0, mw, mh, wide, edgeCol);
    Cover(X0, Y0, mw, mh, ink, c);
    return tw / k;
}

void Canvas::Stamp(const Canvas& from, float x, float y, float r, float alpha) {
    if (!px || !from.px) return;
    GdiFlush();
    const int X0 = mirror > 0 ? P(mirror - x) - from.w : P(x), Y0 = P(y);
    const float rad = std::min(r * k, std::min(from.w, from.h) / 2.0f);
    for (int yy = std::max<int>(0, clip_.top - Y0); yy < from.h && Y0 + yy < clip_.bottom; ++yy) {
        const float dy = std::max(0.0f, std::max(rad - yy - 0.5f, yy + 0.5f - (from.h - rad)));
        for (int xx = std::max<int>(0, clip_.left - X0); xx < from.w && X0 + xx < clip_.right; ++xx) {
            float cov = alpha;
            if (dy > 0) {
                const float dx = std::max(0.0f, std::max(rad - xx - 0.5f, xx + 0.5f - (from.w - rad)));
                if (dx > 0) cov *= Clamp(rad - std::sqrt(dx * dx + dy * dy) + 0.5f, 0, 1);
            }
            if (cov <= 0) continue;
            const std::uint32_t v = from.px[(size_t)yy * from.w + xx], m = (std::uint32_t)(cov * 256);
            const std::uint32_t s = (((v & 0xFF00FF) * m >> 8) & 0xFF00FF) | (((v >> 8) & 0xFF00FF) * m & 0xFF00FF00);
            std::uint32_t& d = px[(size_t)(Y0 + yy) * w + X0 + xx];
            const std::uint32_t q = 256 - (s >> 24) - ((s >> 24) >> 7);
            d = s + ((((d & 0xFF00FF) * q >> 8) & 0xFF00FF) | (((d >> 8) & 0xFF00FF) * q & 0xFF00FF00));
        }
    }
}

float Canvas::Para(const std::wstring& s, float x, float y, float bw, float size, float lh, int weight, Col c, Align al, int maxLines) {
    size_t at = 0;
    int lines = 0;
    while (at < s.size() && lines < maxLines) {
        size_t end = at, good = 0;
        const size_t nl = std::min(s.find(L'\n', at), s.size());
        if (lines + 1 == maxLines) good = nl;  // the last line takes the rest, cut with an ellipsis
        while (!good) {  // word by word; languages without spaces break anywhere
            size_t next = end;
            while (next < nl && s[next] != L' ' && s[next] < 0x2E80) ++next;
            if (next == end && next < nl) ++next;
            if (Width(s.substr(at, next - at), size, weight) > bw && end > at) good = end;
            else if (next >= nl) good = nl;
            else end = s[next] == L' ' ? next + 1 : next;
        }
        std::wstring line = s.substr(at, good - at);
        while (!line.empty() && line.back() == L' ') line.pop_back();
        if (c >> 24) Text(line, x, y + lines * lh, bw, lh, size, weight, c, al);
        ++lines;
        at = good;
        if (at < s.size() && s[at] == L'\n') ++at;
    }
    return lines * lh;
}

void Canvas::Dim(float alpha) {
    const std::uint32_t a = (std::uint32_t)(Clamp(alpha, 0, 1) * 256);
    for (size_t i = 0; i < (size_t)w * h; ++i) px[i] = (((px[i] & 0xFF00FF) * a >> 8) & 0xFF00FF) | (((px[i] >> 8) & 0xFF00FF) * a & 0xFF00FF00);
}

void Canvas::Blit(HDC to, int x, int y) const {
    GdiFlush();
    BitBlt(to, x, y, w, h, dc, 0, 0, SRCCOPY);
}

bool Canvas::Save(const wchar_t* path) const {
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{ sizeof(ih), w, -h, 1, 32, BI_RGB };
    fh.bfType = 0x4D42, fh.bfOffBits = sizeof(fh) + sizeof(ih), fh.bfSize = fh.bfOffBits + (DWORD)w * h * 4;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n;
    WriteFile(f, &fh, sizeof(fh), &n, nullptr), WriteFile(f, &ih, sizeof(ih), &n, nullptr), WriteFile(f, px, (DWORD)w * h * 4, &n, nullptr);
    CloseHandle(f);
    return true;
}

// ---- controls ----

void Notched(Canvas& c, float x, float y, float w, float h, float cell, Col col) {
    c.Box(x + cell, y, w - 2 * cell, h, 0, col);
    c.Box(x, y + cell, cell, h - 2 * cell, 0, col), c.Box(x + w - cell, y + cell, cell, h - 2 * cell, 0, col);
}

void Switch(Canvas& c, float right, float cy, float on, int style, const Tok& t) {
    const Col track = Mix(t.track, t.goodF, on);
    if (style == kClassic) {
        const float x = right - 40, y = cy - 11, knob = x + 3 + 18 * on;
        c.Box(x, y, 40, 22, 11, track);
        c.Disc(knob + 8, y + 12, 8.3f, XA(0, 0.18f));
        c.Disc(knob + 8, y + 11, 8, X(0xffffff));
        return;
    }
    const float x = right - 44, y = cy - 12;
    Notched(c, x, y, 44, 24, 4, track);
    c.Box(x + 4 + 4 * std::floor(on * 5 + 0.5f), y + 4, 16, 16, 0, X(0xffffff));
}

void Radio(Canvas& c, float x, float cy, bool on, int style, const Tok& t) {
    const Col edge = on ? t.goodF : t.track;
    if (style == kClassic) {
        c.Ring(x, cy - 9, 18, 18, 9, 2, edge);
        if (on) c.Disc(x + 9, cy, 4, t.goodF);
        return;
    }
    Notched(c, x, cy - 10, 20, 20, 4, edge);
    c.Box(x + 4, cy - 6, 12, 12, 0, t.panel);
    if (on) c.Box(x + 6, cy - 4, 8, 8, 0, t.goodF);
}

}  // namespace kui
