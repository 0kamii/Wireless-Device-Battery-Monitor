// See greeting.h. The scene is 160 x 100 square cells, 4 design px each, painted into two grids: Kris's picture lies
// between them. It steps from the window's own timer, never in a paint.
#include "greeting.h"

#include <shellapi.h>
#include <wincodec.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

#include "greeting_rules.h"
#include "i18n.h"
#include "krispy_ui.h"

namespace greeting {
namespace {

using kui::Canvas;
using kui::Col;
using kui::X;

constexpr int kW = 160, kH = 100;
constexpr float kCell = 4, kEdge = 4;  // design px
constexpr int kPicture = 101;          // kris.jpg in app.rc
constexpr UINT_PTR kTimer = 1;
constexpr double kPi = 3.14159265358979;

// ---- small helpers ----

double Clamp01(double v) { return std::max(0.0, std::min(1.0, v)); }
int Rnd(double v) { return (int)std::floor(v + 0.5); }
double Hash(double x, double y) {
    const double v = std::sin(x * 12.9898 + y * 78.233) * 43758.5453;
    return v - std::floor(v);
}
double Random() {
    static std::uint32_t s = GetTickCount() | 1;
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return s / 4294967296.0;
}
// Falls from 0 to 1 and bounces.
double Drop(double p) {
    if (p <= 0) return 0;
    if (p >= 1) return 1;
    constexpr double n = 7.5625, d = 2.75;
    if (p < 1 / d) return n * p * p;
    if (p < 2 / d) return p -= 1.5 / d, n * p * p + 0.75;
    if (p < 2.5 / d) return p -= 2.25 / d, n * p * p + 0.9375;
    return p -= 2.625 / d, n * p * p + 0.984375;
}

// A full-screen game or film, a presentation, or a locked PC: nobody wants it, or looks.
bool Quiet() {
    QUERY_USER_NOTIFICATION_STATE q{};
    return SUCCEEDED(SHQueryUserNotificationState(&q)) &&
           (q == QUNS_NOT_PRESENT || q == QUNS_BUSY || q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_PRESENTATION_MODE);
}

constexpr wchar_t kSettings[] = L"Software\\WirelessBattery";
DWORD Load(const wchar_t* name) {
    DWORD v = 0, size = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, kSettings, name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS ? v : 0;
}
void Save(const wchar_t* name, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, kSettings, name, REG_DWORD, &v, sizeof(v)); }

UINT MonitorDpi(HMONITOR mon) {
    UINT x = 96, y = 96;
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static HMODULE sh = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (sh)
        if (auto f = (Fn)(void*)GetProcAddress(sh, "GetDpiForMonitor")) f(mon, 0, &x, &y);
    return x ? x : 96;
}

// ---- the picture ----

// kris.jpg at size x size opaque pixels; empty when it cannot be read.
std::vector<DWORD> Picture(int size) {
    static const CLSID factoryId = { 0xcacaf262, 0x9370, 0x4615, { 0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a } };
    static const IID factoryIid = { 0xec5ec8a9, 0xc395, 0x4314, { 0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70 } };
    static const GUID bgra = { 0x6fddc324, 0x4e03, 0x4bfe, { 0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0f } };
    std::vector<DWORD> out;
    HMODULE me = GetModuleHandleW(nullptr);
    HRSRC r = FindResourceW(me, MAKEINTRESOURCEW(kPicture), (LPCWSTR)RT_RCDATA);
    HGLOBAL mem = r ? LoadResource(me, r) : nullptr;
    BYTE* data = mem ? (BYTE*)LockResource(mem) : nullptr;
    if (!data || size <= 0) return out;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    if (SUCCEEDED(CoCreateInstance(factoryId, nullptr, CLSCTX_INPROC_SERVER, factoryIid, (void**)&factory)) &&
        SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromMemory(data, SizeofResource(me, r))) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, bgra, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(conv, size, size, WICBitmapInterpolationModeFant))) {
        out.resize((size_t)size * size);
        if (FAILED(scaler->CopyPixels(nullptr, size * 4, (UINT)(out.size() * 4), (BYTE*)out.data()))) out.clear();
    }
    for (IUnknown* p : { (IUnknown*)scaler, (IUnknown*)conv, (IUnknown*)frame, (IUnknown*)decoder, (IUnknown*)stream, (IUnknown*)factory })
        if (p) p->Release();
    if (SUCCEEDED(init)) CoUninitialize();
    return out;
}

// ---- the scene ----

struct Ink { char ch; unsigned rgb; };
using Inks = std::vector<Ink>;

const char* Drawing(const char* id) {  // rows of cells, a letter for a colour; '.' for none, '/' after a row
    static const struct { const char* id; const char* rows; } k[] = {
        { "mouse", "..aaaaa../.waakaab./waaakaaab/waakkkaab/waakkkaab/waaakaaab/kkkkkkkkk/waaaaaaab/waaaaaaab/waaaaaaab/aaaaaaabb/.aaaaabb./..bbbbb.." },
        { "headset", "....aaaaaaa..../..aaawwwwwaaa../.aab.......baa./.ab.........ba./.a...........a./kkk.........kkk/waak.......kaab/waak.......kaab/waak.......kaab/waak.......kaab/kkk.........kkk/.b............./..bbb.........." },
        { "gamepad", "...aaa.....aaa.../..aaaaaaaaaaaaa../.aakaaaaaaaaagaa./.akkkaaaaaaagaga./aaakaaaaaaaaagaaa/aaaaaaaaaaaaaaaaa/aaaaabbbbbbbaaaaa/aaab.........baaa/aab...........baa/.b.............b." },
        { "buds", ".aaaa...aaaa./aawwa...awwaa/aawwa...awwaa/aaaaa...aaaaa/.aaaa...aaaa./...aa...aa.../...aa...aa.../...aa...aa.../...aa...aa.../...bb...bb..." },
        { "star", "...a.../...a.../aaaaaaa/.aaaaa./.aa.aa./.a...a." },
        { "hat", "...rr../..rrrr./.rrrrr./wwwwwww" },
    };
    for (const auto& d : k)
        if (!std::strcmp(d.id, id)) return d.rows;
    return nullptr;
}

const char* Big(char c) {  // the greeting's letters, 9 high
    switch (c) {
        case 'M': return "aa...aa/aaa.aaa/aaaaaaa/aa.a.aa/aa.a.aa/aa...aa/aa...aa/aa...aa/aa...aa";
        case 'E': return "aaaaaa/aaaaaa/aa..../aa..../aaaaa./aa..../aa..../aaaaaa/aaaaaa";
        case 'R': return "aaaaa./aaaaaa/aa..aa/aa..aa/aaaaa./aaaa../aa.aa./aa..aa/aa..aa";
        case 'Y': return "aa..aa/aa..aa/aa..aa/aa..aa/.aaaa./..aa../..aa../..aa../..aa..";
        case 'K': return "aa..aa/aa..aa/aa.aa./aaaa../aaa.../aaaa../aa.aa./aa..aa/aa..aa";
        case 'I': return "aaaa/.aa./.aa./.aa./.aa./.aa./.aa./.aa./aaaa";
        case 'S': return ".aaaa./aaaaaa/aa..../aaa.../.aaaa./...aaa/....aa/aaaaaa/.aaaa.";
        default: return ".aaaa./aaaaaa/aa..aa/aa..aa/aaaaaa/aaaaaa/aa..aa/aa..aa/aa..aa";  // A
    }
}
const char* Small(char c) {  // 3 x 5
    static const struct { char c; const char* bits; } k[] = {
        { '0', "111101101101111" }, { '1', "010110010010111" }, { '2', "111001111100111" }, { '3', "111001111001111" }, { '4', "101101111001001" },
        { '5', "111100111001111" }, { '6', "111100111101111" }, { '7', "111001010010010" }, { '8', "111101111101111" }, { '9', "111101111001111" },
        { '%', "101001010100101" }, { 'A', "010101111101101" }, { 'B', "110101110101110" }, { 'D', "110101101101110" }, { 'E', "111100110100111" },
        { 'F', "111100110100100" }, { 'H', "101101111101101" }, { 'I', "111010010010111" }, { 'K', "101101110101101" }, { 'M', "101111111101101" },
        { 'N', "110101101101101" }, { 'O', "010101101101010" }, { 'R', "110101110101101" }, { 'S', "011100010001110" }, { 'T', "111010010010010" },
        { 'U', "101101101101111" }, { 'Y', "101101010010010" } };
    for (const auto& l : k)
        if (l.c == c) return l.bits;
    return nullptr;
}

constexpr char kFrom[] = "FROM BATTERY HUB AND KRIS";
constexpr int kFromLen = (int)sizeof(kFrom) - 1;
constexpr int kTextY = 19, kFromY = 34;
constexpr int kBatX = 52, kBatY = 55, kBatW = 52, kBatH = 28;
constexpr double kFullAt = 3.6, kFromAt = 3.9, kKrisAt = 4.9;

struct Device { const char* id; int x, w, h; double at; int hat; Inks ink; };
const std::vector<Device>& Devices() {
    static const std::vector<Device> d = {
        { "headset", 6, 15, 11, 1.9, 0, { { 'a', 0x3fb562 }, { 'b', 0x2a8a48 }, { 'k', 0x123a1e }, { 'w', 0xc6f5d2 } } },
        { "gamepad", 27, 17, 10, 2.2, 0, { { 'a', 0xf6b545 }, { 'b', 0xd98f26 }, { 'k', 0x5a2413 }, { 'g', 0xe23b3b } } },
        { "mouse", 111, 9, 13, 2.5, 0, { { 'a', 0x8fd0ee }, { 'b', 0x5fadd6 }, { 'k', 0x2b3350 }, { 'w', 0xffffff } } },
        { "buds", 123, 13, 10, 2.8, -4, { { 'a', 0xe8909a }, { 'b', 0xa84a58 }, { 'w', 0xffffff } } } };
    return d;
}

struct Scene {
    struct Flake { double x, y, z, v, p; };
    struct Bit { double x, y, vx, vy, life; Col c; };
    struct Letter { char ch; int x, w; bool first; };
    struct Top { int x, y, most; double at; int letter; bool edgeL, edgeR; int snow; };  // where snow settles; letter -1: the battery

    std::vector<Col> back = std::vector<Col>(kW * kH), front = std::vector<Col>(kW * kH);
    std::vector<Col>* on = &back;
    std::vector<Flake> flakes;
    std::vector<Bit> bits;
    std::vector<Letter> letters;
    std::vector<Top> tops;
    double drift[kW] = {};
    double t = 0, shakenAt = -9, mx = -99, my = -99;
    bool boomed = false;
    int krisX = 0, krisY = 0;  // his ornament's top middle; krisY < -17: not there yet

    Scene() {
        int x = 0;
        for (const char* p = "MERRY KRISMAS"; *p; ++p) {
            if (*p == ' ') { x += 5; continue; }
            const int w = (int)std::strcspn(Big(*p), "/");
            letters.push_back({ *p, x, w, letters.size() < 5 });
            x += w + 2;
        }
        const int off = Rnd((kW - x + 2) / 2.0);
        for (size_t n = 0; n < letters.size(); ++n) {
            Letter& l = letters[n];
            l.x += off;
            const char* rows = Big(l.ch);
            for (int i = 0; i < l.w; ++i)
                for (int j = 0; j < 2; ++j)
                    if (rows[j * (l.w + 1) + i] == 'a') {
                        tops.push_back({ l.x + i, kTextY + j, j ? 1 : 2, 1.3 + n * 0.07, (int)n, false, false, 0 });
                        break;
                    }
        }
        for (int i = 1; i < kBatW - 1; ++i) tops.push_back({ kBatX + i, kBatY, 2, 1.3, -1, i == 1, i == kBatW - 2, 0 });
        for (int i = 0; i < 110; ++i) flakes.push_back(Fresh(Random() * kH - kH * 0.2));
        static const unsigned colours[] = { 0xe23b3b, 0xf6c945, 0x2fa84f, 0xffffff };
        for (int i = 0; i < 46; ++i) {
            const double a = Random() * 2 * kPi, v = 20 + Random() * 50;
            bits.push_back({ 80, 60, std::cos(a) * v, std::sin(a) * v - 30, 1.3, X(colours[i % 4]) });
        }
    }

    static Flake Fresh(double y = -1) {
        const double z = Random();
        return { Random() * kW, y, z, 7 + z * 13, Random() * 2 * kPi };
    }
    static int Ground(int x) { return 86 + Rnd(std::sin(x * 0.05) * 1.4 + std::sin(x * 0.13 + 1)); }

    void Step(double dt) {
        t += dt;
        for (Flake& f : flakes) {
            const double was = f.y, dx = f.x - mx, dy = f.y - my, d = dx * dx + dy * dy;
            f.y += f.v * dt;
            f.x += std::sin(t * 1.3 + f.p) * 4 * dt - 2.2 * dt;
            if (d < 90 && d > 0.1) f.x += dx / d * 50 * dt, f.y += dy / d * 30 * dt;  // out of the mouse's way
            if (f.x < 0) f.x += kW;
            if (f.x >= kW) f.x -= kW;
            const int c = std::max(0, std::min(kW - 1, (int)f.x));
            bool landed = false;
            if (f.z > 0.4 && t - shakenAt > 1)
                for (size_t i = 0; i < tops.size() && !landed; ++i) {
                    Top& s = tops[i];
                    const int y = s.y - s.snow;
                    if (s.x != c || t <= s.at || was >= y || f.y < y || s.snow >= s.most) continue;
                    if (s.letter < 0 && s.snow > std::min(s.edgeL ? 9 : tops[i - 1].snow, s.edgeR ? 9 : tops[i + 1].snow)) continue;  // no spikes
                    if (Random() < 0.75) ++s.snow, landed = true;
                }
            if (f.y >= Ground(c) - drift[c] + 1) {
                landed = true;
                int m = c;
                for (int n : { c - 1, c + 1 })
                    if (n >= 0 && n < kW && drift[n] < drift[m]) m = n;
                drift[m] = std::min(3.0, drift[m] + 0.25);
            }
            if (landed) f = Fresh();
        }
        for (Bit& b : bits) b.x += b.vx * dt, b.y += b.vy * dt, b.vy += 70 * dt, b.life -= dt;
        bits.erase(std::remove_if(bits.begin(), bits.end(), [](const Bit& b) { return b.life <= 0 || b.y >= 86; }), bits.end());
        if (!boomed && t >= kFullAt) {
            boomed = true;
            for (int i = 0; i < 34; ++i) {
                const double a = -kPi * Random(), v = 25 + Random() * 40;
                bits.push_back({ 78, 56, std::cos(a) * v, std::sin(a) * v - 12, 1.1, i % 3 ? X(0xf6c945) : X(0xffffff) });
            }
        }
    }

    void Shake() {
        shakenAt = t;
        for (Top& s : tops)
            for (; s.snow > 0; --s.snow) bits.push_back({ (double)s.x, (double)s.y - s.snow + 1, (Random() - 0.5) * 24, -14 - Random() * 16, 1.6, X(0xffffff) });
    }

    // ---- painting the grids ----

    void R(double x, double y, int w, int h, Col c) {
        const int x0 = Rnd(x), y0 = Rnd(y);
        for (int j = std::max(0, y0); j < std::min(kH, y0 + h); ++j)
            for (int i = std::max(0, x0); i < std::min(kW, x0 + w); ++i) (*on)[(size_t)j * kW + i] = c;
    }
    // `most`: only this many rows of it.
    void Sprite(const char* rows, const Inks& ink, double x, double y, int most = 99) {
        for (int i = 0, j = 0; rows && *rows && j < most; ++rows) {
            if (*rows == '/') { ++j, i = 0; continue; }
            if (*rows != '.')
                for (const Ink& k : ink)
                    if (k.ch == *rows) R(x + i, y + j, 1, 1, X(k.rgb));
            ++i;
        }
    }
    void Glyph(char ch, int x, int y, int size, Col c) {
        const char* b = Small(ch);
        for (int i = 0; b && i < 15; ++i)
            if (b[i] == '1') R(x + i % 3 * size, y + i / 3 * size, size, size, c);
    }
    void Pine(double x, int y, int h, Col c) {
        for (int j = 0; j < h; ++j) {
            const int w = (int)(j % 5 * 0.8 + j * 0.32);
            R(x - w, y - h + j, w * 2 + 1, 1, c);
        }
    }

    void Paint() {
        static const Inks hat = { { 'r', 0xe23b3b }, { 'w', 0xffffff } };
        static const unsigned bulbs[] = { 0xe23b3b, 0xf6c945, 0x3fb562, 0x8fd0ee };
        std::fill(front.begin(), front.end(), 0);
        on = &back;
        R(0, 0, kW, kH, X(0x12283a));
        for (int i = 0; i < 42; ++i)
            R((int)(Hash(i, 1) * kW), (int)(Hash(i, 2) * 52), 1, 1, Hash(i, std::floor(t * 1.5 + Hash(i, 3) * 9)) > 0.8 ? X(0xf0f8ff) : X(0x3b6480));
        for (int i = 0; i < 15; ++i) Pine(i * 12 + 4 * Hash(i, 7), 82, 15 + (int)(Hash(i, 8) * 12), X(0x193a47));
        R(0, 80, kW, 20, X(0x193a47));
        for (int i = 0; i < 12; ++i) Pine(i * 15 + 6 * Hash(i, 17) - 3, 88, 13 + (int)(Hash(i, 18) * 9), X(0x1b4a3c));
        for (const Flake& f : flakes)
            if (f.z <= 0.4) R(f.x, f.y, 1, 1, X(0x6f9db8));
        // the string lights come on one by one
        const auto wire = [](int x) { return Rnd(std::sin(x % 32 / 32.0 * kPi) * 4); };
        for (int x = 0; x < kW; ++x) R(x, 2 + wire(x), 1, 1, X(0x0b1a24));
        for (int i = 0; i < 20; ++i) {
            const int x = 4 + i * 8, y = 3 + wire(x);
            const bool lit = t > 0.3 + i * 0.05 && ((int)(t * 1.6) + i) % 4 != 0;
            R(x, y, 2, 3, lit ? X(bulbs[i % 4]) : X(0x2b4656));
            if (lit) R(x, y, 1, 1, X(0xfff8ef));
        }
        for (int x = 0; x < kW; ++x) {
            const int y = Ground(x) - (int)drift[x];
            R(x, y, 1, kH - y, X(0xe9f1f6)), R(x, y + 5, 1, kH - y, X(0xc3d8e4));
        }
        PaintTree(bulbs);
        PaintBattery(hat);
        for (size_t n = 0; n < Devices().size(); ++n) {
            const Device& d = Devices()[n];
            const double p = Clamp01((t - d.at) / 0.75), ph = std::fmod(t + n * 1.7, 6.8);
            if (p <= 0) continue;
            const double hop = t > 5 && ph < 0.45 ? std::sin(ph / 0.45 * kPi) * 5 : 0;
            const int y = Rnd(-24 + (Ground(d.x + d.w / 2) + 2 - d.h + 24) * Drop(p) - hop);
            Sprite(Drawing(d.id), d.ink, d.x, y, d.h);
            Sprite(Drawing("hat"), hat, d.x + (d.w - 7) / 2 + d.hat, y - (n == 1 ? 3 : 4));
        }
        PaintKris();  // from here on in front of his picture
        const int off = t - shakenAt < 0.4 ? Rnd(std::sin((t - shakenAt) * 50)) : 0;
        for (size_t n = 0; n < letters.size(); ++n) {
            const Letter& l = letters[n];
            const double p = Clamp01((t - 0.7 - n * 0.07) / 0.7);
            if (p <= 0) continue;
            const int y = Rnd(-12 + (kTextY + 12) * Drop(p));
            Sprite(Big(l.ch), { { 'a', 0x0b1a24 } }, l.x + off + 1, y + 1);
            Sprite(Big(l.ch), { { 'a', l.first ? 0xff6a5eu : 0xfff8efu } }, l.x + off, y);
        }
        for (const Top& s : tops)
            if (s.snow && !(s.letter < 0 && t > kFullAt - 0.2 && s.x < kBatX + 16))  // under the battery's hat: hidden
                R(s.x, s.y - s.snow, 1, s.snow, s.letter >= 5 ? X(0xbfe3f5) : X(0xffffff));
        const int typed = (int)(Clamp01((t - kFromAt) / 1.3) * kFromLen), fx = Rnd((kW - kFromLen * 4 + 1) / 2.0);
        for (int i = 0; i < typed; ++i) Glyph(kFrom[i], fx + i * 4, kFromY, 1, X(0xf6c945));
        if (typed < kFromLen && t > kFromAt) R(fx + typed * 4, kFromY, 2, 5, X(0xf6c945));
        for (const Flake& f : flakes)
            if (f.z > 0.4) R(f.x, f.y, f.z > 0.88 ? 2 : 1, f.z > 0.88 ? 2 : 1, f.z > 0.7 ? X(0xffffff) : X(0xc5dceb));
        for (const Bit& b : bits) R(b.x, b.y, 1, 1, b.c);
    }

    void PaintTree(const unsigned* bulbs) {
        const int x = 148, b = Ground(x) + 1;
        R(x - 1, b - 4, 3, 4, X(0x7a4a2a));
        for (int j = 0; j < 27; ++j) {
            const int w = (int)(j % 9 * 0.7 + j * 0.16);
            R(x - w, b - 31 + j, w * 2 + 1, 1, j % 9 > 6 ? X(0x1f7d39) : X(0x2fa84f));
        }
        static const int at[][2] = { { 0, 5 }, { -2, 8 }, { 3, 13 }, { -2, 15 }, { 1, 17 }, { -5, 24 }, { 4, 23 }, { 0, 22 }, { 6, 25 } };
        for (int n = 0; n < 9; ++n) R(x + at[n][0], b - 31 + at[n][1], 1, 1, t > kFullAt && ((int)(t * 2) + n) % 3 ? X(bulbs[n % 2]) : X(0x145a2a));
        Sprite(Drawing("star"), { { 'a', t > kFullAt ? 0xf6c945u : 0x4d6b52u } }, x - 3, b - 36);
    }

    void PaintBattery(const Inks& hat) {
        const int x = kBatX, y = Rnd(-40 + (kBatY + 40) * Drop(Clamp01((t - 0.5) / 0.8)));
        const double part = Clamp01((t - 1.4) / (kFullAt - 1.4)), level = part * part * (3 - 2 * part);
        const Col shell = X(0xfff8ef);
        R(x + 1, y, kBatW - 2, kBatH, shell), R(x, y + 1, kBatW, kBatH - 2, shell), R(x + kBatW, y + 9, 4, kBatH - 18, shell);
        R(x + 2, y + 2, kBatW - 4, kBatH - 4, X(0x0f2a1a));
        const int iw = kBatW - 4, ih = kBatH - 4;
        for (int i = 0; i < iw && level > 0; ++i) {
            const int h = Rnd(level * (ih - 3) + std::sin(i * 0.28 + t * 3) * 1.1);
            if (h <= 0) continue;
            R(x + 2 + i, y + 2 + ih - h, 1, h, X(0x2fa84f)), R(x + 2 + i, y + 2 + ih - h, 1, 1, X(0xc6f5d2));
            if (h > 4) R(x + 2 + i, y + 2 + ih - 4, 1, 4, X(0x1f7d39));
        }
        for (int i = 0; i < 7 && level > 0; ++i) {
            const double q = std::fmod(t * 5 + Hash(i, 4) * 22, 22);
            if (q < level * 20 - 3) R(x + 5 + Hash(i, 5) * (iw - 8), y + ih - q, 1, 1, X(0xc6f5d2));
        }
        const std::string s = std::to_string(Rnd(level * 100)) + "%";
        const int w = (int)s.size() * 8 - 2;
        for (size_t n = 0; n < s.size(); ++n) Glyph(s[n], x + (kBatW - w) / 2 + (int)n * 8, y + 10, 2, X(0xffffff));
        if (t > kFullAt - 0.2)
            Sprite("......rr..../....rrrrrr../...rrrrrrrww/..rrrrrrr.ww/.rrrrrrrrr../rrrrrrrrrrr./wwwwwwwwwwww/wwwwwwwwwwww", hat, x + 3,
                   y - 9 - (1 - Drop(Clamp01((t - kFullAt + 0.2) / 0.6))) * 46);
    }

    // An ornament on a string from the lights, down as his name is typed.
    void PaintKris() {
        krisY = -99;
        const double p = Clamp01((t - kKrisAt) / 0.9), age = t - kKrisAt, shaken = t - shakenAt;
        if (p <= 0) { on = &front; return; }
        const int y = Rnd(-20 + 66 * Drop(p));
        const double sway = std::sin(age * 2.4) * (3 * std::exp(-age * 0.5) + 0.6) + (shaken < 4 ? std::sin(shaken * 5) * 3 * std::exp(-shaken) : 0);
        const int x = Rnd(15 + sway);
        for (int j = 6; j < y - 1; ++j) R(15 + sway * (j - 6) / std::max(1, y - 6), j, 1, 1, X(0xd98f26));
        on = &front;
        R(x - 1, y - 2, 3, 2, X(0xf6c945));
        for (int j = 0; j < 17; ++j)
            for (int i = 0; i < 17; ++i) {
                const double d = std::sqrt((i - 8.0) * (i - 8) + (j - 8.0) * (j - 8));
                if (d > 7.5 && d <= 8.6) R(x - 8 + i, y + j, 1, 1, i + j < 19 ? X(0xe23b3b) : X(0xab2430));
            }
        krisX = x, krisY = y;
    }
};

// ---- the scene's window ----

struct Show {
    HWND wnd = nullptr;
    std::unique_ptr<Scene> scene;
    std::unique_ptr<Canvas> cv, kris;
    float k = 1;
    RECT from{}, to{};       // it grows out of the pop-up
    ULONGLONG begun = 0, last = 0, checked = 0;
    bool grown = false, quiet = false, still = false, hotX = false, tracking = false;
} g_show;

constexpr float kShowW = kW * kCell + 2 * kEdge, kShowH = kH * kCell + 2 * kEdge;
constexpr float kXLeft = kShowW - kEdge - 36, kXTop = kEdge + 8, kXSize = 28;

void PaintShow() {
    Canvas& c = *g_show.cv;
    Scene& s = *g_show.scene;
    s.Paint();
    GdiFlush();
    int xs[kW + 1], ys[kH + 1];
    for (int i = 0; i <= kW; ++i) xs[i] = std::min(c.w, c.P(kEdge + i * kCell));
    for (int j = 0; j <= kH; ++j) ys[j] = std::min(c.h, c.P(kEdge + j * kCell));
    c.Clear(X(0x0a110d));
    const auto layer = [&](const std::vector<Col>& cells) {
        for (int j = 0; j < kH; ++j)
            for (int i = 0; i < kW; ++i)
                if (const Col v = cells[(size_t)j * kW + i])
                    for (int y = ys[j]; y < ys[j + 1]; ++y) std::fill(c.px + (size_t)y * c.w + xs[i], c.px + (size_t)y * c.w + xs[i + 1], v);
    };
    layer(s.back);
    if (g_show.kris && s.krisY > -17) {
        c.Clip(kEdge, kEdge, kW * kCell, kH * kCell);
        c.Stamp(*g_show.kris, kEdge + (s.krisX - 8) * kCell + 1.2f, kEdge + s.krisY * kCell + 1.2f, 999);
        c.Unclip();
    }
    layer(s.front);
    const kui::Tok& t = kui::Tokens(kui::kXmas, true);
    c.Box(kXLeft, kXTop, kXSize, kXSize, 0, g_show.hotX ? t.btn : t.card);
    c.Icon("x", kXLeft + 6, kXTop + 6, 16, t.fg);
}

void MakeCanvas() {
    const float k = g_show.k;
    g_show.cv = std::make_unique<Canvas>((int)std::lround(kShowW * k), (int)std::lround(kShowH * k), k);
    const int size = (int)std::lround(16.4f * kCell * k);
    const std::vector<DWORD> px = Picture(size);
    g_show.kris.reset();
    if (px.empty()) return;
    g_show.kris = std::make_unique<Canvas>(size, size, k);
    if (g_show.kris->px) std::copy(px.begin(), px.end(), g_show.kris->px);
}

bool OnX(POINT p) {
    const float x = p.x / g_show.k, y = p.y / g_show.k;
    return x >= kXLeft && x < kXLeft + kXSize && y >= kXTop && y < kXTop + kXSize;
}

void ShowTick(HWND h) {
    const ULONGLONG now = GetTickCount64();
    if (!g_show.grown) {
        const double p = Clamp01((now - g_show.begun) / 420.0), e = 1 - std::pow(1 - p, 4);
        const auto mid = [&](LONG a, LONG b) { return (int)std::lround(a + (b - a) * e); };
        const int l = mid(g_show.from.left, g_show.to.left), t = mid(g_show.from.top, g_show.to.top);
        SetWindowPos(h, nullptr, l, t, mid(g_show.from.right, g_show.to.right) - l, mid(g_show.from.bottom, g_show.to.bottom) - t, SWP_NOZORDER | SWP_NOACTIVATE);
        if (p >= 1) g_show.grown = true, SetTimer(h, kTimer, 30, nullptr);
    }
    if (now - g_show.checked > 2000) g_show.checked = now, g_show.quiet = Quiet();
    const double dt = std::min(0.05, (now - g_show.last) / 1000.0);
    g_show.last = now;
    if (g_show.quiet || IsIconic(h)) return;  // nobody looks: it waits
    g_show.scene->Step(dt);
    PaintShow();
    InvalidateRect(h, nullptr, FALSE);
}

LRESULT CALLBACK ShowProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    switch (msg) {
        case WM_TIMER: ShowTick(h); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT r;
            GetClientRect(h, &r);
            if (const Canvas* c = g_show.cv.get()) {
                if (r.right == c->w && r.bottom == c->h) c->Blit(dc, 0, 0);
                else {
                    SetStretchBltMode(dc, COLORONCOLOR);
                    StretchBlt(dc, 0, 0, r.right, r.bottom, c->dc, 0, 0, c->w, c->h, SRCCOPY);
                }
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!g_show.scene || !g_show.grown) return 0;
            g_show.scene->mx = (p.x / g_show.k - kEdge) / kCell, g_show.scene->my = (p.y / g_show.k - kEdge) / kCell;
            if (!g_show.tracking) {
                TRACKMOUSEEVENT e{ sizeof(e), TME_LEAVE, h, 0 };
                g_show.tracking = TrackMouseEvent(&e) != FALSE;
            }
            if (const bool hot = OnX(p); hot != g_show.hotX) g_show.hotX = hot, PaintShow(), InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSELEAVE:
            g_show.tracking = g_show.hotX = false;
            if (g_show.scene) g_show.scene->mx = g_show.scene->my = -99;
            return 0;
        case WM_LBUTTONUP:
            if (!g_show.grown) return 0;
            if (OnX(p)) DestroyWindow(h);
            else if (!g_show.still && g_show.scene) g_show.scene->Shake();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) DestroyWindow(h);
            else if (wp == VK_SPACE && !g_show.still && g_show.scene) g_show.scene->Shake();
            return 0;
        case WM_DPICHANGED: {
            if (!g_show.grown) return 0;
            g_show.k = LOWORD(wp) / 96.0f;
            MakeCanvas();
            PaintShow();
            const RECT& r = *reinterpret_cast<const RECT*>(lp);
            SetWindowPos(h, nullptr, r.left, r.top, g_show.cv->w, g_show.cv->h, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_NCDESTROY:
            g_show = Show();
            kui::Trim();
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

HWND Make(const wchar_t* cls, WNDPROC proc, DWORD ex, const std::wstring& title, const RECT& r) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = proc, wc.hInstance = GetModuleHandleW(nullptr), wc.lpszClassName = cls;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND), wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);  // fails when it is there already
    return CreateWindowExW(ex, cls, title.c_str(), WS_POPUP, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
}

// The work area and scale of the screen the pointer is on (the scene), or of the main one (the pop-up).
RECT Room(bool pointer, float& k) {
    POINT at{};
    if (pointer) GetCursorPos(&at);
    HMONITOR mon = MonitorFromPoint(at, pointer ? MONITOR_DEFAULTTONEAREST : MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    k = MonitorDpi(mon) / 96.0f;
    return mi.rcWork;
}

void OpenShow(const RECT* from) {
    if (g_show.wnd) { SetForegroundWindow(g_show.wnd); return; }
    const RECT room = Room(true, g_show.k);
    g_show.k = std::min({ g_show.k, (room.right - room.left) / kShowW, (room.bottom - room.top) / kShowH });
    MakeCanvas();
    const int w = g_show.cv->w, h = g_show.cv->h, l = (room.left + room.right - w) / 2, t = (room.top + room.bottom - h) / 2;
    g_show.to = { l, t, l + w, t + h };
    g_show.from = from ? *from : RECT{ l + w * 3 / 8, t + h * 3 / 8, l + w * 5 / 8, t + h * 5 / 8 };
    g_show.still = kui::MotionOff();
    g_show.scene = std::make_unique<Scene>();
    if (g_show.still) {  // Windows' animations are off: the finished picture
        for (int i = 0; i < 360; ++i) g_show.scene->Step(1 / 30.0);
        g_show.scene->bits.clear();
        g_show.grown = true;
    }
    PaintShow();
    g_show.begun = g_show.last = g_show.checked = GetTickCount64();
    g_show.wnd = Make(L"BatteryHubGreeting", ShowProc, WS_EX_APPWINDOW, T(L"Merry Krismas from Battery Hub and Kris"), g_show.still ? g_show.to : g_show.from);
    if (!g_show.wnd) { g_show = Show(); return; }
    ShowWindow(g_show.wnd, SW_SHOW);
    SetForegroundWindow(g_show.wnd);
    if (!g_show.still) SetTimer(g_show.wnd, kTimer, 15, nullptr);
}

// ---- the pop-up ----

struct Pop {
    HWND wnd = nullptr;
    std::unique_ptr<Canvas> cv;
    RECT at{};
    ULONGLONG begun = 0, until = 0;
    bool hover = false, hotX = false, tracking = false;
} g_pop;
ULONGLONG g_nextAt = 0;
bool g_started = false;

constexpr float kPopW = 348, kPopH = 96;

void PaintPop() {
    Canvas& c = *g_pop.cv;
    const kui::Tok& t = kui::Tokens(kui::kXmas, true);
    const bool still = kui::MotionOff();
    const double T0 = still ? 0 : (GetTickCount64() - g_pop.begun) / 1000.0;
    c.mirror = i18n::Rtl() ? kPopW : 0;
    c.Clear(t.track);
    c.Box(1, 1, kPopW - 2, kPopH - 2, 0, g_pop.hover && !g_pop.hotX ? t.panel : t.card);
    // the present, its lid jumping: 18 x 18 cells
    const double beat = std::fmod(T0, 2.6);
    const int j = g_pop.hover ? 3 : !still && beat < 0.5 ? Rnd(std::fabs(std::sin(beat * 12.5)) * 2) : 0;
    const auto P = [&](int x, int y, int w, int h, unsigned rgb) { c.Box(14 + x * 4.0f, 12 + y * 4.0f, w * 4.0f, h * 4.0f, 0, X(rgb)); };
    P(3, 9, 12, 8, 0xe23b3b), P(3, 15, 12, 2, 0xab2430), P(8, 9, 2, 8, 0xf6c945);
    if (j) P(4, 9 - j, 10, j, 0xfff8ef);
    P(2, 6 - j, 14, 3, 0xff5a4f), P(8, 6 - j, 2, 3, 0xf6c945), P(5, 4 - j, 3, 2, 0xf6c945), P(10, 4 - j, 3, 2, 0xf6c945), P(8, 5 - j, 2, 1, 0xd98f26);
    for (int i = 0; i < 7 && !still; ++i) {
        const int y = (int)std::fmod(T0 * (3 + Hash(i, 1) * 3) + Hash(i, 2) * 18, 18), x = (int)(Hash(i, 3) * 18);
        if (x < 2 || x > 15 || y < 3) P(x, y, 1, 1, 0xfff8ef);
    }
    const float room = kPopW - 100 - 38;
    c.Text(T(L"There's a present for you"), 100, 26, room, 22, 15, 600, t.fg, kui::Left, kui::Body);
    c.Text(T(L"From BatteryHub. Click to open it."), 100, 48, kPopW - 100 - 12, 20, 13, 400, t.sub, kui::Left, kui::Body);
    if (g_pop.hotX) c.Box(kPopW - 36, 8, 28, 28, 0, t.btn);
    c.Icon("x", kPopW - 30, 14, 16, g_pop.hotX ? t.fg : t.sub);

    const double in = still ? 1 : 1 - std::pow(1 - Clamp01(T0 / 0.35), 3);  // it rises and fades in
    POINT src{}, dst{ g_pop.at.left, g_pop.at.top + (LONG)std::lround((1 - in) * 18 * c.k) };
    SIZE size{ c.w, c.h };
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, (BYTE)std::lround(255 * in), AC_SRC_ALPHA };
    GdiFlush();
    if (HDC screen = GetDC(nullptr)) {
        UpdateLayeredWindow(g_pop.wnd, screen, &dst, &size, c.dc, &src, 0, &bf, ULW_ALPHA);
        ReleaseDC(nullptr, screen);
    }
}

void HidePop(ULONGLONG again) {
    g_nextAt = again;
    if (g_pop.wnd) DestroyWindow(g_pop.wnd);
}

SYSTEMTIME LocalNow() {  // the user's clock and time zone
    SYSTEMTIME st{};
    GetLocalTime(&st);
#ifdef KRISPY_SHOTS
    wchar_t s[32] = {};  // KRISPY_DATE=2026-12-25
    int y, m, d;
    if (GetEnvironmentVariableW(L"KRISPY_DATE", s, 32) && swscanf(s, L"%d-%d-%d", &y, &m, &d) == 3) st.wYear = (WORD)y, st.wMonth = (WORD)m, st.wDay = (WORD)d;
#endif
    return st;
}

const wchar_t* YearSetting() {  // the year it was last opened
#ifdef KRISPY_SHOTS
    return L"ChristmasGreetingTest";
#else
    return L"ChristmasGreeting";
#endif
}

bool PopOnX(LPARAM lp) {
    float x = GET_X_LPARAM(lp) / g_pop.cv->k;
    const float y = GET_Y_LPARAM(lp) / g_pop.cv->k;
    if (i18n::Rtl()) x = kPopW - x;
    return x >= kPopW - 36 && x < kPopW - 8 && y >= 8 && y < 36;
}

LRESULT CALLBACK PopProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER: PaintPop(); return 0;
        case WM_MOUSEMOVE:
            if (!g_pop.cv) return 0;
            if (!g_pop.tracking) {
                TRACKMOUSEEVENT e{ sizeof(e), TME_LEAVE, h, 0 };
                g_pop.tracking = TrackMouseEvent(&e) != FALSE;
            }
            if (const bool x = PopOnX(lp); !g_pop.hover || x != g_pop.hotX) g_pop.hover = true, g_pop.hotX = x, PaintPop();
            return 0;
        case WM_MOUSELEAVE:
            g_pop.hover = g_pop.hotX = g_pop.tracking = false;
            PaintPop();
            return 0;
        case WM_LBUTTONUP:
            if (!g_pop.cv) return 0;
            if (PopOnX(lp)) HidePop(GetTickCount64() + greeting_rules::kClosedMs);
            else Play();
            return 0;
        case WM_NCDESTROY:
            g_pop = Pop();
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void OpenPop() {
    float k = 1;
    const RECT room = Room(false, k);
    g_pop.cv = std::make_unique<Canvas>((int)std::lround(kPopW * k), (int)std::lround(kPopH * k), k);
    const int gap = (int)std::lround(16 * k), l = i18n::Rtl() ? room.left + gap : room.right - gap - g_pop.cv->w, t = room.bottom - gap - g_pop.cv->h;
    g_pop.at = { l, t, l + g_pop.cv->w, t + g_pop.cv->h };
    g_pop.begun = GetTickCount64(), g_pop.until = g_pop.begun + greeting_rules::kStayMs;
    g_pop.wnd = Make(L"BatteryHubPresent", PopProc, WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, T(L"There's a present for you"), g_pop.at);
    if (!g_pop.wnd) { g_pop = Pop(), g_nextAt = GetTickCount64() + greeting_rules::kIgnoredMs; return; }
    PaintPop();
    ShowWindow(g_pop.wnd, SW_SHOWNOACTIVATE);
    if (!kui::MotionOff()) SetTimer(g_pop.wnd, kTimer, 33, nullptr);
}

}  // namespace

bool Today() {
    const SYSTEMTIME st = LocalNow();
    return greeting_rules::IsDay(st.wMonth, st.wDay);
}

void Tick() {
    const ULONGLONG now = GetTickCount64();
    if (!g_started) g_started = true, g_nextAt = now + greeting_rules::kStartMs;
    if (g_pop.wnd) {
        if (!Today() || Quiet()) HidePop(now);  // after midnight: gone; a game started: back when it ends
        else if (now >= g_pop.until && !g_pop.hover) HidePop(now + greeting_rules::kIgnoredMs);
        return;
    }
    const SYSTEMTIME st = LocalNow();
    if (!greeting_rules::IsDay(st.wMonth, st.wDay) || g_show.wnd) return;
    if (!greeting_rules::Due(st.wYear, st.wMonth, st.wDay, (int)Load(YearSetting()), now, g_nextAt) || Quiet()) return;
    OpenPop();
}

void Play() {
    Save(YearSetting(), LocalNow().wYear);
    const RECT from = g_pop.at;
    const bool popped = g_pop.wnd != nullptr;
    HidePop(0);
    OpenShow(popped ? &from : nullptr);
}

void Close() {
    HidePop(0);
    if (g_show.wnd) DestroyWindow(g_show.wnd);
}

#ifdef KRISPY_SHOTS
void TestShow(int what, const wchar_t* path) {
    if (!what) { HidePop(0), OpenPop(); return; }
    Close();
    g_show.k = 1;
    MakeCanvas();
    g_show.scene = std::make_unique<Scene>();
    for (int i = 0; i < what * 3; ++i) g_show.scene->Step(1 / 30.0);
    PaintShow();
    g_show.cv->Save(path);
    g_show = Show();
}
#endif

}  // namespace greeting
