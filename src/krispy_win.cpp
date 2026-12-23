#include "krispy_win.h"

#include <dwmapi.h>
#include <oleacc.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "i18n.h"

namespace kwin {
namespace {

using kui::Canvas;
using kui::Col;
using kui::Tok;

constexpr const wchar_t* kClass = L"KrispyWindow";
constexpr UINT_PTR kScenes = 1, kEvery = 2;
constexpr int kClose = -1, kMin = -2, kMax = -3;
int g_style = 0;

HMODULE Oleacc() {
    static HMODULE h = LoadLibraryExW(L"oleacc.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return h;
}

}  // namespace

void SetStyle(int style) { g_style = style; }
int CurrentStyle() { return g_style; }

// What a screen reader sees of the painted controls: a child for each, on top of what Windows says of the window.
struct Access : IAccessible {
    Window* w;
    IAccessible* std;
    LONG refs = 1;
    Access(Window* win, IAccessible* base) : w(win), std(base) {}
    virtual ~Access() { std->Release(); }
    const Window::Target* Child(const VARIANT& v) const {
        if (!w || v.vt != VT_I4 || v.lVal < 1 || v.lVal > (LONG)w->targets_.size()) return nullptr;
        return &w->targets_[(size_t)v.lVal - 1];
    }
    static VARIANT Int(LONG n) { VARIANT v; VariantInit(&v); v.vt = VT_I4, v.lVal = n; return v; }
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDispatch) || id == __uuidof(IAccessible)) { *out = this, AddRef(); return S_OK; }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
    STDMETHODIMP_(ULONG) Release() override {
        const LONG n = InterlockedDecrement(&refs);
        if (!n) delete this;
        return (ULONG)n;
    }
    STDMETHODIMP GetTypeInfoCount(UINT* n) override { return *n = 0, S_OK; }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override { return E_NOTIMPL; }
    STDMETHODIMP get_accParent(IDispatch** p) override { return std->get_accParent(p); }
    STDMETHODIMP get_accChildCount(long* n) override { return *n = w ? (long)w->targets_.size() : 0, S_OK; }
    STDMETHODIMP get_accChild(VARIANT, IDispatch** p) override { return *p = nullptr, S_FALSE; }
    STDMETHODIMP get_accName(VARIANT v, BSTR* s) override {
        if (const auto* c = Child(v)) return *s = SysAllocString(c->name.c_str()), S_OK;
        return std->get_accName(v, s);
    }
    STDMETHODIMP get_accValue(VARIANT, BSTR* s) override { return *s = nullptr, S_FALSE; }
    STDMETHODIMP get_accDescription(VARIANT, BSTR* s) override { return *s = nullptr, S_FALSE; }
    STDMETHODIMP get_accRole(VARIANT v, VARIANT* r) override {
        const auto* c = Child(v);
        if (!c) return *r = Int(ROLE_SYSTEM_DIALOG), S_OK;
        const LONG roles[] = { ROLE_SYSTEM_PUSHBUTTON, ROLE_SYSTEM_CHECKBUTTON, ROLE_SYSTEM_RADIOBUTTON, ROLE_SYSTEM_PAGETAB, ROLE_SYSTEM_LISTITEM,
                               ROLE_SYSTEM_COMBOBOX, ROLE_SYSTEM_STATICTEXT };
        return *r = Int(roles[(int)c->role]), S_OK;
    }
    STDMETHODIMP get_accState(VARIANT v, VARIANT* r) override {
        const auto* c = Child(v);
        if (!c) return std->get_accState(v, r);
        LONG s = c->role == Role::Text ? STATE_SYSTEM_READONLY : STATE_SYSTEM_FOCUSABLE;
        if (!c->enabled) s |= STATE_SYSTEM_UNAVAILABLE;
        if (c->on) s |= c->role == Role::Check || c->role == Role::Radio ? STATE_SYSTEM_CHECKED : STATE_SYSTEM_SELECTED;
        if (c->id == w->focus) s |= STATE_SYSTEM_FOCUSED;
        return *r = Int(s), S_OK;
    }
    STDMETHODIMP get_accHelp(VARIANT, BSTR* s) override { return *s = nullptr, S_FALSE; }
    STDMETHODIMP get_accHelpTopic(BSTR* s, VARIANT, long*) override { return *s = nullptr, S_FALSE; }
    STDMETHODIMP get_accKeyboardShortcut(VARIANT, BSTR* s) override { return *s = nullptr, S_FALSE; }
    STDMETHODIMP get_accFocus(VARIANT* v) override {
        VariantInit(v);
        if (w) for (size_t i = 0; i < w->targets_.size(); ++i)
            if (w->targets_[i].id == w->focus) { *v = Int((LONG)i + 1); return S_OK; }
        return S_FALSE;
    }
    STDMETHODIMP get_accSelection(VARIANT* v) override { return VariantInit(v), S_FALSE; }
    STDMETHODIMP get_accDefaultAction(VARIANT v, BSTR* s) override { return *s = Child(v) ? SysAllocString(L"Press") : nullptr, S_OK; }
    STDMETHODIMP accSelect(long, VARIANT v) override {
        const auto* c = Child(v);
        if (!c) return S_FALSE;
        return w->Focus(c->id), S_OK;
    }
    STDMETHODIMP accLocation(long* x, long* y, long* cx, long* cy, VARIANT v) override {
        const auto* c = Child(v);
        if (!c) return std->accLocation(x, y, cx, cy, v);
        POINT p{ (LONG)(w->Side(c->x, c->w) * w->k), (LONG)(c->y * w->k) };
        ClientToScreen(w->wnd, &p);
        return *x = p.x, *y = p.y, *cx = (long)(c->w * w->k), *cy = (long)(c->h * w->k), S_OK;
    }
    STDMETHODIMP accNavigate(long, VARIANT, VARIANT* v) override { return VariantInit(v), S_FALSE; }
    STDMETHODIMP accHitTest(long x, long y, VARIANT* v) override {
        if (!w) return S_FALSE;
        POINT p{ x, y };
        ScreenToClient(w->wnd, &p);
        const float px = i18n::Rtl() ? w->W - p.x / w->k : p.x / w->k, py = p.y / w->k;
        for (size_t i = w->targets_.size(); i-- > 0;) {
            const auto& c = w->targets_[i];
            if (px >= c.x && px < c.x + c.w && py >= c.y && py < c.y + c.h) { *v = Int((LONG)i + 1); return S_OK; }
        }
        return std->accHitTest(x, y, v);
    }
    STDMETHODIMP accDoDefaultAction(VARIANT v) override {
        const auto* c = Child(v);
        if (!c || !c->enabled) return S_FALSE;
        PostMessageW(w->wnd, WM_APP + 1, (WPARAM)c->id, 0);
        return S_OK;
    }
    STDMETHODIMP put_accName(VARIANT, BSTR) override { return E_NOTIMPL; }
    STDMETHODIMP put_accValue(VARIANT, BSTR) override { return E_NOTIMPL; }
};

Window::~Window() {
    if (wnd) {
        SetWindowLongPtrW(wnd, GWLP_USERDATA, 0);
        DestroyWindow(wnd);
    }
    delete cv_;
    if (font_) DeleteObject(font_);
    if (brush_) DeleteObject(brush_);
}

float Window::Side(float x, float w) const { return i18n::Rtl() ? W - x - w : x; }

void Window::Fonts() {
    if (font_) DeleteObject(font_);
    if (brush_) DeleteObject(brush_);
    font_ = CreateFontW(-(int)std::lround(14 * k), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text Semibold");
    brush_ = CreateSolidBrush(kui::Ref(t().field));
    for (HWND e : edits_) SendMessageW(e, WM_SETFONT, (WPARAM)font_, TRUE);
}

bool Window::Open(HWND owner, const std::wstring& name, float w, float h, bool app) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!cls) cls = kClass;
    WNDCLASSEXW wc{ sizeof(wc) };
    if (!GetClassInfoExW(inst, cls, &wc)) {
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = Proc, wc.hInstance = inst, wc.lpszClassName = cls;
        wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
        RegisterClassExW(&wc);
    }
    style = g_style, dark = kui::AppsDark(), title = name, app_ = app;
    owner_ = owner && IsWindowVisible(owner) ? owner : nullptr;
    if (!pixel()) bannerH_ = 0;
    banner_.w = w, banner_.h = bannerH_, banner_.r = 0, banner_.xmas = style == kui::kXmas;
    y0 = bar + bannerH_;
    W = w, H = h + bannerH_;
    POINT p{};
    GetCursorPos(&p);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT a = mi.rcWork;
    wnd = CreateWindowExW(app ? WS_EX_APPWINDOW : WS_EX_DLGMODALFRAME, cls, name.c_str(),
                          WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | (app ? WS_MINIMIZEBOX | (fixed ? 0 : WS_MAXIMIZEBOX | WS_THICKFRAME) : 0), a.left, a.top, 10, 10, owner_, nullptr, inst, this);
    if (!wnd) return false;
    W = w, H = h + bannerH_;  // creating it reported another size
    k = GetDpiForWindow(wnd) / 96.0f;
    const float most = std::min((a.right - a.left - 16) / W, (a.bottom - a.top - 16) / H);
    k = std::min(k, std::max(0.6f, most));  // a small screen: all of it still fits
    Fonts();
    const DWORD round = 2;  // DWMWCP_ROUND
    DwmSetWindowAttribute(wnd, 33, &round, sizeof(round));
    const BOOL d = dark || pixel();
    DwmSetWindowAttribute(wnd, 20, &d, sizeof(d));
    const MARGINS m{ 0, 0, 0, 1 };  // keeps the window's shadow
    DwmExtendFrameIntoClientArea(wnd, &m);
    const int cw = (int)std::lround(W * k), ch = (int)std::lround(H * k);
    SetWindowPos(wnd, nullptr, a.left + (a.right - a.left - cw) / 2, a.top + std::max<int>(0, (a.bottom - a.top - ch) / 2), cw, ch, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return true;
}

int Window::Modal() {
    HWND me = wnd, owner = owner_;
    const bool enabled = owner && IsWindowEnabled(owner);
    if (enabled) EnableWindow(owner, FALSE);
    ShowWindow(me, SW_SHOW);
    SetForegroundWindow(me);
    MSG msg{};
    while (wnd && IsWindow(me)) {
        const BOOL code = GetMessageW(&msg, nullptr, 0, 0);
        if (code <= 0) {
            if (!code) PostQuitMessage((int)msg.wParam);
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (enabled) EnableWindow(owner, TRUE), SetForegroundWindow(owner);
    if (wnd) DestroyWindow(wnd);
    kui::Trim();
    return result_;
}

void Window::Close(int result) {
    result_ = result;
    if (owner_ && !IsWindowEnabled(owner_)) EnableWindow(owner_, TRUE);  // before this one goes, so the focus returns there
    if (wnd) DestroyWindow(wnd);
}

void Window::Repaint() {
    dirty_ = true;
    if (wnd) InvalidateRect(wnd, nullptr, FALSE);
}

void Window::Resize(float w, float h) {
    h += bannerH_;
    if (w == W && h == H) return;
    W = w, H = h;
    if (!wnd) return;
    RECT r;
    GetWindowRect(wnd, &r);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi);
    const int cw = (int)std::lround(W * k), ch = (int)std::lround(H * k);
    const LONG top = std::max(mi.rcWork.top, std::min<LONG>(r.top, mi.rcWork.bottom - ch));
    SetWindowPos(wnd, nullptr, r.left, top, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
    Repaint();
}

void Window::Restyle() {
    const float had = bannerH_;
    style = g_style, dark = kui::AppsDark();
    if (!pixel() && had > 0) bannerH_ = 0, H -= had, y0 = bar;
    banner_.xmas = style == kui::kXmas;
    scenes_.clear();
    Fonts();
    if (H * k != 0 && wnd) SetWindowPos(wnd, nullptr, 0, 0, (int)std::lround(W * k), (int)std::lround(H * k), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Repaint();
}

void Window::Hot(int id, float x, float y, float w, float h, const std::wstring& name, Role role, bool enabled, bool on) {
    if (mute) return;
    const float top = y, tall = h;
    if (to_ > from_) {
        const float end = std::max(from_, std::min(y + h, to_));
        y = std::max(from_, std::min(y, to_)), h = std::max(0.0f, end - y);
    }
    targets_.push_back({ id, x, y, w, h, name, role, enabled, on, top, tall });
}

bool Window::Place(int id, float& y, float& h) const {
    for (const Target& g : targets_)
        if (g.id == id) return y = g.top, h = g.tall, true;
    return false;
}

void Window::FocusRing(Canvas& c, int id, float x, float y, float w, float h, float r) {
    if (keys_ && focus == id) c.Ring(x - 3, y - 3, w + 6, h + 6, r + 3, 2, t().sky);
}

float Window::Button(Canvas& c, int id, float x, float y, const std::wstring& label, Look look, bool enabled, float w, float h) {
    if (w <= 0) w = ButtonWidth(c, label);
    const float r = pixel() ? h / 2 : 10.0f;
    Col back = look == Look::Primary ? t().pri : look == Look::Danger ? t().badBg : t().btn;
    const Col ink = look == Look::Primary ? t().priFg : look == Look::Danger ? t().bad : t().fg;
    const float a = enabled ? 1.0f : 0.45f, in = enabled && pressed == id && hover == id ? 0.03f : 0.0f;
    if (look == Look::Danger) c.Box(x, y, w, h, r, t().win);
    c.Box(x + w * in / 2, y + h * in / 2, w * (1 - in), h * (1 - in), r, kui::Fade(back, a));
    if (enabled && hover == id) c.Box(x + w * in / 2, y + h * in / 2, w * (1 - in), h * (1 - in), r, kui::Fade(ink, 0.08f));
    c.Text(label, x + 8, y, w - 16, h, 13, pixel() ? 800 : 700, kui::Fade(ink, a), kui::Center);
    FocusRing(c, id, x, y, w, h, r);
    Hot(id, x, y, w, h, label, Role::Button, enabled);
    return w;
}

float Window::Tab(Canvas& c, int id, float x, float y, const std::wstring& label, bool on) {
    const float w = c.Width(label, 13, 700) + 32, r = pixel() ? 18.0f : 10.0f;
    if (on) c.Box(x, y, w, 36, r, t().pri);
    if (hover == id && !on) c.Box(x, y, w, 36, r, kui::Fade(t().fg, 0.08f));
    c.Text(label, x + 8, y, w - 16, 36, 13, 700, on ? t().priFg : hover == id ? t().fg : t().sub, kui::Center);
    FocusRing(c, id, x, y, w, 36, r);
    Hot(id, x, y, w, 36, label, Role::Tab, true, on);
    return w;
}

void Window::Foot(Canvas& c, float right, float y, const std::vector<Item>& items) {
    float all = -8;
    for (const Item& i : items) all += ButtonWidth(c, i.label) + 8;
    float x = right - all;
    for (const Item& i : items) x += Button(c, i.id, x, y, i.label, i.look, i.enabled) + 8;
}

void Window::Field(Canvas& c, float x, float y, float w, float h, bool bad, bool focused) {
    const float r = pixel() ? 10.0f : 8.0f;
    c.Box(x, y, w, h, r, t().field);
    c.Ring(x, y, w, h, r, focused && !bad ? 1.5f : 1.0f, bad ? t().bad : focused ? t().sky : t().track);
}

void Window::Drop(Canvas& c, int id, float x, float y, float w, const std::wstring& value, const std::wstring& name, bool enabled, float h) {
    Field(c, x, y, w, h, false, keys_ && focus == id);
    if (hover == id && enabled) c.Box(x, y, w, h, pixel() ? 10.0f : 8.0f, kui::Fade(t().fg, 0.05f));
    c.Text(value, x + 12, y, w - 44, h, 13, pixel() ? 700 : 600, enabled ? t().fg : t().off);
    c.Icon("down", x + w - 26, y + h / 2 - 7, 14, enabled ? t().fg : t().off, pixel() ? 3.0f : 2.0f);
    Hot(id, x, y, w, h, name + L": " + value, Role::Combo, enabled);
}

void Window::Check(Canvas& c, float x, float y, bool on) {
    c.Box(x, y, 20, 20, pixel() ? 0.0f : 6.0f, on ? t().good : t().track);
    if (!on) return;
    if (pixel()) gear::Sprite(c, "check", x + 3, y + 3, 14, { { 'a', t().priFg } });
    else c.Icon("check", x + 3, y + 3, 14, t().priFg, 3.2f);
}

float Window::Keycap(Canvas& c, const std::wstring& keys, float x, float y, float h) {
    const float w = c.Width(keys, 12, pixel() ? 800 : 700) + 16, top = y + (h - 22) / 2;
    if (pixel()) c.Box(x, top + 3, w, 22, 4, t().line);
    c.Box(x, top, w, 22, pixel() ? 4.0f : 6.0f, t().track);
    c.Text(keys, x + 8, top, 0, 22, 12, pixel() ? 800 : 700, t().fg);
    return w;
}

void Window::Chip(Canvas& c, const char* icon, float x, float y, Col ink, Col back) {
    if (!pixel()) {
        c.Box(x, y, 48, 48, 12, back);
        c.Icon(icon, x + 11, y + 11, 26, ink);
        return;
    }
    c.Box(x, y, 56, 56, 14, back);
    gear::Sprite(c, icon, x + 12, y + 12, 32, { { 'a', ink } });
}

void Window::Scene(Canvas& c, int key, float x, float y, float scale, const gear::Cfg& cfg, std::function<void(Canvas&)> over, float show) {
    Moving& m = scenes_[key];
    m.cfg = cfg, m.x = x, m.y = y, m.scale = scale, m.over = std::move(over), m.show = show, m.seen = true;
    m.cfg.xmas = style == kui::kXmas;
    if (show > 0) c.Clip(x, y, cfg.w * scale, show);
    gear::Draw(c, x, y, scale, m.cfg, m.state);
    if (show > 0) c.Unclip();
    if (m.over) m.over(c);
}

void Window::Patch(float x, float y, float w, float h, const std::function<void(Canvas&)>& draw) {
    if (dirty_ || !cv_ || !wnd) return;
    const bool was = mute;
    mute = true;  // its controls are known from the last Paint
    draw(*cv_);
    mute = was;
    const int X = (int)std::floor(Side(x, w) * k), Y = (int)std::floor(y * k), cw = (int)std::ceil(w * k) + 1, ch = (int)std::ceil(h * k) + 1;
    GdiFlush();
    HDC dc = GetDC(wnd);
    BitBlt(dc, X, Y, cw, ch, cv_->dc, X, Y, SRCCOPY);
    ReleaseDC(wnd, dc);
}

HWND Window::Edit(int id, const std::wstring& text, int limit, const std::wstring& cue, bool number) {
    HWND e = CreateWindowExW(i18n::Rtl() ? WS_EX_RTLREADING | WS_EX_RIGHT : 0, L"EDIT", text.c_str(), WS_CHILD | ES_AUTOHSCROLL, 0, 0, (int)(300 * k), (int)(20 * k), wnd,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (!e) return nullptr;
    (void)number;
    SendMessageW(e, WM_SETFONT, (WPARAM)font_, FALSE);
    SendMessageW(e, EM_SETLIMITTEXT, (WPARAM)limit, 0);
    if (!cue.empty()) SendMessageW(e, 0x1501 /* EM_SETCUEBANNER */, TRUE, (LPARAM)cue.c_str());
    edits_.push_back(e);
    // Tab, Enter and Esc belong to the window around it.
    SetPropW(e, L"kwin", (HANDLE)GetWindowLongPtrW(e, GWLP_WNDPROC));
    SetWindowLongPtrW(e, GWLP_WNDPROC, (LONG_PTR)(WNDPROC)[](HWND h, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        const auto old = (WNDPROC)GetPropW(h, L"kwin");
        if (msg == WM_KEYDOWN && (wp == VK_TAB || wp == VK_RETURN || wp == VK_ESCAPE)) return SendMessageW(GetParent(h), msg, wp, lp);
        if (msg == WM_CHAR && (wp == L'\t' || wp == L'\r' || wp == 27)) return 0;
        if (msg == WM_KEYDOWN && wp == 'A' && GetKeyState(VK_CONTROL) < 0) return SendMessageW(h, EM_SETSEL, 0, -1);
        if (msg == WM_MOUSEWHEEL) return SendMessageW(GetParent(h), msg, wp, lp);
        if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) PostMessageW(GetParent(h), WM_APP + 2, 0, 0);
        if (msg == WM_NCDESTROY) RemovePropW(h, L"kwin");
        return CallWindowProcW(old, h, msg, wp, lp);
    });
    return e;
}

void Window::PlaceEdit(HWND edit, float x, float y, float w, float h) {
    TEXTMETRICW tm{};
    HDC dc = GetDC(edit);
    HGDIOBJ old = SelectObject(dc, font_);
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(edit, dc);
    const int eh = std::max<int>(tm.tmHeight, 8);
    const RECT now = [&] { RECT r; GetWindowRect(edit, &r); MapWindowPoints(nullptr, wnd, (POINT*)&r, 2); return r; }();
    const int X = (int)std::lround(Side(x, w) * k), Y = (int)std::lround((y + h / 2) * k) - eh / 2, cw = (int)std::lround(w * k);
    if (now.left != X || now.top != Y || now.right - now.left != cw || now.bottom - now.top != eh || !(GetWindowLongW(edit, GWL_STYLE) & WS_VISIBLE))
        SetWindowPos(edit, nullptr, X, Y, cw, eh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

std::wstring Window::TextOf(HWND edit) {
    std::wstring s((size_t)GetWindowTextLengthW(edit) + 1, 0);
    s.resize((size_t)GetWindowTextW(edit, s.data(), (int)s.size()));
    return s;
}

void Window::Every(unsigned ms) {
    if (ms) SetTimer(wnd, kEvery, ms, nullptr);
    else KillTimer(wnd, kEvery);
}

void Window::Tools(Canvas& c) {
    const float y = bannerH_ + (bar - 28) / 2;
    const auto tool = [&](int id, const char* name, float x, const std::wstring& say) {
        if (hover == id) c.Box(x, y, 28, 28, pixel() ? 0.0f : 8.0f, kui::Fade(t().fg, pressed == id ? 0.18f : 0.10f));
        c.Icon(name, x + 6, y + 6, 16, hover == id ? t().fg : t().sub);
        FocusRing(c, id, x + 2, y + 2, 24, 24, 6);
        Hot(id, x, y, 28, 28, say);
    };
    if (app_) {
        tool(kMin, "min", W - (fixed ? 70 : 104), T(L"Minimize"));
        if (!fixed) tool(kMax, "max", W - 70, IsZoomed(wnd) ? T(L"Restore") : T(L"Maximize"));
    }
    tool(kClose, "x", W - 36, T(L"Close"));
}

void Window::Draw() {
    const int cw = (int)std::lround(W * k), ch = (int)std::lround(H * k);
    if (!cv_ || cv_->w != cw || cv_->h != ch || cv_->k != k) {
        delete cv_;
        cv_ = new Canvas(cw, ch, k);
    }
    Canvas& c = *cv_;
    c.mirror = i18n::Rtl() ? W : 0;
    targets_.clear();
    from_ = to_ = 0;
    for (auto& [key, m] : scenes_) m.seen = false;
    c.Clear(t().win);
    if (bannerH_ > 0) Scene(c, -1, 0, 0, 1, banner_);
    if (!bare) {
        static HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0);
        if (icon) c.Hicon(icon, 18, bannerH_ + 13, 18);
        c.Text(title, 46, bannerH_, W - 46 - (app_ ? 128 : 50), bar, 13, 600, t().fg);
    }
    Paint(c);
    if (!bare) Tools(c);
    for (auto i = scenes_.begin(); i != scenes_.end();) i = i->second.seen ? std::next(i) : scenes_.erase(i);
    if (targets_.size() && focus) {
        bool there = false;
        for (const auto& g : targets_) there |= g.id == focus;
        if (!there) focus = 0;
    }
    dirty_ = false;
    SceneTimer();
}

void Window::SceneTimer() {
    if (scenes_.empty() || kui::MotionOff() || IsIconic(wnd)) { KillTimer(wnd, kScenes); return; }
    unsigned ms = 1000;
    for (const auto& [key, m] : scenes_) ms = std::min(ms, gear::Interval(m.state, m.cfg));
    SetTimer(wnd, kScenes, std::max(80u, ms), nullptr);
}

void Window::StepScenes() {
    if (dirty_ || !cv_) return;
    const ULONGLONG now = GetTickCount64();
    for (auto& [key, m] : scenes_) {
        const unsigned every = gear::Interval(m.state, m.cfg);
        if (m.at && now - m.at + 20 < every) continue;
        gear::Step(m.state, m.cfg, m.at ? std::min(0.25f, (now - m.at) / 1000.0f) : 0.08f);
        m.at = now;
        const float w = m.cfg.w * m.scale, h = m.show > 0 ? m.show : m.cfg.h * m.scale;
        Patch(m.x, m.y, w, h, [&](Canvas& c) {
            if (m.show > 0) c.Clip(m.x, m.y, w, h);
            gear::Draw(c, m.x, m.y, m.scale, m.cfg, m.state);
            if (m.show > 0) c.Unclip();
            if (m.over) m.over(c);
        });
    }
    SceneTimer();
}

int Window::At(float x, float y) const {
    for (size_t i = targets_.size(); i-- > 0;) {
        const Target& g = targets_[i];
        if (g.role != Role::Text && x >= g.x && x < g.x + g.w && y >= g.y && y < g.y + g.h) return g.enabled ? g.id : 0;
    }
    return 0;
}

void Window::Move(LPARAM lp) {
    mx = GET_X_LPARAM(lp) / k, my = GET_Y_LPARAM(lp) / k;
    if (i18n::Rtl()) mx = W - mx;
    if (!over_) {
        TRACKMOUSEEVENT e{ sizeof(e), TME_LEAVE, wnd, 0 };
        TrackMouseEvent(&e);
        over_ = true;
    }
    for (auto& [key, m] : scenes_) {
        const float x = (mx - m.x) / m.scale, y = (my - m.y) / m.scale;
        if (x >= 0 && y >= 0 && x < m.cfg.w && y < m.cfg.h) {
            if (!m.state.hot) m.state.hot = true, SceneTimer();
            gear::Point(m.state, m.cfg, x, y);
        } else if (m.state.hot) m.state.hot = false, gear::Leave(m.state);
    }
    const int at = At(mx, my);
    if (at != hover) hover = at, Repaint();
    Moved();
}

void Window::NextFocus(int dir) {
    // The edit boxes come first, then the painted controls in the order they were painted.
    std::vector<int> ids;
    for (const auto& g : targets_)
        if (g.enabled && g.role != Role::Text) ids.push_back(g.id);
    const HWND f = GetFocus();
    int at = -1;
    std::vector<HWND> boxes;
    for (HWND e : edits_)
        if (IsWindowVisible(e)) boxes.push_back(e);
    const int n = (int)(boxes.size() + ids.size());
    for (size_t i = 0; i < boxes.size(); ++i) if (boxes[i] == f) at = (int)i;
    if (at < 0) for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == focus) at = (int)(boxes.size() + i);
    if (!n) return;
    at = at < 0 ? (dir > 0 ? 0 : n - 1) : (at + dir + n) % n;
    keys_ = true;
    if (at < (int)boxes.size()) focus = 0, SetFocus(boxes[(size_t)at]), SendMessageW(boxes[(size_t)at], EM_SETSEL, 0, -1);
    else {
        focus = ids[(size_t)at - boxes.size()], SetFocus(wnd);
        for (size_t i = 0; i < targets_.size(); ++i)
            if (targets_[i].id == focus) NotifyWinEvent(EVENT_OBJECT_FOCUS, wnd, OBJID_CLIENT, (LONG)i + 1);
        Focused(focus);
    }
    Repaint();
}

LRESULT CALLBACK Window::Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* w = (Window*)((CREATESTRUCTW*)lp)->lpCreateParams;
        w->wnd = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
    }
    auto* w = (Window*)GetWindowLongPtrW(h, GWLP_USERDATA);
    return w ? w->On(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT Window::On(UINT msg, WPARAM wp, LPARAM lp) {
    if (LRESULT result; Message(msg, wp, lp, result)) return result;
    switch (msg) {
        case WM_NCCALCSIZE:
            if (!wp) break;
            if (IsZoomed(wnd)) {  // its frame lies outside the screen
                MONITORINFO mi{ sizeof(mi) };
                GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi);
                ((NCCALCSIZE_PARAMS*)lp)->rgrc[0] = mi.rcWork;
            }
            return 0;
        case WM_GETMINMAXINFO:
            if (minW_ > 0) ((MINMAXINFO*)lp)->ptMinTrackSize = { (LONG)(minW_ * k), (LONG)(minH_ * k) };
            return 0;
        case WM_NCACTIVATE: return DefWindowProcW(wnd, msg, wp, -1);
        case WM_NCPAINT: break;
        case WM_NCHITTEST: {
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(wnd, &p);
            if (app_ && !fixed && !IsZoomed(wnd)) {
                RECT r;
                GetClientRect(wnd, &r);
                const int e = std::max(4, (int)(6 * k));
                const int col = p.x < e ? 0 : p.x >= r.right - e ? 2 : 1, row = p.y < e ? 0 : p.y >= r.bottom - e ? 2 : 1;
                static const LRESULT hit[3][3] = { { HTTOPLEFT, HTTOP, HTTOPRIGHT }, { HTLEFT, HTCLIENT, HTRIGHT }, { HTBOTTOMLEFT, HTBOTTOM, HTBOTTOMRIGHT } };
                if (hit[row][col] != HTCLIENT) return hit[row][col];
            }
            const float x = i18n::Rtl() ? W - p.x / k : p.x / k, y = p.y / k;
            return y >= bannerH_ && y < bannerH_ + bar && !At(x, y) ? HTCAPTION : HTCLIENT;
        }
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(wnd, &ps);
            if (dirty_ || !cv_) Draw();
            cv_->Blit(dc, 0, 0);
            EndPaint(wnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (wp == kScenes) StepScenes();
            else if (wp == kEvery) Tick();
            return 0;
        case WM_MOUSEMOVE: Move(lp); return 0;
        case WM_MOUSELEAVE:
            over_ = false, mx = my = -1;
            for (auto& [key, m] : scenes_) m.state.hot = false, gear::Leave(m.state);
            if (hover) hover = 0, Repaint();
            Moved();
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            Move(lp);
            SetFocus(wnd);
            keys_ = false, pressed = hover;
            if (hover > 0) focus = hover;
            SetCapture(wnd);
            for (auto& [key, m] : scenes_) {
                const float x = (mx - m.x) / m.scale, y = (my - m.y) / m.scale;
                if (x >= 0 && y >= 0 && x < m.cfg.w && y < m.cfg.h) gear::Splash(m.state, m.cfg, x, y);
            }
            Repaint();
            return 0;
        }
        case WM_LBUTTONUP: {
            const int id = pressed;  // before the capture goes: that forgets it
            pressed = 0;
            if (GetCapture() == wnd) ReleaseCapture();
            Move(lp);
            Repaint();
            if (id && id == hover) PostMessageW(wnd, WM_APP + 1, (WPARAM)id, 0);
            return 0;
        }
        case WM_CAPTURECHANGED: if (pressed) pressed = 0, Repaint(); return 0;
        case WM_APP + 1:
            if ((int)wp == kClose) SendMessageW(wnd, WM_CLOSE, 0, 0);
            else if ((int)wp == kMin) ShowWindow(wnd, SW_MINIMIZE);
            else if ((int)wp == kMax) ShowWindow(wnd, IsZoomed(wnd) ? SW_RESTORE : SW_MAXIMIZE);
            else if (wp) Click((int)wp);
            return 0;
        case WM_APP + 2: Repaint(); return 0;
        case WM_MOUSEWHEEL: Wheel(-GET_WHEEL_DELTA_WPARAM(wp) / 120.0f * 60); return 0;
        case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if (Key(wp)) return 0;
            if (msg == WM_SYSKEYDOWN) break;
            if (wp == VK_TAB) NextFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
            else if (wp == VK_ESCAPE) SendMessageW(wnd, WM_CLOSE, 0, 0);
            else if (wp == VK_SPACE && focus) PostMessageW(wnd, WM_APP + 1, (WPARAM)focus, 0);
            else if (wp == VK_RETURN) {
                const int id = keys_ && focus && GetFocus() == wnd ? focus : Default();
                if (id) PostMessageW(wnd, WM_APP + 1, (WPARAM)id, 0);
            }
            return 0;
        case WM_COMMAND: if (HIWORD(wp) == EN_CHANGE) Edited(LOWORD(wp)); return 0;
        case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
            SetTextColor((HDC)wp, kui::Ref(t().fg));
            SetBkColor((HDC)wp, kui::Ref(t().field));
            return (LRESULT)brush_;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) { KillTimer(wnd, kScenes); return 0; }
            if (app_ && LOWORD(lp) > 10) W = LOWORD(lp) / k, H = HIWORD(lp) / k, banner_.w = W;
            Repaint();
            return 0;
        case WM_DPICHANGED: {
            const RECT* r = (const RECT*)lp;
            k = HIWORD(wp) / 96.0f;
            Fonts();
            SetWindowPos(wnd, nullptr, r->left, r->top, (int)std::lround(W * k), (int)std::lround(H * k), SWP_NOZORDER | SWP_NOACTIVATE);
            Repaint();
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (lp && !wcscmp((const wchar_t*)lp, L"ImmersiveColorSet") && dark != kui::AppsDark()) Restyle();
            return 0;
        case WM_GETOBJECT:
            if ((LONG)lp == OBJID_CLIENT && Oleacc()) {
                static const auto make = (decltype(&CreateStdAccessibleObject))(void*)GetProcAddress(Oleacc(), "CreateStdAccessibleObject");
                static const auto give = (decltype(&LresultFromObject))(void*)GetProcAddress(Oleacc(), "LresultFromObject");
                IAccessible* base = nullptr;
                if (!make || !give || FAILED(make(wnd, OBJID_CLIENT, __uuidof(IAccessible), (void**)&base)) || !base) break;
                if (dirty_ || !cv_) Draw();
                Access* a = new Access(this, base);
                access_.push_back(a);
                return give(__uuidof(IAccessible), wp, a);
            }
            break;
        case WM_CLOSE: Close(0); return 0;
        case WM_NCDESTROY:
            for (Access* a : access_) a->w = nullptr, a->Release();
            access_.clear();
            SetWindowLongPtrW(wnd, GWLP_USERDATA, 0);
            wnd = nullptr;
            edits_.clear();
            Closed();  // may delete this
            return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

#ifdef KRISPY_SHOTS
void Window::Shot(const wchar_t* path) {
    Draw();
    cv_->Save(path);
}
#endif

// ---- the small dialogs ----

namespace {

constexpr float kDialog = 380;

class Question : public Window {
public:
    std::wstring text;
    const char* icon = "warn";
    bool ask = false, danger = true;
    void Paint(Canvas& c) override {
        const float art = pixel() ? 56 : 48, x = 20 + art + 14, w = W - x - 20;
        const float th = c.Para(text, 0, 0, w, 14, 20, 400, 0), h = std::max(art, th), top = y0 + 8;
        const float all = kBar + 8 + h + 12 + 8 + 36 + 20;
        Chip(c, icon, 20, top + (h - art) / 2, ask && !danger ? t().sky : t().bad, ask && !danger ? t().skyBg : t().badBg);
        c.Para(text, x, top + (h - th) / 2, w, 14, 20, 400, t().fg);
        Hot(900, x, top, w, h, text, Role::Text);
        if (ask) Foot(c, W - 20, top + h + 20, { { 2, T(L"No") }, { 1, T(L"Yes"), danger ? Look::Danger : Look::Primary } });
        else Foot(c, W - 20, top + h + 20, { { 1, T(L"OK"), Look::Primary } });
        Resize(W, all);
    }
    void Click(int id) override { Close(id == 1); }
    int Default() override { return ask && danger ? 2 : 1; }
    void Show(HWND owner, const std::wstring& name) {
        gear::Cfg g;
        g.id = "device", g.v = 30, g.st = gear::St::Asleep, g.noValue = true, g.live = true, g.sx = kDialog / 4 * 0.8f;
        Banner(g, 56);
        // Its height depends on how the text wraps.
        const bool px = CurrentStyle() != kui::kClassic;
        const float art = px ? 56.0f : 48.0f;
        Canvas m(1, 1, 1);
        Open(owner, name, kDialog, kBar + 8 + std::max(art, m.Para(text, 0, 0, kDialog - art - 54, 14, 20, 400, 0)) + 76);
    }
};

class Line : public Window {
public:
    std::wstring label, value, wrong;
    std::function<std::wstring(const std::wstring&)> check;
    HWND edit = nullptr;
    void Setup(const gear::Cfg& g) { Banner(g); }
    HWND Make(const std::wstring& v, int limit) { return Edit(100, v, limit); }
    float Tall() {
        Canvas m(1, 1, 1);
        return kBar + 8 + m.Para(label, 0, 0, kDialog - 40, 13, 18, 400, 0) + 12 + 36 + (wrong.empty() ? 0 : 28) + 20 + 36 + 20;
    }
    void Paint(Canvas& c) override {
        float y = y0 + 8;
        y += c.Para(label, 20, y, W - 40, 13, 18, 400, t().fg) + 12;
        Field(c, 20, y, W - 40, 36, !wrong.empty(), GetFocus() == edit);
        if (edit) PlaceEdit(edit, 32, y, W - 64, 36);
        y += 36;
        if (!wrong.empty()) {
            c.Icon("warn", 20, y + 12, 14, t().bad);
            c.Text(wrong, 40, y + 10, W - 60, 18, 12, 400, t().bad);
            Hot(900, 20, y + 10, W - 40, 18, wrong, Role::Text);
            y += 28;
        }
        Foot(c, W - 20, y + 20, { { 2, T(L"Cancel") }, { 1, T(L"Save"), Look::Primary } });
    }
    void Edited(int) override { if (!wrong.empty()) wrong.clear(), Resize(W, Tall()), Repaint(); }
    void Click(int id) override {
        if (id != 1) { Close(0); return; }
        value = TextOf(edit);
        wrong = check ? check(value) : L"";
        if (wrong.empty()) { Close(1); return; }
        Resize(W, Tall());
        SetFocus(edit);
        Repaint();
    }
    int Default() override { return 1; }
};

}  // namespace

bool Ask(HWND owner, const std::wstring& title, const std::wstring& text, const char* icon, bool danger) {
    Question q;
    q.text = text, q.icon = icon, q.ask = true, q.danger = danger;
    q.Show(owner, title);
    return q.Modal() == 1;
}

void Say(HWND owner, const std::wstring& title, const std::wstring& text, const char* icon) {
    Question q;
    q.text = text, q.icon = icon;
    q.Show(owner, title);
    q.Modal();
}

bool Prompt(HWND owner, const std::wstring& title, const std::wstring& label, const std::wstring& value, int limit,
            const std::function<std::wstring(const std::wstring&)>& check, std::wstring& result, const char* scene) {
    Line l;
    l.label = label, l.check = check;
    gear::Cfg g;
    g.id = scene, g.v = 72, g.noValue = true, g.live = true, g.sx = kDialog / 4 * 0.8f;
    l.Setup(g);
    if (!l.Open(owner, title, kDialog, l.Tall())) return false;
    l.edit = l.Make(value, limit);
    SetFocus(l.edit);
    SendMessageW(l.edit, EM_SETSEL, 0, -1);
    if (l.Modal() != 1) return false;
    result = l.value;
    return true;
}

}  // namespace kwin
