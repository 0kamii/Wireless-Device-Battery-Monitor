// See pixel_gear.h.
#include "pixel_gear.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gear {

using kui::Col;
using kui::X;

namespace {

// a body, b shade, k dark, w light, g led; '/' ends a row
struct Spr { const char* name; const char* rows; };
const Spr kSprites[] = {
    { "mouse", "..aaaaa../.waakaab./waaakaaab/waakkkaab/waakkkaab/waaakaaab/kkkkkkkkk/waaaaaaab/waaaaaaab/waaaaaaab/aaaaaaabb/.aaaaabb./..bbbbb.." },
    { "keyboard", "aaaaaaaaaaaaaaaaaaa/awwawwawwawwawwawwa/aaaaaaaaaaaaaaaaaaa/awwawwawwawwawwawwa/aaaaaaaaaaaaaaaaaaa/awwawwwwwwwwwwwawwa/bbbbbbbbbbbbbbbbbbb" },
    { "headset", "....aaaaaaa..../..aaawwwwwaaa../.aab.......baa./.ab.........ba./.a...........a./kkk.........kkk/waak.......kaab/waak.......kaab/waak.......kaab/waak.......kaab/kkk.........kkk/.b............./..bbb.........." },
    { "gamepad", "...aaa.....aaa.../..aaaaaaaaaaaaa../.aakaaaaaaaaagaa./.akkkaaaaaaagaga./aaakaaaaaaaaagaaa/aaaaaaaaaaaaaaaaa/aaaaabbbbbbbaaaaa/aaab.........baaa/aab...........baa/.b.............b." },
    { "buds", ".aaaa...aaaa./aawwa...awwaa/aawwa...awwaa/aaaaa...aaaaa/.aaaa...aaaa./...aa...aa.../...aa...aa.../...aa...aa.../...aa...aa.../...bb...bb..." },
    { "budL", ".aaaa/aawwa/aawwa/aaaaa/.aaaa/...aa/...aa/...aa/...aa/...bb" },
    { "budR", "aaaa./awwaa/awwaa/aaaaa/aaaa./aa.../aa.../aa.../aa.../bb..." },
    { "budCase", ".aaaaaaaaaaa./aawwaaaaaaaab/aaaaaaaaaaaab/kkkkkkkkkkkkk/aaaaaagaaaaab/aaaaaaaaaaaab/aaaaaaaaaaaab/.bbbbbbbbbbb." },
    { "phone", "aaaaaaaaa/aaakkkaaa/awwwwwwwa/awwwwwwwa/awwggwwwa/awwgggwwa/awwwggwwa/awwwwwwwa/awwwwwwwa/awwwwwwwa/awwwwwwwa/aaaakaaaa/bbbbbbbbb" },
    { "mic", "..aaa../.awaab./.awaab./.aaaab./.aaaab./k.aab.k/k.....k/.k...k./..kkk../...k.../..kkk.." },
    { "micoff", "..aaa....r/.awaab..r./.awaab.r../.aaaabr.../.aaaar..../k.aar.k.../k..r..k.../.kr..k..../.rkkk...../r..k....../..kkk....." },
    { "speaker", "aaaaaaaaa/awaaaaaab/aaakkkaab/aaakwkaab/aaakkkaab/aaaaaaaab/aakkkkkab/akkwwkkkb/akkwwkkkb/akkkkkkkb/aakkkkkab/aaaaaaaab/bbbbbbbbb" },
    { "volume", "....aa...../...aaa..a../..aaaa...a./aaaaaa.a.a./awaaaa.a.a./awaaaa.a.a./aaaaaa.a.a./..aabb...a./...abb..a../....bb....." },
    { "volumeoff", "....aa...../...aaa...../..aaaa...../aaaaaa.r.r./awaaaa..r../awaaaa.r.r./aaaaaa...../..aabb...../...abb...../....bb....." },
    { "touchpad", ".aaaaaaaaaaa./aaaaaaaaaaaab/awwaaaaaaaaab/aaaaaaaaaaaab/kkkkkkkkkkkkk/aaaaaakaaaaab/aaaaaakaaaaab/.bbbbbbbbbbb." },
    { "device", ".aaaaaaa./aaaaaaaab/aakkkkaab/aaaaakaab/aaakkkaab/aaakaaaab/aaaaaaaab/aaakaaaab/.bbbbbbb." },
    { "m_mouse", ".aaa./aakaa/aakaa/kkkkk/aaaaa/aaaab/.bbb." },
    { "m_keyboard", "aaaaaaaaaaa/awawawawawa/aaaaaaaaaaa/awawwwwwawa/bbbbbbbbbbb" },
    { "m_headset", "..aaaaa../.a.....a./a.......a/kk.....kk/aa.....aa/aa.....aa/kk.....kk" },
    { "m_gamepad", "..aa...aa../.aaaaaaaaa./aakaaaaagaa/akkkaaagaga/aakaaaaagaa/aab.....baa/ab.......ba" },
    { "m_buds", "aaa...aaa/awa...awa/aaa...aaa/..a...a../..a...a../..b...b.." },
    { "m_budL", "aaa/awa/aaa/..a/..a/..b" },
    { "m_budR", "aaa/awa/aaa/a../a../b.." },
    { "m_budCase", ".aaaaaaa./awaaaaaab/kkkkkkkkk/aaaagaaab/aaaaaaaab/.bbbbbbb." },
    { "m_phone", "aaaaa/awwwa/awwwa/awwwa/awwwa/aakaa/bbbbb" },
    { "m_mic", ".aa./.ab./.ab./kabk/k..k/.kk./.kk." },
    { "m_micoff", ".aa..r/.ab.r./.abr../kar.k./kr..k./r.kk../.kkk.." },
    { "m_speaker", "aaaaa/aakaa/aaaaa/akkka/akwka/akkka/bbbbb" },
    { "m_device", ".aaaaa./aakkkaa/aaaakaa/aaakkaa/aaakaaa/aaaaaab/.bakab." },
    { "check", "......a/.....aa/a...aa./aa.aa../.aaa.../..a...." },
    { "bolt", "...aa/..aa./.aaaa/aaaa./.aa../aa..." },
    { "bang", "aa/aa/aa/aa/../aa" },
    { "moon", "..aa../.aa.../aa..../aa..../aaa..a/.aaaa." },
    { "help", ".aaa./a...a/...a./..a../...../..a.." },
    { "heart", ".aa.aa./aaaaaaa/aaaaaaa/.aaaaa./..aaa../...a..." },
    { "q", ".aaa./a...a/...a./..a../...../..a.." },
    { "cross", "a...a/.a.a./..a../.a.a./a...a" },
    { "arrow", "a../aa./aaa/aa./a.." },
    { "back", "..a/.aa/aaa/.aa/..a" },
    { "up", "..a../.aaa./aaaaa/..a../..a../..a.." },
    { "dots", "aa.aa.aa/aa.aa.aa" },
    { "trash", "..aaa../aaaaaaa/.a.a.a./.a.a.a./.a.a.a./.aaaaa." },
    { "warn", "...a.../..aaa../..aka../.aakaa./.aaaaa./aaakaaa" },
    { "refresh", ".aaa.a/a...aa/a..aaa/a...../a...a./.aaa.." },
    { "chart", "...a.../...a.../...a..a/a..a..a/a..a..a/a..a..a" },
    { "sliders", "....aa./aaa.aaa/....aa./......./.aa..../aaa.aaa/.aa...." },
    { "radio", ".aa./aaaa/aaaa/.aa." },
    { "star", "...a.../...a.../aaaaaaa/.aaaaa./.aa.aa./.a...a." },
    { "hat", "...rr../..rrrr./.rrrrr./wwwwwww" },
    { "hat2", "..r../.rrr./wwwww" },
    { "bow", "rr.rr/.rrr./rr.rr" },
    { "gift", ".yy.yy./..yyy../rrryrrr/yyyyyyy/rrryrrr/rrryrrr/rrryrrr" },
    { "ruler", "aaaaaaaaaaa/akakakakaka/aaakaaakaaa/aaaaaaaaaaa" },
    { "load", "...a.../...a.../.a.a.a./..aaa../...a.../a.....a/aaaaaaa" },

};

const char* Find(const char* name) {
    for (const Spr& s : kSprites)
        if (!std::strcmp(s.name, name)) return s.rows;
    return nullptr;
}
void Size(const char* rows, int& w, int& h) {
    w = (int)std::strcspn(rows, "/"), h = 1;
    for (const char* p = rows; *p; ++p) h += *p == '/';
}
template <class F> void Each(const char* rows, F f) {
    for (int i = 0, j = 0; *rows; ++rows) {
        if (*rows == '/') ++j, i = 0;
        else {
            if (*rows != '.') f(i, j, *rows);
            ++i;
        }
    }
}

// 3 x 5 letters, 15 bits from the top left.
unsigned Letter(char c) {
    static const struct { char c; const char* bits; } k[] = {
        { '0', "111101101101111" }, { '1', "010110010010111" }, { '2', "111001111100111" }, { '3', "111001111001111" }, { '4', "101101111001001" },
        { '5', "111100111001111" }, { '6', "111100111101111" }, { '7', "111001010010010" }, { '8', "111101111101111" }, { '9', "111101111001111" },
        { 'A', "010101111101101" }, { 'D', "110101101101110" }, { 'H', "101101111101101" }, { 'I', "111010010010111" }, { 'M', "101111111101101" },
        { 'N', "110101101101101" }, { 'O', "010101101101010" }, { 'W', "101101111111101" }, { 'Z', "111001010100111" }, { '%', "101001010100101" },
        { '~', "000000011110000" }, { '-', "000000111000000" } };
    for (const auto& l : k)
        if (l.c == c) {
            unsigned v = 0;
            for (int i = 0; i < 15; ++i) v = v << 1 | (l.bits[i] == '1');
            return v;
        }
    return 0;
}

struct Pal { Col bg, ink, mid, deep, dark, foam, a, b, k, w, g, r, y; };

Pal Colours(const char* id, St st, bool x) {
    auto P = [](unsigned bg, unsigned ink, unsigned mid, unsigned deep, unsigned dark, unsigned foam, unsigned a = 0xf3f1ea, unsigned b = 0xb9bfd0,
                unsigned k = 0x2b3350, unsigned w = 0xffffff, unsigned g = 0xff7a45, unsigned r = 0xe23b3b, unsigned y = 0xf6c945) {
        return Pal{ X(bg), X(ink), X(mid), X(deep), X(dark), X(foam), X(a), X(b), X(k), X(w), X(g), X(r), X(y) };
    };
    auto is = [&](const char* a) { return !std::strcmp(id, a); };
    if (st == St::Low || is("micoff") || is("volumeoff"))
        return x ? P(0x2a0d12, 0xffeaea, 0xe23b3b, 0xab2430, 0x701420, 0xffb3a8, 0xf3f1ea, 0xb9bfd0, 0x2b3350, 0xffffff, 0xf6c945)
                 : P(0x2a0f12, 0xffeaea, 0xe5484d, 0xb42f35, 0x7a1c22, 0xffb3a8, 0xf3f1ea, 0xb9bfd0, 0x2b3350, 0xffffff, 0xfacc15);
    if (st == St::Asleep || st == St::Off || st == St::Unknown || is("grey"))
        return x ? P(0x1c2a2b, 0xcddad6, 0x5d7274, 0x4a5c5e, 0x374647, 0xa9bdbc, 0xa3b3b2, 0x71827f, 0x26312f, 0xc3d0cd, 0x71827f, 0xb23b3b, 0xc9b36a)
                 : P(0x22252e, 0xd2d5de, 0x5a6072, 0x474c5c, 0x353947, 0x8e94a6, 0x9aa0b0, 0x6e7384, 0x2a2d38, 0xb8bdca, 0x6e7384, 0x9a4a4a, 0xa89a5a);
    if (is("keyboard"))
        return x ? P(0x173222, 0xfff8e1, 0xf3dc9a, 0xe2c271, 0xc9a24f, 0xfffbe8, 0x7a4a2a, 0x4c2c17, 0x2b3350, 0xfff8e1)
                 : P(0x21123a, 0xf6ecff, 0x9a5cf0, 0x7440c4, 0x4c2787, 0xdcbcff, 0x4a3570, 0x2e1f4a, 0x2b3350, 0xf6ecff);
    if (is("headset"))
        return x ? P(0xf3e6d3, 0x3b2216, 0x7a4a2a, 0x5e3820, 0x432716, 0xfffaf2, 0x3fb562, 0x2a8a48, 0x123a1e, 0xc6f5d2)
                 : P(0xf5d23c, 0x14244f, 0x2a62d8, 0x1a43a8, 0x0f2a6b, 0x7fd3ec, 0x1b2f66, 0x0b1736, 0x0b1736, 0x6f8ce0);
    if (is("gamepad"))
        return x ? P(0x0f2a1a, 0xeafff0, 0x2fa84f, 0x1f7d39, 0x145a2a, 0xc6f5d2) : P(0x0f2a1d, 0xe8fff0, 0x2fc46b, 0x1f9450, 0x136236, 0xb4ffcf);
    if (is("buds") || is("budL") || is("budR") || is("budCase"))
        return x ? P(0xfff3ea, 0x5a1a2a, 0xe8909a, 0xcf6c78, 0xa84a58, 0xffffff, 0xffffff, 0xd9b8b8, 0x2b3350, 0x5a1a2a)
                 : P(0xffd9c2, 0x5a2413, 0xff8a5c, 0xe66a3c, 0xb84a24, 0xfff1e6, 0xfffaf4, 0xd9b7a3, 0x5a2413, 0x5a2413);
    if (is("phone") || is("speaker"))
        return x ? P(0x2e1f0c, 0xfff3d6, 0xf6b545, 0xd98f26, 0xa96813, 0xffe9b8, 0xf3f1ea, 0xb9bfd0, 0x2b3350, 0x2f8a48, 0xf6c945)
                 : P(0xd6f5e6, 0x0d3b2c, 0x2fbf8f, 0x1f9a72, 0x136b4f, 0xf0fff8, 0x0d3b2c, 0x082619, 0x2fbf8f, 0x9be8cc, 0xffffff);
    return x ? P(0x12283a, 0xf0f8ff, 0x8fd0ee, 0x5fadd6, 0x3b82ab, 0xffffff, 0xe9f1f6) : P(0x101a33, 0xeaf4ff, 0x2a8be0, 0x1c66b5, 0x123f78, 0x9fe0ff);
}

inline double Hs(double x, double y) {
    const double v = std::sin(x * 12.9898 + y * 78.233) * 43758.5453;
    return v - std::floor(v);
}
inline int Rnd(double v) { return (int)std::floor(v + 0.5); }
inline int Fl(double v) { return (int)std::floor(v); }
template <class T> T Cl(T v, T a, T b) { return std::max(a, std::min(b, v)); }

// The grid of cells a scene is painted on.
struct Grid {
    int cols, rows, ox = 0, oy = 0;
    std::vector<Col> cell;
    Grid(int c, int r) : cols(c), rows(r), cell((size_t)c * r, 0) {}
    void Set(double x, double y, Col c) {
        const int i = Rnd(x + ox), j = Rnd(y + oy);
        if (i >= 0 && j >= 0 && i < cols && j < rows) cell[(size_t)j * cols + i] = c;
    }
    void Rect(double x, double y, int w, int h, Col c) {
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) Set(x + i, y + j, c);
    }
    void Disc(double cx, double cy, int r, Col c) {
        for (int y = -r; y <= r; ++y)
            for (int x = -r; x <= r; ++x)
                if (x * x + y * y <= r * r + r * 0.6) Set(cx + x, cy + y, c);
    }
    void Line(double x0, double y0, double x1, double y1, Col c) {
        const int n = std::max(1, (int)std::ceil(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))));
        for (int i = 0; i <= n; ++i) Set(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, c);
    }
    void Spr(const char* name, double x, double y, Col c) {
        if (const char* r = Find(name)) Each(r, [&](int i, int j, char) { Set(x + i, y + j, c); });
    }
    void Text(const std::string& s, double x, double y, Col c) {
        for (size_t i = 0; i < s.size(); ++i)
            if (const unsigned g = Letter(s[i]))
                for (int j = 0; j < 15; ++j)
                    if (g >> (14 - j) & 1) Set(x + (double)i * 4 + j % 3, y + j / 3, c);
    }
    void Sky(Col a, Col b, int y0, int y1) {
        static const int m[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < cols; ++x)
                Set(x, y, kui::Mix(a, b, std::min(4, Fl((double)(y - y0) / (y1 - y0) * 4 + m[y & 3][x & 3] / 16.0)) / 4.0f));
    }
};

struct Paint {
    Grid& D;
    State& S;
    const Cfg& k;
    Pal p;
    bool tiny;
    double T;

    double Wave(double x, double a) const { return a * std::sin(x * 0.45 - T * 2.6) + a * 0.5 * std::sin(x * 0.19 + T * 1.3); }
    double Ripple(double x, double f) const {
        if (!S.splash) return 0;
        const double a = T - S.splashAt;
        if (a > 1.8) return 0;
        const double d = std::fabs(x - S.splashX);
        return f * std::exp(-a * 2) * std::sin(d * 0.7 - a * 11) * std::exp(-d * 0.06);
    }
    template <class F> void Liquid(int x0, int x1, F f, int bot) {  // one body of water between two columns
        const int fr = Fl(T * 6);
        for (int x = x0; x < x1; ++x) {
            const int s = f(x);
            for (int y = std::max(0, s); y < bot; ++y) {
                const double d = (double)(y - s) / std::max(1, bot - s), q = Hs(x + 91, y + 7);
                D.Set(x, y, y == s ? p.foam : y == s + 1 ? (Hs(x + fr, y) < 0.35 ? p.foam : p.mid) : Hs(x, y + fr) < 0.02 ? p.foam
                          : q < d * 1.25 - 0.1 ? (q < d * 0.75 - 0.3 ? p.dark : p.deep) : p.mid);
            }
        }
    }
    template <class F> void Jet(F f) {
        if (!S.splash) return;
        const double a = T - S.splashAt;
        if (a > 1.1) return;
        const int sx = S.splashX, sy = f(sx), H = Rnd(std::sin(std::min(1.0, a / 0.9) * 3.14) * D.rows * 0.22);
        for (int y = sy - H; y < sy; ++y) {
            D.Set(sx, y, p.foam);
            if (y > sy - H * 0.7) D.Set(sx + 1, y, p.mid);
        }
        const int n = tiny ? 6 : 12;
        for (int i = 0; i < n; ++i) {
            const double vx = (i - (n - 1) / 2.0) * (tiny ? 3 : 4), vy = (tiny ? 9 : 24) * (0.6 + Hs(i, 5) * 0.6), u = a * 1.4;
            D.Set(sx + vx * u, sy - vy * u + (tiny ? 12 : 30) * u * u, p.foam);
        }
    }
    Col Ink(char ch) const {
        switch (ch) {
            case 'b': return p.b;
            case 'k': return p.k;
            case 'w': return p.w;
            case 'g': return p.g;
            case 'r': return p.r;
            case 'y': return p.y;
            default: return p.a;
        }
    }
    struct Where { int x, y, w, h; };
    Where Float(const char* id, bool big, bool hat, double cx, int sy) {
        const std::string mini = std::string("m_") + id;
        const char* r = Find(big ? id : mini.c_str());
        if (!r) r = Find(mini.c_str());
        if (!r) r = Find("device");
        int w, h;
        Size(r, w, h);
        const int bob = Rnd(std::sin(T * 2) * (tiny ? 0.6 : 1)), x = Rnd(cx - w / 2.0),
                  y = Rnd(Cl(sy - h * 0.62 + bob, tiny ? (k.xmas ? 3.0 : 1.0) : 2.0, (double)(D.rows - h - (k.bigArt ? 0 : 1))));
        Each(r, [&](int i, int j, char ch) {
            D.Set(x + i, y + j, y + j > sy + 1 ? (Hs(i, j) < 0.35 ? p.deep : ch == 'a' || ch == 'w' ? p.b : p.k) : Ink(ch));
        });
        if (k.xmas && hat) {
            const int hx = x + w / 2 - (big ? 3 : 2), hy = y - (big ? 3 : 2);
            Each(Find(big ? "hat" : "hat2"), [&](int i, int j, char ch) { D.Set(hx + i, hy + j, ch == 'r' ? p.r : X(0xffffff)); });
            if (big) D.Set(hx + 6, hy + 1, X(0xffffff));
        }
        return { x, y, w, h };
    }
    void Marks(const Where& B, int sy) {
        if (k.st == St::Charging) {
            const int x = B.x + B.w + 2;
            for (int y = 0; y < sy; ++y)
                if ((y + Fl(T * 14)) % 4) D.Set(std::min(D.cols - 2, x), y, p.foam);
            D.Spr("bolt", Cl(B.x - 7, 0, D.cols), std::max(1, B.y), Fl(T * 2) % 2 ? X(0xffe066) : p.foam);
        }
        if (k.st == St::Low && Fl(T * 2.5) % 2) D.Spr("bang", std::max(1, B.x - 4), std::max(1, B.y), p.foam);
        if (k.st == St::Full)
            for (int i = 0; i < (tiny ? 4 : 12); ++i)
                if ((Fl(T * 3) + i) % 4 == 0) {
                    const int x = Fl(Hs(i, 4) * D.cols), y = Fl(Hs(i, 8) * D.rows * 0.5);
                    D.Set(x, y, p.foam), D.Set(x + 1, y, p.foam), D.Set(x, y + 1, p.foam), D.Set(x - 1, y, p.foam), D.Set(x, y - 1, p.foam);
                }
        if (k.st == St::Asleep)
            for (int i = 0; i < 3; ++i) {
                const double u = std::fmod(T * 0.35 + i / 3.0, 1);
                D.Text("Z", Rnd(B.x + B.w - 1 + u * (tiny ? 3 : 9)), Rnd(B.y + 1 - u * (tiny ? 5 : 16)), u > 0.7 ? p.dark : p.foam);
            }
    }

    // A device in its battery: the surface is the level, or the last day when there is history.
    void Gear() {
        const int R = D.rows, foot = k.axis ? 9 : 0, bot = R - foot, n = (int)k.hist.size();
        const double top = tiny ? R * (k.noSprite ? 0.1 : 0.32) : R * k.top;
        auto Y = [&](double v) { return bot - v / 100 * (bot - top); };
        const bool H = n > 1, fore = !k.fore.empty();
        const int nowX = H ? Fl(D.cols * (fore ? 0.55 : 0.8)) : D.cols;
        const double amp = tiny || H ? 0.5 : 1.1, shake = k.st == St::Low && Fl(T * 10) % 12 == 0 ? 1 : 0;
        auto lv = [&](double x) -> double {
            if (!H || x >= nowX) return S.level;
            const double u = std::max(0.0, x) / nowX * (n - 1);
            const int i = Fl(u);
            return k.hist[i] + (k.hist[std::min(n - 1, i + 1)] - k.hist[i]) * (u - i);
        };
        auto f = [&](double x) { return Rnd(Y(k.st == St::Unknown ? 50 : lv(x)) + Wave(x, amp) + Ripple(x, tiny ? 1.5 : 3.5) + shake); };
        if (k.st == St::Unknown) {
            for (int x = 0; x < D.cols; ++x)
                for (int y = f(x); y < bot; ++y)
                    if ((x + y) % 3 == 0) D.Set(x, y, p.deep);
        } else if (k.st == St::Steps) {
            const int w = D.cols / 3;
            for (int i = 0; i < 3; ++i) {
                const int hh = Rnd((bot - top) * (i + 1) / 3 * 0.85);
                if (i < k.steps) Liquid(i * w + 1, (i + 1) * w - 1, [&](int x) { return Rnd(bot - hh + Wave(x, 0.5) + Ripple(x, 2)); }, bot);
                else
                    for (int x = i * w + 1; x < (i + 1) * w - 1; ++x)
                        for (int y = bot - hh; y < bot; ++y)
                            if ((x + y) % 2) D.Set(x, y, p.deep);
            }
        } else {
            Liquid(k.x0, H && fore ? nowX + 1 : D.cols, f, bot);
            if (k.x0) D.Rect(k.x0 - 1, 0, 1, R, p.dark);
        }
        if (H && fore)
            for (int x = nowX + 2; x < D.cols - 3; ++x) {
                const int y = Rnd(Y(S.level * (1 - (double)(x - nowX) / (D.cols - 3 - nowX))));
                if (Fl(x + T * 3) % 3) D.Set(x, y, p.foam);
                for (int yy = y + 1; yy < bot; ++yy)
                    if ((x + yy) % 4 == 0 && x % 2 == 0) D.Set(x, yy, p.deep);
            }
        if (k.axis) {
            D.Rect(0, bot, D.cols, foot, p.dark);
            D.Text("24H", 2, bot + 2, p.foam);
            D.Text("NOW", Cl(nowX - 5, 16, D.cols - 13), bot + 2, p.foam);
        }
        Jet([&](int x) { return f(x); });
        if (k.noSprite) return;
        double cx = k.sx >= 0 ? k.sx : H ? nowX : tiny ? D.cols - 9 : D.cols * 0.68;
        if (!H && S.mx > -50 && !tiny) cx += Cl((S.mx - cx) * 0.35, -9.0, 7.0);
        const int sy = k.st == St::Steps ? Rnd(bot - (bot - top) * 0.6) : f(Cl(Rnd(cx), 0, D.cols - 1));
        Marks(Float(k.id, !tiny || k.bigArt, !k.noHat, cx, sy), sy);
        if (H && S.mx > 0 && S.mx < nowX && !tiny) Reading(Fl(S.mx), f(Fl(S.mx)), lv(Fl(S.mx)), bot, false);
    }
    void Reading(int x, int y, double v, int bot, bool tall) {  // the level under the mouse
        for (int yy = tall ? 0 : y; yy < bot; yy += 2) D.Set(x, yy, p.ink);
        const std::string s = std::to_string(Rnd(v)) + "%";
        const int tx = Cl(x - 7, 1, D.cols - 18), ty = tall ? (y > 10 ? y - 9 : y + 4) : std::max(1, y - 9);
        D.Rect(tx - 1, ty - 1, (int)s.size() * 4 + 1, 7, p.ink);
        D.Text(s, tx, ty, p.bg);
    }

    void Trio() {
        const double top = D.rows * 0.52;
        const int w = (D.cols - 4) / 3, bot = D.rows - 9;
        for (int i = 0; i < (int)k.parts.size() && i < 3; ++i) {
            const Part& b = k.parts[i];
            const int x0 = 1 + i * (w + 1), x1 = x0 + w;
            auto f = [&](int x) { return Rnd(bot - b.level / 100.0 * (bot - top) + Wave(x, 0.8) + Ripple(x, 3)); };
            for (int y = Rnd(top) - 1; y < bot; ++y) D.Set(x0 - 1, y, p.dark), D.Set(x1, y, p.dark);
            Liquid(x0, x1, f, bot);
            const int c = (x0 + x1) / 2, sy = f(c);
            const Where B = Float(b.id, true, i != 2, c + 0.5, sy + i % 2);
            if (b.charging) D.Spr("bolt", x0 + 1, std::max(Rnd(top) + 1, B.y - 8), X(0xc9760a));
            D.Rect(x0 - 1, bot, w + 2, 9, p.dark);
            const std::string s = std::to_string(b.level);
            D.Text(s + "%", c - (int)s.size() * 2 - 1, bot + 2, p.foam);
        }
        Jet([&](int) { return Rnd(top + 10); });
    }

    int readX = -1, readY = 0, readBot = 0;
    double readV = 0;
    void Chart() {
        const int bot = D.rows - 1, top = 3, n = (int)k.hist.size() - 1;
        auto Y = [&](double v) { return bot - v / 100 * (bot - top); };
        D.Rect(0, bot, D.cols, 1, p.dark);
        for (int v = 25; v <= 100; v += 25)
            for (int x = 0; x < D.cols; x += 4) D.Set(x, Y(v), p.dark);
        if (n < 1) {
            for (int x = 0; x < D.cols; ++x)
                if ((x + Fl(T * 4)) % 6 < 3) D.Set(x, bot - 2, p.deep);
            D.Spr("q", D.cols / 2 - 2, Fl(D.rows * 0.18), p.foam);
            return;
        }
        const Col up = X(k.xmas ? 0x2fa84f : 0x4ade80), up2 = X(k.xmas ? 0x1f7d39 : 0x22a356);
        const int last = D.cols - 6;
        bool rise = false;
        auto at = [&](double x) {
            const double u = Cl(x / last, 0.0, 1.0) * n;
            const int i = std::min(n - 1, Fl(u));
            rise = k.hist[i + 1] > k.hist[i];
            return k.hist[i] + (k.hist[i + 1] - k.hist[i]) * (u - i);
        };
        for (int x = 0; x <= last; ++x) {
            const double v = at(x);
            const int s = Rnd(Y(v) + Ripple(x, 2));
            for (int y = s; y < bot; ++y)
                D.Set(x, y, y == s ? p.foam : rise ? ((x + y) % 2 ? up : up2) : Hs(x, y) < (double)(y - s) / D.rows ? p.deep : p.mid);
        }
        const int mx = S.mx > 0 ? std::min(last, Fl(S.mx)) : last;
        const double v = at(mx);
        const int y = Rnd(Y(v));
        if (S.mx > 0) Reading(mx, y, v, bot, true), readX = mx, readY = y, readV = v, readBot = bot;
        else D.Rect(last - 1, y - 2 - Fl(T * 2) % 2, 3, 3, p.ink);
        Jet([&](int x) { return Rnd(Y(at(x))); });
    }

    void Tube() {
        const int W = D.cols, H = D.rows;
        const double pr = Cl(k.part, 0.0f, 1.0f);
        D.Rect(0, 0, W, H, p.dark);
        if (k.sweep) {
            const int x = Fl(T * 34) % (W + 24) - 24;
            for (int i = 0; i < 24; ++i)
                for (int y = 0; y < H; ++y)
                    if (Hs(i + x, y) < i / 20.0) D.Set(x + i, y, i > 20 ? p.foam : p.mid);
            return;
        }
        const int e = Rnd(W * pr);
        for (int x = 0; x < e; ++x)
            for (int y = 0; y < H; ++y)
                D.Set(x, y, x >= e - 1 - Fl(T * 5 + y) % 2 ? p.foam
                          : k.xmas ? (((Fl((x + y - T * 6) / 4) % 2) != 0) ? X(0xfff8ef) : p.mid)
                          : Hs(x - Fl(T * 8), y) < 0.08 || y == 0 ? p.foam : y == H - 1 ? p.deep : p.mid);
        for (int x = 0; x < Rnd(W * k.from); ++x)
            for (int y = 0; y < H; ++y) D.Set(x, y, (x + y) % 2 ? p.dark : p.bg);
    }

    void Radar() {
        const int cx = Fl(D.cols * k.cx), cy = D.rows / 2, R = D.rows / 2 - 2;
        const double t = T * 1.6;
        for (int y = -R; y <= R; ++y)
            for (int x = -R; x <= R; ++x) {
                const double d = std::hypot(x, y);
                if (d > R) continue;
                const double a = std::fmod(std::fmod(std::atan2(y, x) - t, 6.283) + 6.283, 6.283);
                const bool ring = std::fabs(d - R) < 0.7 || std::fabs(d - R * 0.6) < 0.5 || std::fabs(d - R * 0.25) < 0.5;
                D.Set(cx + x, cy + y, a > 5.4 && Hs(x, y) < a - 5.4 ? p.mid : ring ? p.deep : p.dark);
            }
        D.Line(cx, cy, cx + std::cos(t) * R, cy + std::sin(t) * R, p.foam);
        D.Spr("q", cx + Rnd(R * 0.35), cy - Rnd(R * 0.6), Fl(T * 2) % 2 ? p.foam : p.mid);
        if (S.splash && T - S.splashAt < 1)
            for (int i = 0; i < 40; ++i) D.Set(cx + std::cos(i) * (T - S.splashAt) * R, cy + std::sin(i) * (T - S.splashAt) * R, p.foam);
    }

    void Game() {
        const int W = D.cols, H = D.rows, g = H - 6;
        const bool x_ = k.xmas;
        const double off = T * 6;
        D.Sky(X(x_ ? 0x0e1a3a : 0x2b3b8a), X(x_ ? 0x33508a : 0x7f8fe0), 0, H);
        for (int i = 0; i < 24; ++i) D.Set(Hs(i, 1) * W, Hs(i, 2) * H * 0.5, X(0xffffff));
        for (int x = 0; x < W; ++x) {
            const int a = Rnd(H * 0.62 - 7 * std::sin((x + off * 0.3) * 0.07) - 3 * std::sin((x + off * 0.3) * 0.19));
            for (int y = a; y < H; ++y) D.Set(x, y, x_ ? (y < a + 2 ? X(0xe8f2ff) : X(0x3c5a8c)) : X(0x4a5bb0));
            for (int y = g; y < H; ++y)
                D.Set(x, y, y == g ? X(x_ ? 0xffffff : 0x7ee07a) : y == g + 1 ? X(x_ ? 0xdbe9fb : 0x3f9a4a) : (Fl(x + off) + y * 3) % 7 == 0 ? X(0x5a3a24) : X(0x7a5030));
        }
        for (int i = 0; i < 5; ++i) {
            const int x = Fl(std::fmod(std::fmod(i * 27 - off, W + 20) + W + 20, W + 20)) - 10;
            if (x_) {
                static const unsigned ball[] = { 0xf6c945, 0xe23b3b, 0x8fd0ee };
                for (int r = 0; r < 9; ++r)
                    for (int q = -(r / 2); q <= r / 2; ++q) D.Set(x + q, g - 10 + r, (r + q) % 5 == 0 ? X(ball[i % 3]) : X(0x2f8a48));
                D.Set(x, g - 1, X(0x7a4a2a));
            } else {
                D.Rect(x, g - 5 - i % 2 * 3, 5, 5 + i % 2 * 3, X(0x2fae6a));
                D.Rect(x - 1, g - 6 - i % 2 * 3, 7, 2, X(0x5fe39a));
            }
        }
        const double j = T - S.jumpAt, jy = j < 0.8 ? std::sin(j / 0.8 * 3.14) * 9 : 0;
        const int hx = Fl(W * 0.3), hy = Rnd(g - 7 - jy), run = Fl(T * 7) % 2;
        D.Rect(hx, hy, 4, 2, X(0xe23b3b)), D.Rect(hx, hy + 2, 4, 2, X(0xffd9b8)), D.Rect(hx, hy + 4, 4, 2, X(x_ ? 0xe23b3b : 0x2a62d8));
        D.Set(hx + (run ? 0 : 1), hy + 6, X(0x20222a)), D.Set(hx + (run ? 3 : 2), hy + 6, X(0x20222a));
        if (x_) D.Set(hx - 1, hy, X(0xffffff));
    }

    // The six apps as little machines, 40 x 26 cells.
    void Machine(double t) {
        const std::string a = k.app;
        if (a == "bat") {
            Liquid(-D.ox, D.cols - D.ox, [&](int x) { return Rnd(16 - 2 * std::sin(t * 0.5) + Wave(x, 0.6) + Ripple(x, 1.5)); }, 26);
        } else if (a == "np") {
            const int cx = 14, cy = 13;
            for (int i = 1; i < 40; i += 2) {
                const double h = 2 + std::fabs(std::sin(i * 1.7 + t * 3)) * 9;
                for (int y = 0; y < h; ++y) D.Set(i, 25 - y, y > h - 2 ? p.foam : p.deep);
            }
            D.Disc(cx, cy, 10, X(0x15161b)), D.Disc(cx, cy, 7, X(0x2a2c34)), D.Disc(cx, cy, 5, X(0x15161b)), D.Disc(cx, cy, 3, p.mid);
            D.Set(cx, cy, X(0xffffff));
            for (double o : { 0.0, 3.14 })
                D.Line(cx + std::cos(t * 2 + o) * 5, cy + std::sin(t * 2 + o) * 5, cx + std::cos(t * 2 + o) * 9, cy + std::sin(t * 2 + o) * 9, X(0x8b8a93));
            D.Line(31, 3, 31, 12, p.a), D.Line(31, 12, 22, 17, p.a), D.Rect(30, 2, 3, 3, p.b), D.Rect(21, 16, 2, 3, p.g);
        } else if (a == "mix") {
            for (int i = 0; i < 4; ++i) {
                const int x = 5 + i * 9, y = Rnd(21 - (0.5 + 0.4 * std::sin(t * (0.7 + i * 0.23) + i * 2)) * 16);
                D.Rect(x + 1, 3, 2, 20, p.dark), D.Rect(x + 1, y, 2, 23 - y, i % 2 ? p.mid : p.foam);
                D.Rect(x - 1, y - 1, 6, 3, p.a), D.Rect(x - 1, y + 1, 6, 1, p.b);
            }
        } else if (a == "pom") {
            const int cx = 20, cy = 15;
            const double q = t * 0.8 - 1.57;
            const Col red = X(0xd63a3a), leaf = X(0x4bc262);
            D.Disc(cx, cy, 9, red), D.Disc(cx - 1, cy - 1, 7, X(0xf0524d)), D.Disc(cx, cy, 6, p.a);
            D.Line(cx, cy, cx + std::cos(q) * 5, cy + std::sin(q) * 5, p.k), D.Set(cx, cy, red), D.Rect(19, 3, 2, 3, X(0x2a8a3e));
            D.Line(20, 5, 13, 4, leaf), D.Line(20, 5, 27, 4, leaf), D.Line(20, 6, 15, 7, leaf), D.Line(20, 6, 25, 7, leaf);
            if (std::sin(t * 5) > 0.2) D.Set(8, 10, p.foam), D.Set(32, 10, p.foam), D.Set(6, 14, p.foam), D.Set(34, 14, p.foam);
        } else if (a == "todo") {
            D.Rect(7, 2, 26, 23, p.a), D.Rect(7, 24, 26, 1, p.b), D.Rect(16, 0, 8, 3, p.g);
            const int n = Fl(t * 0.8) % 5;
            for (int i = 0; i < 4; ++i) {
                const int y = 5 + i * 5;
                D.Rect(10, y, 4, 4, i < n ? X(0x2fa84f) : p.b);
                if (i >= n) D.Rect(11, y + 1, 2, 2, p.a);
                else D.Set(11, y + 2, X(0xffffff)), D.Set(12, y + 1, X(0xffffff));
                D.Rect(16, y + 1, i < n ? 9 : 13 - i % 2 * 3, 2, i < n ? p.b : p.k);
            }
        } else {
            static const unsigned lo[] = { 0x1f7fae, 0x7a2f17, 0x1c5a34, 0x8a6a0a }, hi[] = { 0x38bdf8, 0xff7a45, 0x4ade80, 0xfacc15 };
            for (int i = 0; i < 4; ++i) {
                const int x = 3 + i % 2 * 18, y = 1 + i / 2 * 13;
                D.Rect(x, y, 16, 11, X(0x20222a));
                for (int q = 0; q < 14; ++q) {
                    const int h = 2 + Rnd(std::fabs(std::sin(q * 0.5 + t * (0.8 + i * 0.3) + i)) * 7);
                    for (int r = 0; r < h; ++r) D.Set(x + 1 + q, y + 9 - r, X(r == h - 1 ? hi[i] : lo[i]));
                }
            }
        }
    }
    void App() {
        const int ox = Fl((D.cols - 40) / 2.0), oy = D.rows - 26;
        const bool alive = k.st == St::Running || k.st == St::Update || k.st == St::Done || S.hot;
        D.Rect(0, 0, D.cols, D.rows, p.bg);
        D.ox = ox, D.oy = oy;
        if (k.st == St::None && k.xmas) {  // not installed yet: a present
            const std::string a = k.app;
            const Col c = X(a == "bat" ? 0xe23b3b : a == "np" ? 0x7a4fc0 : a == "mix" ? 0x2f8fc0 : a == "pom" ? 0xd98f26 : a == "todo" ? 0x2fa84f : 0xc2456a),
                      gold = X(0xf6c945);
            const int w = S.hot ? Rnd(std::sin(T * 14)) : 0;
            D.Rect(10 + w, 9, 20, 15, c), D.Rect(9 + w, 7, 22, 4, c), D.Rect(18 + w, 7, 4, 17, gold), D.Rect(10 + w, 15, 20, 2, gold);
            D.Disc(16 + w, 4, 2, gold), D.Disc(23 + w, 4, 2, gold), D.Rect(9 + w, 10, 22, 1, kui::Mix(p.bg, X(0), 0.2f));
            D.ox = D.oy = 0;
            return;
        }
        const bool sm = tiny;
        tiny = true;
        Machine(alive ? T : 1.2);
        tiny = sm;
        D.ox = D.oy = 0;
        const double cut = k.st == St::None || k.st == St::Failed ? -1 : k.st == St::Busy ? D.rows * (1 - k.part) : k.st == St::Removing ? D.rows * k.part : 0;
        if (cut != 0)  // grey above the line: that much is not installed
            for (int y = 0; y < D.rows; ++y)
                for (int x = 0; x < D.cols; ++x) {
                    Col& g = D.cell[(size_t)y * D.cols + x];
                    if (!g || !(cut < 0 || y < cut + std::sin(x * 0.6 + T * 5) * 0.8)) continue;
                    const double l = (((g >> 16) & 255) * 0.3 + ((g >> 8) & 255) * 0.6 + (g & 255) * 0.1) * 0.55 + 22;
                    const unsigned v = (unsigned)Cl(l + 0.5, 0.0, 255.0), b = (unsigned)Cl(l * 1.12 + 0.5, 0.0, 255.0);
                    g = X(v << 16 | v << 8 | b);
                }
        if (cut > 0)
            for (int x = 0; x < D.cols; ++x) D.Set(x, cut + std::sin(x * 0.6 + T * 5) * 0.8, X(0xffffff));
        if (k.st == St::Failed) D.Rect(17, 7, 6, 12, X(0xe5484d)), D.Rect(19, 9, 2, 5, X(0xffffff)), D.Rect(19, 16, 2, 2, X(0xffffff));
        if (k.st == St::Update) D.Rect(D.cols - 10, 1, 9, 10, X(0x0b1a24)), D.Spr("up", D.cols - 8, 3 - (Fl(T * 3) % 3 == 1), X(0x7fdcff));
        if (k.st == St::Idle) {
            const double u = std::fmod(T * 0.35, 1);
            D.Text("Z", Rnd(D.cols - 9 + u * 4), Rnd(9 - u * 7), p.foam), D.Text("Z", Rnd(D.cols - 12 + u * 4), Rnd(13 - u * 7), p.foam);
        }
    }

    // The hub's header: one house an app.
    void Town() {
        const int W = D.cols, H = D.rows;
        const bool x_ = k.xmas;
        D.Sky(X(x_ ? 0x0c1a2e : 0x1a1f46), X(x_ ? 0x1f4a4a : 0x4b3f86), 0, H);
        for (int i = 0; i < 46; ++i)
            if ((i + Fl(T * 2)) % 9 && Hs(i, 1) * W > k.quiet / 4) D.Set(Hs(i, 1) * W, Hs(i, 2) * H * 0.7, i % 3 ? X(0x8f96d8) : X(0xffffff));
        D.Disc(W - 38, 4, 3, X(0xffe9b0)), D.Disc(W - 36, 3, 2, X(x_ ? 0x0f2436 : 0x242a55));
        for (int x = 0; x < W; ++x) {
            const int a = Rnd(H - 3 - Cl((x - k.quiet / 4 + 18) / 18.0, 0.0, 1.0) * (4 + 3 * std::sin(x * 0.045 + 1) + 2 * std::sin(x * 0.11)));
            for (int y = a; y < H; ++y) D.Set(x, y, x_ ? (y < a + 1 ? X(0xffffff) : X(0xc9dcec)) : y < a + 1 ? X(0x4fae6a) : X(0x2a6b45));
        }
        static const unsigned cs[6][2] = { { 0xf5d23c, 0xc79a12 }, { 0x9a5cf0, 0x6433b0 }, { 0x2a8be0, 0x1a5fa0 }, { 0xff7a45, 0xb84a1c }, { 0x2fc46b, 0x17803f }, { 0xf472b6, 0xa83a78 } };
        for (int i = 0; i < (int)k.houses.size() && i < 6; ++i) {
            const St st = k.houses[i].st;
            const int x = k.townX + i * 20, y = H - 14 + i % 2;
            const Col c0 = X(cs[i][0]), c1 = X(cs[i][1]), plan = X(0xaab0d0);
            if (st == St::None || st == St::Failed) {
                for (int q = 0; q < 14; ++q)
                    for (int r = 0; r < 12; ++r)
                        if ((q == 0 || q == 13 || r == 0 || r == 11) && (q + r) % 2) D.Set(x + q, y + r, plan);
                D.Rect(x + 5, y + 5, 4, 1, plan), D.Rect(x + 6, y + 4, 2, 3, plan);
                continue;
            }
            const int full = st == St::Busy ? Rnd(k.houses[i].part * 12) : st == St::Removing ? Rnd((1 - k.houses[i].part) * 12) : 12;
            for (int r = 0; r < full; ++r) D.Rect(x, y + 11 - r, 14, 1, r % 4 == 3 ? c1 : c0);
            if (full < 12) {  // scaffolding
                const Col wood = X(0xd9a05a);
                for (int r = 0; r < 13; ++r) {
                    D.Set(x - 2, y - 1 + r, wood), D.Set(x + 15, y - 1 + r, wood);
                    if (r % 4 == 0) D.Rect(x - 2, y - 1 + r, 18, 1, wood);
                }
                continue;
            }
            for (int r = 0; r < 5; ++r) D.Rect(x - 1 + r, y - 1 - r, 16 - r * 2, 1, x_ ? X(0xffffff) : c1);
            D.Rect(x + 10, y - 6, 2, 4, c1);
            const bool lit = st == St::Running || st == St::Done;
            const Col win = X(lit ? 0xfff2b0 : 0x2b3050);
            D.Rect(x + 2, y + 3, 3, 3, win), D.Rect(x + 9, y + 3, 3, 3, win), D.Rect(x + 6, y + 6, 3, 6, X(0x3a2418));
            if (x_)
                for (int q = 0; q < 14; q += 2) D.Set(x + q, y + 1, (q / 2 + Fl(T * 2)) % 3 ? X(0xf6c945) : X(0xe23b3b));
            if (lit)
                for (int q = 0; q < 3; ++q) {
                    const double u = std::fmod(T * 0.5 + q / 3.0, 1);
                    D.Set(x + 10 + std::sin(u * 6 + i) * 1.5, y - 7 - u * 8, X(0xd9dcf2));
                }
            if (st == St::Update) D.Spr("up", x + 4, y - 13 + Fl(T * 3) % 2, X(0x7fdcff));
        }
        if (x_ && !k.noTree) {
            static const unsigned ball[] = { 0xf6c945, 0xe23b3b, 0x8fd0ee };
            const int x = k.treeX, g = H - 4;
            for (int r = 0; r < 15; ++r)
                for (int q = -Fl(r / 2.2); q <= Fl(r / 2.2); ++q)
                    D.Set(x + q, g - 15 + r, (r * 3 + q + Fl(T * 2)) % 7 == 0 ? X(ball[(r + q + 30) % 3]) : X(0x1f7d39));
            D.Spr("star", x - 3, g - 19, X(0xf6c945));
        }
        if (S.splash && T - S.splashAt < 1.4) {
            const double a = T - S.splashAt;
            for (int i = 0; i < 18; ++i)
                D.Set(S.splashX + std::cos(i * 0.35) * a * 10, S.splashY + std::sin(i * 0.35) * a * 8 + a * a * 4, X(cs[i % 6][0]));
        }
    }

    void Snow() {
        const bool light = ((p.bg >> 16) & 255) > 200;
        const Col flake = X(light ? 0xc9dbe8 : 0xffffff);
        for (int x = 0; x < D.cols; ++x)
            for (int y = 0; y < (Hs(x, 9) < 0.45 ? 2 : 1); ++y) D.Set(x, y, X(light ? 0xffffff : 0xf4f8ff));
        const int n = std::min(60, Rnd(D.cols * D.rows / (tiny ? 110.0 : 120.0)));
        for (int i = 0; i < n; ++i) {
            const int x = Fl(std::fmod(std::fmod(Hs(i, 1) * D.cols + std::sin(T * 0.8 + i) * 1.5, D.cols) + D.cols, D.cols)),
                      y = Fl(std::fmod(Hs(i, 2) * D.rows + T * (1.5 + Hs(i, 3) * 2.5), D.rows));
            if (!k.title.empty() && y * k.c < 66 && x < D.cols * 0.82) continue;  // not over the words
            if (k.quiet && x * k.c < k.quiet) continue;
            D.Set(x, y, flake);
        }
    }
};

void Burst(State& s, int n, float x, float y) {
    for (int i = 0; i < n; ++i) {
        const double a = Hs(i + s.t, 3) * 6.28, v = 6 + Hs(i, s.t) * 16;
        s.bits.push_back({ x, y, (float)(std::cos(a) * v), (float)(std::sin(a) * v - 14), (float)(1 + Hs(s.t, i)), i % 5 });
    }
}

const char* AppInk(const char* app) {
    const std::string a = app;
    return a == "bat" ? "headset" : a == "np" ? "keyboard" : a == "mix" ? "mouse" : a == "pom" ? "phone" : a == "todo" ? "gamepad" : "grey";
}

}  // namespace

void Step(State& s, const Cfg& c, float dt) {
    if (!s.begun) s.begun = true, s.t = c.seed * 1.7, s.level = c.v, s.was = c.st;
    s.t += dt;
    s.level += (c.v - s.level) * (dt > 0 ? std::min(1.0f, dt * 4) : 1);
    if (c.st != s.was) {
        if (c.st == St::Done) Burst(s, 30, c.w / c.c / 2, c.h / c.c / 2);
        s.was = c.st;
    }
    for (Bit& b : s.bits) b.x += b.vx * dt, b.y += b.vy * dt, b.vy += 40 * dt, b.life -= dt;
    s.bits.erase(std::remove_if(s.bits.begin(), s.bits.end(), [](const Bit& b) { return b.life <= 0; }), s.bits.end());
}

void Splash(State& s, const Cfg& c, float x, float y) {
    s.splash = true, s.splashX = Fl(x / c.c), s.splashY = Fl(y / c.c), s.splashAt = s.jumpAt = s.t;
    if (c.scene == Scene::App) Burst(s, 14, x / c.c, y / c.c);
}
void Point(State& s, const Cfg& c, float x, float y) { s.hot = true, s.mx = x / c.c, s.my = y / c.c; }
void Leave(State& s) { s.hot = false, s.mx = s.my = -99; }

unsigned Interval(const State& s, const Cfg& c) { return s.hot || c.live ? 80 : c.w * c.h < 18000 ? 140 : 1000; }

void Draw(kui::Canvas& to, float x, float y, float scale, const Cfg& c, State& s) {
    if (!s.begun) Step(s, c, 0);
    const int cols = (int)std::ceil(c.w / c.c), rows = (int)std::ceil(c.h / c.c);
    const bool tiny = rows < 22;
    Grid grid(cols, rows);
    Paint q{ grid, s, c, Colours(c.scene == Scene::App ? AppInk(c.app) : c.id, c.st, c.xmas), tiny, s.t };
    if (c.scene != Scene::App && c.scene != Scene::Gear && c.scene != Scene::Radar && c.st != St::Low && c.st != St::Asleep) q.p = Colours(c.id, St::Ok, c.xmas);
    if (c.scene == Scene::App) q.p = Colours(AppInk(c.app), St::Ok, c.xmas);
    if (c.mid) q.p.mid = c.mid;
    if (c.deep) q.p.deep = c.deep;
    if (c.dark) q.p.dark = c.dark;
    if (c.foam) q.p.foam = c.foam;
    if (c.bg) q.p.bg = c.bg;
    switch (c.scene) {
        case Scene::Gear: q.Gear(); break;
        case Scene::Trio: q.Trio(); break;
        case Scene::Chart: q.Chart(); break;
        case Scene::Tube: q.Tube(); break;
        case Scene::Radar: q.Radar(); break;
        case Scene::Game: q.Game(); break;
        case Scene::App: q.App(); break;
        case Scene::Town: q.Town(); break;
    }
    static const unsigned bit[] = { 0xfacc15, 0xf472b6, 0x38bdf8, 0x4ade80, 0xffffff };
    for (const Bit& b : s.bits) grid.Set(b.x, b.y, X(bit[b.i]));
    if (c.xmas && !c.noSnow) {
        q.Snow();
        if (q.readX >= 0) q.Reading(q.readX, q.readY, q.readV, q.readBot, true);  // no flakes on the number
    }

    const float k = to.k * scale;
    kui::Canvas cv((int)(c.w * k + 0.5f), (int)(c.h * k + 0.5f), k);
    if (!cv.px) return;
    cv.Clear(q.p.bg);
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols;) {
            const Col g = grid.cell[(size_t)j * cols + i];
            int e = i + 1;
            while (e < cols && grid.cell[(size_t)j * cols + e] == g) ++e;
            if (g) {
                const int l = cv.P(i * c.c), t = cv.P(j * c.c);
                cv.FillPx(l, t, cv.P(e * c.c) - l, cv.P((j + 1) * c.c) - t, g);
            }
            i = e;
        }
    const Pal& p = q.p;
    const float edge = c.edge ? c.edge : tiny ? 5.0f : 8.0f;
    const float fs = c.fs ? c.fs : tiny ? 24 : 64, vx = c.vx >= 0 ? c.vx : tiny ? 10 : 20, vy = c.vy >= 0 ? c.vy : tiny ? c.h - 10 : 142;
    if (!c.noValue && (c.scene == Scene::Gear || c.ownValue)) {
        const bool num = !c.ownValue && c.st != St::Unknown;
        const std::wstring v = c.ownValue ? c.value : num ? std::to_wstring(Rnd(s.level)) : L"?";
        const float w = cv.Edged(v, vx, vy, fs, 800, p.ink, p.bg, edge, kui::Left, tiny ? -1 : -2);
        if (num && !c.noPercent) cv.Edged(L"%", vx + w + 3, vy, std::floor(fs * (tiny ? 0.55f : 0.36f) + 0.5f), 800, p.ink, p.bg, edge);
    }
    if (!c.note.empty()) cv.Edged(c.note, c.w - c.noteRight, vy, 13, 700, p.ink, p.bg, 5, kui::Right);
    if (!c.tag.empty()) cv.Edged(c.tag, 10, 6 + c.tagSize, c.tagSize, 700, p.ink, p.bg, 4);
    if (!c.title.empty()) cv.Text(c.title, c.pad, c.pad, c.w - 2 * c.pad, c.titleSize * 1.2f, c.titleSize, 800, p.ink, kui::Left, kui::Display);
    if (!c.sub.empty())
        cv.Text(c.sub, c.pad, c.pad + c.titleSize * 1.2f + 2, c.w - 2 * c.pad, c.subSize * 1.4f, c.subSize, 600, kui::Fade(p.ink, 0.78f), kui::Left, kui::Display);
    to.Stamp(cv, x, y, (c.r >= 0 ? c.r : tiny ? 12 : 28) * scale);
}

void Sprite(kui::Canvas& to, const char* name, float x, float y, float size, const std::vector<Ink>& pal) {
    const char* r = Find(name);
    if (!r) return;
    int w, h;
    Size(r, w, h);
    if (to.mirror > 0) x = to.mirror - x - size;
    const int box = to.P(size), cell = std::max(1, box / std::max(w, h)), X0 = to.P(x) + (box - w * cell) / 2, Y0 = to.P(y) + (box - h * cell) / 2;
    Each(r, [&](int i, int j, char ch) {
        Col c = 0;
        for (const Ink& q : pal)
            if (q.ch == ch || (!c && q.ch == 'a')) c = q.c;
        to.FillPx(X0 + i * cell, Y0 + j * cell, cell, cell, c);
    });
}

const char* Rows(const char* name) { return Find(name); }

std::vector<Ink> SpriteInk(const char* id, bool xmas) {
    const Pal p = Colours(id, St::Ok, xmas);
    return { { 'a', p.a }, { 'b', p.b }, { 'k', p.k }, { 'w', p.w }, { 'g', p.g }, { 'r', p.r }, { 'y', p.y } };
}

}  // namespace gear
