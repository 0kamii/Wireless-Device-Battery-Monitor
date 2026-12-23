#pragma once
// What the Christmas tree and the string lights share (src/xmas_tree.cpp, src/xmas_lights.cpp): their
// settings, their place in the window stack, the screen's DPI and the glow brush. Header-only, internal to those two.
#include <windows.h>

#include <d2d1.h>

namespace xmas_common {

constexpr const wchar_t* kSettingsKey = L"Software\\WirelessBattery";

// Settings: HKCU\Software\WirelessBattery, shared with the other Krispy apps.
inline DWORD Load(const wchar_t* name, DWORD def) {
    DWORD v = def, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS) v = def;
    return v;
}
inline void Save(const wchar_t* name, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name, REG_DWORD, &v, sizeof(v));
}

// The top-level window that holds the desktop icons (Progman, or a WorkerW on some versions of Windows).
inline HWND DesktopHost() {
    HWND found = nullptr;
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        if (!FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;
        *reinterpret_cast<HWND*>(p) = w;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found ? found : FindWindowW(L"Progman", nullptr);
}

// Always on top: above everything. Otherwise on the desktop, just above the icons and below every app, so that
// being shown (a new window goes on top), taken over by another app or used never leaves it over your apps.
inline void Settle(HWND wnd, bool top) {
    if (top) {
        SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    if (GetWindowLongW(wnd, GWL_EXSTYLE) & WS_EX_TOPMOST)
        SetWindowPos(wnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    HWND desk = DesktopHost();
    if (!desk) return;
    HWND above = GetWindow(desk, GW_HWNDPREV);
    if (above == wnd) return;
    // Right below the window above the desktop; if that one is always on top, there is no app to stay under.
    HWND after = (above && !(GetWindowLongW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) ? above : HWND_TOP;
    SetWindowPos(wnd, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

inline UINT MonitorDpi(HMONITOR mon) {
    UINT dpiX = 96, dpiY = 96;
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static HMODULE sh = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (sh)
        if (auto f = (GetDpiForMonitorFn)(void*)GetProcAddress(sh, "GetDpiForMonitor")) f(mon, 0, &dpiX, &dpiY);
    return dpiX ? dpiX : 96;
}

// A soft round glow of one colour: opaque-ish in the middle, gone at radius 1 (set centre and radius when drawing).
inline ID2D1RadialGradientBrush* MakeGlow(ID2D1RenderTarget* rt, float r, float g, float b) {
    D2D1_GRADIENT_STOP stops[] = { { 0.0f, D2D1::ColorF(r, g, b, 0.9f) }, { 0.35f, D2D1::ColorF(r, g, b, 0.45f) },
                                   { 1.0f, D2D1::ColorF(r, g, b, 0.0f) } };
    ID2D1GradientStopCollection* coll = nullptr;
    ID2D1RadialGradientBrush* brush = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 3, &coll))) {
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(), D2D1::Point2F(), 1, 1), coll, &brush);
        coll->Release();
    }
    return brush;
}

}  // namespace xmas_common
