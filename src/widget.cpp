#include "widget.h"

#include <cctype>
#include <cstdlib>
#include <iterator>
#include "myfinder_layout.h"
#include "../native/composition_surface.h"
#include "../native/finder_order_guard.h"

#include "i18n.h"
#include "strip_view.h"

#include <shellapi.h>
#include <uiautomation.h>
#include <algorithm>
#include <climits>
#include <cmath>

namespace widget {
// ReadTaskbar(), optionally leaving out the battery strips themselves (to place one of them).
bool ReadBar(HWND bar, strip_place::Taskbar& out, bool withStrips);
void ApplyLeftSpot();
}

namespace {

HWND g_wnd, g_taskbar, g_notify, g_rebar;
constexpr wchar_t kXamlBridge[] = L"Windows.UI.Composition.DesktopWindowContentBridge";
bool g_beforeXaml = false;  // the taskbar had no XAML content when the strip was made (Windows 10, or 11 still starting)
bool g_chartOn = true;  // the hover card's 24-hour chart (menu option)
UINT g_clickMsg, g_hoverMsg;
bool g_light, g_hover;
int g_look;          // kui::Style: Classic, Pixel or Christmas
int g_hoverItem = -1;  // device under the mouse
bool g_background;  // opaque rounded plate behind the text, for transparent / restyled taskbars
bool g_showPercentSign = true;  // '%' after numeric levels (menu option, PR #1386)
widget::Style g_style = widget::Style::Icon;  // icon + %, compact (icon above %, PR #525) or ring (PR #110)
bool g_small = false;           // icons and numbers in the size of version 1.1.4 (option)
bool g_showLevelBar = false;    // thin level bar under numeric levels in Icon style (menu option)
bool g_animateCharging;  // charging icons fill green in a loop (menu option, PR #2463)
bool g_connectionIcons;  // wireless mark after 2.4 GHz devices' levels (menu option, PR #2277)
bool g_vertical;    // the primary taskbar is docked left or right: one block per device, stacked (PR #321)
bool g_makeRoom = true;  // step past other apps' widgets in the taskbar instead of covering them
widget::VerticalPlace g_place = widget::VerticalPlace::Auto;  // where the column sits on such a taskbar (menu option)
bool g_farLeft;     // at the left end of the taskbar instead of next to the clock (menu option)
bool g_beforeApps;  // just left of Start / the first task button, centred taskbar (menu option, PR #760)
bool g_afterApps;   // just right of the last task button ("next to the icons", menu option)
int g_heightOffset; // content moved up (-) or down (+) on a horizontal taskbar, DPI-independent pixels (menu option)
bool g_ringWhenCrowded = true;  // switch to the narrower ring style while the strip would cover task buttons
bool g_autoRing;    // that switch is in effect right now
int g_fullWidth;    // the strip's width in its chosen style, from the last paint without the automatic ring
std::vector<WidgetItem> g_items;
std::wstring g_tipText;
RECT g_lastTray{}, g_lastBar{}, g_lastWidgets{};
int g_lastW = -1, g_lastDpi = 0, g_lastLeft = -1;
// Drag to move: hold the left button on a strip (the main one or another monitor's copy) and drop it anywhere on
// any taskbar. A copy of the strip follows the mouse (the strip itself is a child of its taskbar and can't leave
// it). The drop is saved as WidgetAlong: where along the bar its centre sits (strip_place::AlongFraction), used on
// every taskbar that shows the strip; it snaps to the nearest free spot there. Dropped on another monitor's
// taskbar, the strip moves to that monitor (WidgetMonitor). The menu's position options clear WidgetAlong.
int g_anchorLeft = -1;   // where the strip goes with no offset (taskbar client x), from the last Reposition
bool g_pressed = false, g_dragging = false;
POINT g_pressAt{};
int g_grabDx = 0, g_grabDy = 0;
HWND g_ghost;            // the copy that follows the mouse
HWND g_dragBar;          // taskbar the dragged strip sits on
HWND g_overBar;          // the taskbar the copy is held on (the last one the mouse was over)
bool g_dragVertical;     // ... and whether that bar is vertical
int g_dragLen;           // the strip's size along that bar
double g_grabFrac;       // where along the strip it was grabbed (0..1)
int g_along = -2;        // WidgetAlong: 0..10000, -1 = none (the menu's placement), -2 = not read yet
const wchar_t* kSettingsKey = L"Software\\WirelessBattery";

int LoadAlong() {
    if (g_along == -2) {
        DWORD v = 0, sz = sizeof(v);
        g_along = RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetAlong", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS
                      ? (int)std::min<DWORD>(v, 10000) : -1;
    }
    return g_along;
}
void SaveAlong(int v) {
    g_along = v;
    DWORD d = (DWORD)v;
    if (v >= 0) RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetAlong", REG_DWORD, &d, sizeof(d));
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetAlong");
}
SIZE g_size{};
SIZE g_paintedBarClient{};
bool g_painted = false;
HINSTANCE g_inst;
// MyDockFinder host (experimental, PR #251): the strip is a separate composited popup that follows
// the first MyFinder bar, left of its system indicators.
bool g_myFinder = false;
CompositionSurface g_composition;
FinderOrderGuard g_orderGuard;
bool g_compositionReady = false;
ULONGLONG g_lastValidFinderPlacement = 0;

// Copies of the strip on secondary-monitor taskbars (Shell_SecondaryTrayWnd), so the levels stay visible
// while a game runs fullscreen on the main screen. Same drawing, same click and tooltip; each one sits
// left of its taskbar's clock. The primary strip above is unchanged, and with one monitor none exist.
struct Mirror {
    HWND bar = nullptr, wnd = nullptr;
    bool hover = false;
    bool painted = false;
    SIZE size{};
    int dpi = 0;
    int lastLeft = INT_MIN;  // client x it was last placed at; INT_MIN = not placed (hidden)
    std::vector<RECT> itemRects;  // each device's area in this strip (for the hover card)
};
std::vector<Mirror> g_mirrors;
// Floating on the desktop (WidgetFloat): Ctrl+drag a strip off the taskbar. One always-on-top popup on a plate
// replaces the taskbar strips (they hide); dragging it onto a taskbar docks it again, as do the menu's placements.
bool g_floatMode = false, g_floatLoaded = false;
HWND g_float;
SIZE g_floatSize{};
std::vector<RECT> g_floatRects;
bool g_floatHover = false;
int g_floatFx = 10000, g_floatFy = 10000;  // where in its monitor's work area (strip_place::FloatRect); bottom right
std::wstring g_floatMonitor;              // that monitor's id (MonitorIdOf); empty = the main one
bool g_dragFloat = false;                 // the floating strip itself is being dragged
// Which taskbars show the strip: "all", "main", or one monitor's id (MonitorId), e.g. only monitor 3.
// With one monitor chosen, the primary strip is hidden; if that monitor is not connected, the primary
// strip is shown instead so the levels never disappear.
std::wstring g_choice = L"all";
bool g_primaryHidden = false;
HWND g_dpiBar;  // while a mirror is painted or placed, Px() uses its taskbar's DPI

const wchar_t* kClass = L"WirelessBatteryWidget";
const wchar_t* kBridgeClass = L"Windows.UI.Composition.DesktopWindowContentBridge";

// Ask MyFinder to render its own bar, excluding our separate popup. No desktop pixels, files or
// network are involved. Keep the potentially blocking PrintWindow call off our UI thread.
SRWLOCK g_finderLock = SRWLOCK_INIT;
HWND g_finderHost = nullptr, g_finderResultHost = nullptr;
RECT g_finderRect{};
int g_finderEdge = -1;
myfinder::Foreground g_finderForeground = myfinder::Foreground::Unknown;
ULONGLONG g_finderUpdated = 0;
HANDLE g_finderWake = nullptr;
bool FinderAboveStrip() {
    for (HWND window = GetWindow(g_wnd, GW_HWNDPREV); window; window = GetWindow(window, GW_HWNDPREV))
        if (window == g_taskbar) return true;
    return false;
}

HWINEVENTHOOK g_finderOrderHook = nullptr, g_finderForegroundHook = nullptr;
bool g_finderOrderQueued = false;

void CALLBACK FinderOrderEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (!g_myFinder || !g_wnd || !g_taskbar || g_finderOrderQueued || !FinderAboveStrip()) return;
    g_finderOrderQueued = true;
    HWND above = GetWindow(g_taskbar, GW_HWNDPREV);
    const bool top = (GetWindowLongPtrW(g_taskbar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (!above || ((GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) != top)
        above = top ? HWND_TOPMOST : HWND_TOP;
    SetWindowPos(g_wnd, above, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
    g_finderOrderQueued = false;
}

DWORD WINAPI FinderLayoutThread(LPVOID) {
    DWORD interval = 350;
    ULONGLONG activeUntil = 0;
    for (;;) {
        WaitForSingleObject(g_finderWake, interval);
        interval = 350;
        AcquireSRWLockShared(&g_finderLock);
        HWND host = g_finderHost;
        ReleaseSRWLockShared(&g_finderLock);
        if (!host || !IsWindow(host) || !IsWindowVisible(host)) continue;
        RECT rect{};
        if (!GetWindowRect(host, &rect)) continue;
        POINT cursor{};
        const auto now = GetTickCount64();
        if (GetCursorPos(&cursor) && PtInRect(&rect, cursor)) activeUntil = now + 1000;
        if (now < activeUntil) interval = 100;
        int w = rect.right - rect.left, h = rect.bottom - rect.top;
        if (w < 8 || w > 16384 || h < 4 || h > 256) continue;
        int edge = -1;
        auto foreground = myfinder::Foreground::Unknown;
        HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
        BITMAPINFO info{};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
        void* bits = nullptr;
        HBITMAP bitmap = mem ? CreateDIBSection(mem, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (bitmap && bits) {
            HGDIOBJ old = SelectObject(mem, bitmap);
            memset(bits, 0, (size_t)w * h * 4);
            if (PrintWindow(host, mem, 2 /* PW_RENDERFULLCONTENT */)) {
                GdiFlush();
                edge = myfinder::GroupLeft(static_cast<const std::uint32_t*>(bits), w, h, std::max(24, h * 2));
                foreground = myfinder::GlyphForeground(static_cast<const std::uint32_t*>(bits), w, h, edge);
            }
            SelectObject(mem, old);
        }
        if (bitmap) DeleteObject(bitmap);
        if (mem) DeleteDC(mem);
        if (screen) ReleaseDC(nullptr, screen);
        AcquireSRWLockExclusive(&g_finderLock);
        // A menu/transition can temporarily produce an empty or failed rendering.
        // Keep the last good layout until its existing 3.5-second freshness limit;
        // a failed sample must neither erase it immediately nor refresh its age.
        if (g_finderHost == host && edge >= 0) {
            g_finderResultHost = host;
            g_finderRect = rect;
            g_finderEdge = edge;
            if (foreground != myfinder::Foreground::Unknown) g_finderForeground = foreground;
            g_finderUpdated = GetTickCount64();
        }
        ReleaseSRWLockExclusive(&g_finderLock);
    }
}

void WatchFinder(HWND host) {
    AcquireSRWLockExclusive(&g_finderLock);
    bool changed = host != g_finderHost;
    g_finderHost = host;
    if (changed) {
        g_finderResultHost = nullptr;
        g_finderEdge = -1;
        g_finderForeground = myfinder::Foreground::Unknown;
        g_finderUpdated = 0;
    }
    ReleaseSRWLockExclusive(&g_finderLock);
    if (host && !g_finderWake) {
        g_finderWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE thread = g_finderWake ? CreateThread(nullptr, 0, FinderLayoutThread, nullptr, 0, nullptr) : nullptr;
        if (thread) CloseHandle(thread);
    }
    if (changed && g_finderWake) SetEvent(g_finderWake);
}

int FinderEdge(HWND host, const RECT& rect) {
    AcquireSRWLockShared(&g_finderLock);
    int edge = g_finderResultHost == host && EqualRect(&rect, &g_finderRect) &&
               (GetTickCount64() - g_finderUpdated < 3500 || IsWindowVisible(g_wnd)) ? g_finderEdge : -1;
    ReleaseSRWLockShared(&g_finderLock);
    return edge;
}
myfinder::Foreground FinderForeground(HWND host) {
    AcquireSRWLockShared(&g_finderLock);
    auto value = g_finderResultHost == host ? g_finderForeground : myfinder::Foreground::Unknown;
    ReleaseSRWLockShared(&g_finderLock);
    return value;
}

int Dpi() {
    RECT finderRect{};  // MyFinder: scale with the bar height (24 px at 100%)
    if (g_myFinder && g_taskbar && GetClientRect(g_taskbar, &finderRect) && finderRect.bottom > 0)
        return MulDiv(std::clamp((int)finderRect.bottom, 8, 128), 96, 24);
    HWND bar = g_dpiBar ? g_dpiBar : g_taskbar;
    UINT d = bar ? GetDpiForWindow(bar) : 0;
    return d ? (int)d : 96;
}
int Px(int v) { return MulDiv(v, Dpi(), 96); }

// Some taskbar customizations report tray geometry that places the strip off-screen (#2993).
// A plain clamp to x=0 is insufficient: the Start/task buttons may cover a child widget there.
// Preserve an earlier valid position; otherwise estimate the normal slot left of the tray.
constexpr int RecoverHorizontalWidgetX(int desired, int widgetWidth, int barWidth,
                                       int trayWidth, int lastGoodX, int gap) {
    const int rightmost = std::max(0, barWidth - widgetWidth);
    if (desired >= 0 && desired <= rightmost) return desired;  // don't touch healthy positioning
    if (lastGoodX >= 0 && lastGoodX <= rightmost) return lastGoodX;
    if (trayWidth > 0 && trayWidth < barWidth) {
        // With invalid tray coordinates, assume the tray is anchored to the taskbar's outer edge.
        return std::clamp(barWidth - trayWidth - widgetWidth - gap, 0, rightmost);
    }
    return std::clamp(desired, 0, rightmost);  // final fallback when tray metrics are unusable
}
static_assert(RecoverHorizontalWidgetX(-61, 59, 1707, 220, 1400, 2) == 1400); // keep valid position
static_assert(RecoverHorizontalWidgetX(-61, 59, 1707, 220, -1, 2) == 1426);   // fresh startup
static_assert(RecoverHorizontalWidgetX(1240, 80, 1707, 220, 900, 2) == 1240);// normal unchanged
static_assert(RecoverHorizontalWidgetX(1720, 80, 1707, 220, -1, 2) == 1405); // right overflow
static_assert(RecoverHorizontalWidgetX(-50, 120, 100, 0, -1, 2) == 0);        // too wide

// Windows 11, left / right taskbar, "Bottom" place: the taskbar's XAML content (task buttons and tray) lives
// in one child window that fills the bar. Making that window `reserve` pixels shorter moves all of its
// content up by as much and leaves the bottom of the bar free for the column, so nothing is covered.
// Explorer gives the window its full height back on its own layout passes, so Reposition() re-applies
// this; 0 restores it. Only a window we shortened ourselves is ever restored.
bool g_reserved;
// The freed strip shows the bare taskbar window, which is not the colour the taskbar's content is drawn
// in (acrylic, or whatever a taskbar theme sets), so the column would sit on a visible band. While the
// bottom place is used, the column is filled with the colour found just above it instead.
bool g_fill;
COLORREF g_fillColor;

// Reads the taskbar's colour from three points on the row just above `screenTop`. Fails when they differ
// (text or an icon is there, e.g. before the content has moved up), so a glyph's colour is never taken.
bool SampleBarColor(const RECT& bar, int screenTop, COLORREF& out) {
    HDC dc = GetDC(nullptr);
    int w = bar.right - bar.left, y = screenTop - Px(4);
    COLORREF c[3];
    for (int i = 0; i < 3; i++) c[i] = GetPixel(dc, bar.left + w * (i + 1) / 4, y);
    ReleaseDC(nullptr, dc);
    auto differs = [](COLORREF a, COLORREF b, int tol) {
        return abs(GetRValue(a) - GetRValue(b)) > tol || abs(GetGValue(a) - GetGValue(b)) > tol ||
               abs(GetBValue(a) - GetBValue(b)) > tol;
    };
    for (COLORREF v : c)
        if (v == CLR_INVALID || differs(v, c[1], 10)) return false;
    out = c[1];
    return true;
}

void ReserveBottom(int reserve) {
    HWND bridge = g_taskbar && IsWindow(g_taskbar) ? FindWindowExW(g_taskbar, nullptr, kBridgeClass, nullptr) : nullptr;
    if (!bridge || (!reserve && !g_reserved)) { g_reserved = false; return; }
    RECT client{}, br{};
    GetClientRect(g_taskbar, &client);
    GetWindowRect(bridge, &br);
    int want = client.bottom - reserve;
    if (want > 0 && br.bottom - br.top != want)
        SetWindowPos(bridge, nullptr, 0, 0, br.right - br.left, want, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    g_reserved = reserve > 0;
}

// Windows 11 puts the Widgets (weather) button right next to the tray when the taskbar is
// left-aligned (start-aligned on right-to-left Windows). It is XAML, so only UI Automation knows
// where it is. The element is looked up once per taskbar; its rectangle is re-read every few
// seconds because the weather text changes its width.
//
// UI Automation calls go to Explorer and wait for its UI thread, while our widget is a child window
// of the taskbar, so Explorer in turn waits for our UI thread whenever it lays out or sends input to
// the widget. Making those calls from our UI thread deadlocks both: Explorer is reported hung
// ("Cross-process", waiting on BatteryHub.exe) and restarted, again and again. So the lookup
// runs on its own thread, which owns no windows, and the UI thread only reads the last rectangle.
SRWLOCK g_wbLock = SRWLOCK_INIT;
RECT g_wbRect{};             // last Widgets button rectangle (screen), empty when unknown
HWND g_wbRectBar;            // taskbar g_wbRect was found in (guarded by g_wbLock)
HWND g_wbTaskbar;            // taskbar to search, null while there is no widget (guarded by g_wbLock)
HANDLE g_wbWake;             // auto-reset: wakes the lookup thread early

// Where a Windows 11 secondary taskbar's clock, widgets button and task buttons are. Its XAML has no child
// windows for them, so the same lookup thread reads them with UI Automation (the clock has AutomationId
// "SystemTrayIcon", widgets button "WidgetsButton", task buttons class "Taskbar.TaskListButtonAutomationPeer";
// found by PR #107).
// On a vertical (left / right) taskbar "left/right" below read as "top/bottom": positions run along the bar.
struct Span {
    HWND bar = nullptr;
    bool measured = false;   // UI Automation answered for this taskbar
    bool hasClock = false;   // the clock can be turned off on secondary taskbars
    int clockLeft = 0;       // screen x (y on a vertical bar)
    bool hasWidgets = false; // Widgets (weather) button on secondary taskbar
    RECT widgets{};          // bounding rectangle of WidgetsButton (screen coords)
    bool hasTasks = false;
    int tasksRight = 0;      // right (bottom) edge of the last task button before the clock (screen x / y)
    bool hasFirst = false;
    int firstLeft = 0;       // left edge of the leftmost Start or task button (screen x), for the far-left spot
    // Right-to-left taskbars (Arabic, Hebrew; from PR #2853): the clock sits at the left end, so the strip
    // goes right of it. clockRight is the clock area's right edge, rtlTasksLeft the left edge of the
    // nearest task button to its right (horizontal bars only).
    bool rtl = false;
    int clockRight = 0;
    bool hasRtlTasks = false;
    int rtlTasksLeft = 0;
    // Everything from Start to the last task button, along the bar (any direction), for ReadTaskbar().
    bool hasApps = false;
    int appsLo = 0, appsHi = 0;
};

bool IsVertical(const RECT& r) { return r.bottom - r.top > r.right - r.left; }
// Start and end of a rectangle along a taskbar's length: x for a horizontal bar, y for a vertical one.
int Lo(const RECT& r, bool vertical) { return vertical ? r.top : r.left; }
int Hi(const RECT& r, bool vertical) { return vertical ? r.bottom : r.right; }
std::vector<Span> g_spans;   // guarded by g_wbLock
bool g_wbMirrors;            // guarded by g_wbLock: measure secondary taskbars too
bool g_wbFarLeft;            // guarded by g_wbLock: measure the primary taskbar too (far-left spot)
std::vector<HWND> g_wbExtra; // guarded by g_wbLock: taskbars another strip sits on (widget::MeasureTaskbars)

IUIAutomationCondition* StringCondition(IUIAutomation* uia, PROPERTYID prop, const wchar_t* value) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BSTR;
    v.bstrVal = SysAllocString(value);
    IUIAutomationCondition* c = nullptr;
    if (v.bstrVal) uia->CreatePropertyCondition(prop, v, &c);
    VariantClear(&v);
    return c;
}

// The element to search a taskbar's XAML from. UI Automation leaves hidden child windows out of the taskbar's
// own tree, and Windows 11 26H2 can keep the XAML bridge window without WS_VISIBLE while its content is on
// screen: the clock then looked turned off and the strip was put on top of it. Asking the bridge itself works.
IUIAutomationElement* TaskbarRoot(IUIAutomation* uia, HWND bar) {
    IUIAutomationElement* root = nullptr;
    HWND bridge = FindWindowExW(bar, nullptr, L"Windows.UI.Composition.DesktopWindowContentBridge", nullptr);
    if (bridge && !(GetWindowLongW(bridge, GWL_STYLE) & WS_VISIBLE) &&
        SUCCEEDED(uia->ElementFromHandle(bridge, &root)) && root)
        return root;
    root = nullptr;
    return SUCCEEDED(uia->ElementFromHandle(bar, &root)) ? root : nullptr;
}

Span MeasureSpan(IUIAutomation* uia, HWND bar) {
    Span s;
    s.bar = bar;
    RECT br{};
    if (!GetWindowRect(bar, &br)) return s;
    IUIAutomationElement* root = TaskbarRoot(uia, bar);
    if (!root) return s;
    s.measured = true;
    s.rtl = (GetWindowLongW(bar, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    bool v = IsVertical(br);
    auto inBar = [&](const RECT& r) {
        return Hi(r, v) > Lo(r, v) && Lo(r, v) >= Lo(br, v) && Hi(r, v) <= Hi(br, v);
    };
    if (IUIAutomationCondition* clock = StringCondition(uia, UIA_AutomationIdPropertyId, L"SystemTrayIcon")) {
        IUIAutomationElementArray* all = nullptr;
        int n = 0;
        if (SUCCEEDED(root->FindAll(TreeScope_Descendants, clock, &all)) && all && SUCCEEDED(all->get_Length(&n)))
            for (int i = 0; i < n; i++) {  // leftmost of the clock area's buttons
                IUIAutomationElement* el = nullptr;
                RECT r{};
                if (SUCCEEDED(all->GetElement(i, &el)) && el && SUCCEEDED(el->get_CurrentBoundingRectangle(&r)) && inBar(r)) {
                    if (!s.hasClock || Lo(r, v) < s.clockLeft) s.clockLeft = Lo(r, v);
                    if (!s.hasClock || r.right > s.clockRight) s.clockRight = r.right;
                    s.hasClock = true;
                }
                if (el) el->Release();
            }
        if (all) all->Release();
        clock->Release();
    }
    if (IUIAutomationCondition* wbCond = StringCondition(uia, UIA_AutomationIdPropertyId, L"WidgetsButton")) {
        IUIAutomationElement* wbEl = nullptr;
        RECT r{};
        if (SUCCEEDED(root->FindFirst(TreeScope_Descendants, wbCond, &wbEl)) && wbEl &&
            SUCCEEDED(wbEl->get_CurrentBoundingRectangle(&r)) && inBar(r)) {
            s.widgets = r;
            s.hasWidgets = true;
        }
        if (wbEl) wbEl->Release();
        wbCond->Release();
    }
    if (IUIAutomationCondition* task = StringCondition(uia, UIA_ClassNamePropertyId, L"Taskbar.TaskListButtonAutomationPeer")) {
        IUIAutomationElementArray* all = nullptr;
        int n = 0;
        if (SUCCEEDED(root->FindAll(TreeScope_Descendants, task, &all)) && all && SUCCEEDED(all->get_Length(&n)))
            for (int i = 0; i < n; i++) {
                IUIAutomationElement* el = nullptr;
                RECT r{};
                if (SUCCEEDED(all->GetElement(i, &el)) && el && SUCCEEDED(el->get_CurrentBoundingRectangle(&r)) && inBar(r)) {
                    if (!s.hasFirst || r.left < s.firstLeft) {
                        s.firstLeft = r.left;
                        s.hasFirst = true;
                    }
                    s.appsLo = s.hasApps ? std::min(s.appsLo, Lo(r, v)) : Lo(r, v);
                    s.appsHi = s.hasApps ? std::max(s.appsHi, Hi(r, v)) : Hi(r, v);
                    s.hasApps = true;
                    if ((!s.hasClock || Hi(r, v) <= s.clockLeft) && (!s.hasWidgets || Hi(r, v) <= Lo(s.widgets, v)) &&
                        (!s.hasTasks || Hi(r, v) > s.tasksRight)) {
                        s.tasksRight = Hi(r, v);
                        s.hasTasks = true;
                    }
                    if (s.rtl && !v && (!s.hasClock || r.left >= s.clockRight) &&
                        (!s.hasWidgets || r.left >= s.widgets.right) && (!s.hasRtlTasks || r.left < s.rtlTasksLeft)) {
                        s.rtlTasksLeft = r.left;
                        s.hasRtlTasks = true;
                    }
                }
                if (el) el->Release();
            }
        if (all) all->Release();
        task->Release();
    }
    if (IUIAutomationCondition* start = StringCondition(uia, UIA_AutomationIdPropertyId, L"StartButton")) {
        IUIAutomationElement* el = nullptr;
        RECT r{};
        if (SUCCEEDED(root->FindFirst(TreeScope_Descendants, start, &el)) && el &&
            SUCCEEDED(el->get_CurrentBoundingRectangle(&r)) && inBar(r)) {
            if (!s.hasFirst || r.left < s.firstLeft) {
                s.firstLeft = r.left;
                s.hasFirst = true;
            }
            s.appsLo = s.hasApps ? std::min(s.appsLo, Lo(r, v)) : Lo(r, v);
            s.appsHi = s.hasApps ? std::max(s.appsHi, Hi(r, v)) : Hi(r, v);
            s.hasApps = true;
        }
        if (el) el->Release();
        start->Release();
    }
    root->Release();
    return s;
}

bool IsXamlTaskbar(HWND bar) {
    return FindWindowExW(bar, nullptr, L"Windows.UI.Composition.DesktopWindowContentBridge", nullptr) != nullptr;
}

// A left / right Windows 11 taskbar: the screen-y range its XAML buttons (Start, search, task buttons)
// take above the notification area. The task list is centred and grows towards the tray, and being XAML
// it cannot be shortened like Windows 10's ReBarWindow32, so the column has to step out of its way.
struct Column {
    HWND bar = nullptr;
    bool measured = false;  // UI Automation answered for this taskbar
    bool any = false;       // at least one button found
    int top = 0, bottom = 0;
};
Column g_column;  // guarded by g_wbLock

bool IsVerticalBar(HWND bar) {
    RECT r{};
    return GetWindowRect(bar, &r) && r.bottom - r.top > r.right - r.left;
}

Column MeasureColumn(IUIAutomation* uia, HWND bar) {
    Column c;
    c.bar = bar;
    RECT br{}, tr{};
    HWND tray = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
    if (!tray || !GetWindowRect(tray, &tr) || !GetWindowRect(bar, &br)) return c;
    IUIAutomationElement* root = TaskbarRoot(uia, bar);
    if (!root) return c;
    // XAML elements have no window of their own; this leaves out our strip and the taskbar's legacy
    // child windows (ReBarWindow32 and friends still exist on Windows 11, with stale rectangles).
    VARIANT none;
    VariantInit(&none);
    none.vt = VT_I4;
    none.lVal = 0;
    IUIAutomationCondition* xaml = nullptr;
    IUIAutomationCacheRequest* req = nullptr;
    IUIAutomationElementArray* all = nullptr;
    int n = 0;
    // One cross-process call for all rectangles.
    if (SUCCEEDED(uia->CreatePropertyCondition(UIA_NativeWindowHandlePropertyId, none, &xaml)) && xaml &&
        SUCCEEDED(uia->CreateCacheRequest(&req)) && req &&
        SUCCEEDED(req->AddProperty(UIA_BoundingRectanglePropertyId)) &&
        SUCCEEDED(root->FindAllBuildCache(TreeScope_Descendants, xaml, req, &all)) && all &&
        SUCCEEDED(all->get_Length(&n))) {
        c.measured = true;
        for (int i = 0; i < n; i++) {
            IUIAutomationElement* el = nullptr;
            RECT r{};
            // Elements reaching below the tray's top are the tray icons and the frame around everything.
            if (SUCCEEDED(all->GetElement(i, &el)) && el && SUCCEEDED(el->get_CachedBoundingRectangle(&r)) &&
                r.bottom > r.top && r.right > r.left && r.left >= br.left && r.right <= br.right && r.top >= br.top && r.bottom <= tr.top) {
                c.top = c.any ? std::min(c.top, (int)r.top) : (int)r.top;
                c.bottom = c.any ? std::max(c.bottom, (int)r.bottom) : (int)r.bottom;
                c.any = true;
            }
            if (el) el->Release();
        }
    }
    if (all) all->Release();
    if (req) req->Release();
    if (xaml) xaml->Release();
    root->Release();
    return c;
}

DWORD WINAPI WidgetsButtonThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* uia = nullptr;
    IUIAutomationElement* btn = nullptr;
    HWND btnBar = nullptr;
    bool column = false;  // vertical XAML taskbar: its task buttons come and go, so look more often
    bool extra = false;   // another strip (Now Playing) wants taskbars measured
    for (;;) {
        // No widget (tray-icon mode) and nothing else to measure: sleep until there is.
        DWORD wait = btnBar ? (column ? 1500 : 5000) : INFINITE;
        if (extra) wait = std::min<DWORD>(wait, 2000);  // its spot depends on task buttons that come and go
        WaitForSingleObject(g_wbWake, wait);
        AcquireSRWLockShared(&g_wbLock);
        HWND bar = g_wbTaskbar;
        ReleaseSRWLockShared(&g_wbLock);
        if (btn && bar != btnBar) { btn->Release(); btn = nullptr; }
        btnBar = bar;
        RECT r{};
        AcquireSRWLockShared(&g_wbLock);
        std::vector<HWND> extraBars = g_wbExtra;
        ReleaseSRWLockShared(&g_wbLock);
        extra = !extraBars.empty();
        if (!uia && extra)
            CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), (void**)&uia);
        if (bar && IsWindow(bar)) {
            if (!uia)
                CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), (void**)&uia);
            if (uia && !btn) {
                IUIAutomationElement* root = TaskbarRoot(uia, bar);
                IUIAutomationCondition* cond = nullptr;
                VARIANT id;
                VariantInit(&id);
                id.vt = VT_BSTR;
                id.bstrVal = SysAllocString(L"WidgetsButton");
                if (root &&
                    SUCCEEDED(uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, id, &cond)) && cond)
                    root->FindFirst(TreeScope_Descendants, cond, &btn);
                VariantClear(&id);
                if (cond) cond->Release();
                if (root) root->Release();
            }
            if (btn && FAILED(btn->get_CurrentBoundingRectangle(&r))) {
                btn->Release();  // stale (Widgets turned off, Explorer restarted): look it up again next time
                btn = nullptr;
                r = {};
            }
        }
        AcquireSRWLockShared(&g_wbLock);
        bool mirrors = g_wbMirrors, farLeft = g_wbFarLeft;
        ReleaseSRWLockShared(&g_wbLock);
        std::vector<Span> spans;
        if (bar && farLeft && uia && IsWindow(bar) && IsXamlTaskbar(bar)) spans.push_back(MeasureSpan(uia, bar));
        if (bar && mirrors && uia)
            for (HWND t = FindWindowExW(nullptr, nullptr, L"Shell_SecondaryTrayWnd", nullptr); t;
                 t = FindWindowExW(nullptr, t, L"Shell_SecondaryTrayWnd", nullptr))
                if (IsXamlTaskbar(t)) spans.push_back(MeasureSpan(uia, t));  // Windows 10 bars have real child windows
        for (HWND t : extraBars)
            if (uia && IsWindow(t) && IsXamlTaskbar(t) &&
                std::none_of(spans.begin(), spans.end(), [t](const Span& s) { return s.bar == t; }))
                spans.push_back(MeasureSpan(uia, t));
        Column col;
        column = bar && uia && IsWindow(bar) && IsVerticalBar(bar) && IsXamlTaskbar(bar);
        if (column) col = MeasureColumn(uia, bar);
        AcquireSRWLockExclusive(&g_wbLock);
        g_column = col;
        if (bar && g_wbTaskbar == bar) {  // drop a result for a taskbar we no longer sit on
            g_wbRect = r;
            g_wbRectBar = bar;
        }
        g_spans = std::move(spans);
        ReleaseSRWLockExclusive(&g_wbLock);
    }
}

// Points the lookup thread at `taskbar` (null to idle it), starting the thread on first use.
// The last rectangle is kept for its taskbar, so switching from tray-icon back to taskbar mode on the
// same taskbar steps past the Widgets button straight away instead of after the next lookup.
void StartLookupThread() {
    if (g_wbWake) return;
    g_wbWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE t = g_wbWake ? CreateThread(nullptr, 0, WidgetsButtonThread, nullptr, 0, nullptr) : nullptr;
    if (t) CloseHandle(t);
}

void WatchWidgetsButton(HWND taskbar) {
    AcquireSRWLockExclusive(&g_wbLock);
    g_wbTaskbar = taskbar;
    ReleaseSRWLockExclusive(&g_wbLock);
    StartLookupThread();
    if (g_wbWake) SetEvent(g_wbWake);
}

// Never blocks: returns what the lookup thread last found on the current taskbar.
RECT WidgetsButtonRect() {
    AcquireSRWLockShared(&g_wbLock);
    RECT r = g_wbRectBar && g_wbRectBar == g_wbTaskbar ? g_wbRect : RECT{};
    ReleaseSRWLockShared(&g_wbLock);
    return r;
}

// Screen x for a strip `width` wide at the left end of a Windows 11 taskbar, right of the Widgets button
// when that sits there (centred taskbar). False while the taskbar is not measured yet, or when the Start or
// task buttons reach into the spot (left-aligned taskbar, many open windows): the strip then stays next to
// the clock rather than cover a button.
bool FarLeftX(HWND bar, int width, int& x) {
    RECT br{};
    if (width <= 0 || !GetWindowRect(bar, &br)) return false;
    bool ok = false;
    AcquireSRWLockShared(&g_wbLock);
    for (const auto& s : g_spans)
        if (s.bar == bar && s.measured && g_afterApps) {
            // Next to the icons: right after the last task button (or Start), clear of the Widgets button and clock.
            if (!s.hasTasks && !s.hasFirst) continue;
            x = (s.hasTasks ? s.tasksRight : s.firstLeft) + Px(4);
            int limit = s.hasClock ? s.clockLeft : (int)br.right;
            if (s.hasWidgets && s.widgets.left >= x) limit = std::min(limit, (int)s.widgets.left);
            ok = x + width + Px(4) <= limit;
        } else if (s.bar == bar && s.measured && s.hasFirst && g_beforeApps) {
            // Right next to the taskbar apps (PR #760): just left of Start, or left of the Widgets button
            // when that sits between the free space and Start. Needs room between the bar's edge and them.
            int edge = s.firstLeft;
            if (s.hasWidgets && s.widgets.right <= s.firstLeft && s.widgets.right + Px(4) >= s.firstLeft - width - Px(4))
                edge = s.widgets.left;
            x = edge - width - Px(4);
            ok = x >= br.left + Px(4);
        } else if (s.bar == bar && s.measured && s.hasFirst) {
            x = br.left + Px(4);
            if (s.hasWidgets && s.widgets.left < x + width + Px(4) && s.widgets.right > x) x = s.widgets.right + Px(4);
            ok = x + width + Px(4) <= s.firstLeft;
            if (!ok && s.hasTasks) {
                // No room before Start (left-aligned taskbar, from PR #2519): take the first free spot from the
                // left instead, right after the task buttons, as long as it stays clear of the Widgets button
                // and the clock. Only when that does not fit either does the strip go back next to the clock.
                x = s.tasksRight + Px(4);
                int limit = s.hasClock ? s.clockLeft : (int)br.right;
                if (s.hasWidgets && s.widgets.left >= x) limit = std::min(limit, (int)s.widgets.left);
                ok = x + width + Px(4) <= limit;
            }
        }
    ReleaseSRWLockShared(&g_wbLock);
    return ok;
}

wchar_t Glyph(DeviceKind k, bool bluetooth) {
    switch (k) {
        case DeviceKind::Headset:  return 0xE7F6;  // Headphone
        case DeviceKind::Mouse:    return 0xE962;  // Mouse
        case DeviceKind::Keyboard: return 0xE765;  // KeyboardClassic
        case DeviceKind::Gamepad:  return 0xE7FC;  // Game
        case DeviceKind::Phone:    return 0xE8EA;  // CellPhone
        case DeviceKind::Microphone: return 0xE720;  // Microphone
        case DeviceKind::Speaker:  return 0xE7F5;  // Speakers
        case DeviceKind::Touchpad: return 0xEFA5;  // Touchpad
        default:                   return bluetooth ? 0xE702 : 0xE772;  // Bluetooth / Devices
    }
}
constexpr int kLowBuds = 15;                 // an earbud at or below this is drawn red
wchar_t ItemGlyph(const WidgetItem& it) { return it.glyph ? it.glyph : Glyph(it.kind, it.bluetooth); }

constexpr wchar_t kBolt = 0xE945;  // LightningBolt, for the one-line text

struct Rgb { int r, g, b; };

// The taskbar's colour while "Show accent colour on Start and taskbar" is on (false when it is off): the
// shade Windows keeps for Start and the taskbar, so the hover card and tooltip can match the bar like the
// notification area's flyouts do. Read on use, so it follows the setting without a restart.
bool TaskbarAccent(Rgb& c) {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"ColorPrevalence", RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS || !v)
        return false;
    const wchar_t* accent = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
    sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, accent, L"StartColorMenu", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS) {
        c = { GetRValue(v), GetGValue(v), GetBValue(v) };  // stored as 0xAABBGGRR
        return true;
    }
    BYTE pal[32]{};
    sz = sizeof(pal);
    if (RegGetValueW(HKEY_CURRENT_USER, accent, L"AccentPalette", RRF_RT_REG_BINARY, nullptr, pal, &sz) == ERROR_SUCCESS && sz >= 20) {
        c = { pal[16], pal[17], pal[18] };  // the first dark shade of the accent
        return true;
    }
    return false;
}

// Each device's area in a strip (client coordinates), from the last paint: the primary strip's, and each
// mirror keeps its own. Neighbouring areas meet halfway between devices, so there is no dead gap.
std::vector<RECT> g_itemRects;

// Shows `cv` in a layered window, at `at` when given (screen).
bool Update(HWND wnd, const kui::Canvas& cv, const POINT* at) {
    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    GdiFlush();
    SIZE sz{ cv.w, cv.h };
    POINT src{ 0, 0 }, dst = at ? *at : src;
    BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    const bool ok = UpdateLayeredWindow(wnd, screen, at ? &dst : nullptr, &sz, cv.dc, &src, 0, &bf, ULW_ALPHA) != FALSE;
    ReleaseDC(nullptr, screen);
    return ok;
}

std::wstring MonitorId(HWND bar);

// How the strip on `wnd` is drawn.
strip_view::Look LookOf(HWND wnd, bool hover) {
    strip_view::Look l;
    l.style = g_look;
    l.dark = !g_light;
    l.scale = Dpi() / 96.0f;
    l.percentSign = g_showPercentSign;
    l.levelBar = g_showLevelBar;
    l.smaller = g_small;
    l.ring = g_style == widget::Style::Ring || g_autoRing;
    l.stacked = !l.ring && (g_style == widget::Style::CompactPercent || g_style == widget::Style::CompactBar);
    l.barOnly = l.stacked && g_style == widget::Style::CompactBar;
    l.links = g_connectionIcons;
    l.animate = g_animateCharging && !kui::MotionOff();
    l.plate = g_background && !g_myFinder;
    l.ghost = wnd && wnd == g_ghost;
    if (l.ghost) l.plate = false;
    l.shift = Px(g_heightOffset);
    l.hover = hover ? g_hoverItem : -1;
    // Nearly transparent, so the whole strip receives the mouse. On the bottom place of a vertical taskbar it goes on
    // in the taskbar's colour. MyFinder needs alpha 0: even nearly transparent fills cause blur flashes there; the
    // composited window still takes clicks on transparent pixels.
    if (wnd == g_wnd && g_fill) l.clear = 0xFF000000 | GetRValue(g_fillColor) << 16 | GetGValue(g_fillColor) << 8 | GetBValue(g_fillColor);
    if (g_myFinder && wnd == g_wnd) l.clear = 0;
    return l;
}

// Draws the strip for one window: the primary one or a mirror on a secondary taskbar.
// Returns true only when the layered surface was updated with a valid non-empty size.
bool PaintStrip(HWND wnd, HWND taskbar, bool hover, SIZE& size, std::vector<RECT>& itemRects) {
    if (!wnd || !taskbar || !IsWindow(wnd) || !IsWindow(taskbar)) return false;
    RECT bar{};
    if (!GetClientRect(taskbar, &bar) || bar.right <= 0 || bar.bottom <= 0) return false;
    bool perMonitor = false;  // the monitor id is only looked up when some device is hidden on some monitor
    for (const auto& it : g_items) perMonitor |= !it.hiddenOn.empty();
    strip_view::Look look = LookOf(wnd, hover);
    look.shift = std::clamp(look.shift, -(int)bar.bottom / 3, (int)bar.bottom / 3);
    auto cv = strip_view::Strip(g_items, bar.right, bar.bottom, look, perMonitor ? MonitorId(taskbar) : std::wstring(), itemRects);
    if (!cv || !cv->px) return false;
    if (look.ghost) cv->Dim(0.65f);
    const int W = cv->w, H = cv->h;
    if (g_myFinder && wnd == g_wnd) {
        if (!g_compositionReady) return false;
        if (!g_composition.Paint(cv->px, W, H, W * 4)) {
            g_compositionReady = g_composition.Initialize(g_wnd) && g_composition.Paint(cv->px, W, H, W * 4);
            if (!g_compositionReady) {
                ShowWindow(g_wnd, SW_HIDE);
                return false;
            }
        }
        size = { W, H };
        g_lastW = -1;
        return true;
    }
    if (!Update(wnd, *cv, nullptr)) return false;
    size = { W, H };
    return true;
}

void Paint() {
    if (!g_wnd) return;
    RECT client{};
    g_painted = PaintStrip(g_wnd, g_taskbar, g_hover, g_size, g_itemRects);
    if (g_painted && !g_autoRing) g_fullWidth = g_size.cx;
    if (g_painted && GetClientRect(g_taskbar, &client)) {
        g_paintedBarClient = { client.right - client.left, client.bottom - client.top };
    } else {
        g_size = {};
        g_paintedBarClient = {};
    }
    g_lastW = -1;  // force a re-position with the new size
}

void PaintMirror(Mirror& m) {
    g_dpiBar = m.bar;
    m.dpi = Dpi();
    m.painted = PaintStrip(m.wnd, m.bar, m.hover, m.size, m.itemRects);
    if (!m.painted) m.size = {};
    g_dpiBar = nullptr;
    m.lastLeft = INT_MIN;  // force a re-position with the new size
}

void HideMirror(Mirror& m) {
    if (m.lastLeft != INT_MIN || IsWindowVisible(m.wnd)) ShowWindow(m.wnd, SW_HIDE);
    m.lastLeft = INT_MIN;
}

// The window's own visible flag (IsWindowVisible() is also false while the taskbar itself is hidden).
bool Shown(HWND w) { return (GetWindowLongW(w, GWL_STYLE) & WS_VISIBLE) != 0; }

bool IsDisplayFusionTaskbar(HWND w);

// Where a strip `size` big goes on `bar` while it has a dragged spot (WidgetAlong), in screen coordinates: as near
// to that spot as it fits without covering the tray, the taskbar apps or another widget. False with no dragged spot,
// or when nothing fits (the strip then goes where the menu's placement puts it).
bool DraggedRect(HWND bar, SIZE size, RECT& out) {
    if (LoadAlong() < 0 || size.cx <= 0 || size.cy <= 0) return false;
    strip_place::Taskbar t;
    // Not measured yet (the clock, or Windows 11's task buttons): wait rather than cover them.
    if (!widget::ReadBar(bar, t, false) || !t.hasTray || (IsXamlTaskbar(bar) && !t.hasApps)) return false;
    const int barThick = t.vertical ? t.bar.right - t.bar.left : t.bar.bottom - t.bar.top;
    const int length = t.vertical ? size.cy : size.cx, thick = std::min<int>(barThick, t.vertical ? size.cx : size.cy);
    const UINT dpi = GetDpiForWindow(bar);
    strip_place::Rect r;
    if (!strip_place::PlaceNear(t, strip_place::AlongCentre(t, g_along), length, thick, MulDiv(2, dpi ? (int)dpi : 96, 96), r))
        return false;
    out = RECT{ r.left, r.top, r.right, r.bottom };
    return true;
}

// Client position for a strip placed at screen rectangle `r` on `bar`: on a right-to-left bar client x runs from the
// right edge; across the bar the strip fills a horizontal bar's height and is centred in a vertical bar's width.
POINT DraggedClientPos(HWND bar, const RECT& r, SIZE size, bool vertical) {
    const bool rtl = !vertical && (GetWindowLongW(bar, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    POINT p{ rtl ? r.right : r.left, r.top };
    ScreenToClient(bar, &p);
    RECT client{};
    GetClientRect(bar, &client);
    if (vertical) return POINT{ (LONG)std::max<LONG>(0, (client.right - size.cx) / 2), p.y };
    return POINT{ p.x, 0 };
}

// Places a mirror left of its taskbar's clock (and left of the Widgets button if present), or hides it
// when that spot is unknown or taken by task buttons: never guess and cover something.
// On a vertical (left / right) taskbar the same happens along the bar's length: the mirror sits above
// the clock, centred in the bar's width, like the primary strip does.
void PositionMirror(Mirror& m) {
    RECT bar{};
    if (!GetWindowRect(m.bar, &bar)) { HideMirror(m); return; }
    bool v = IsVertical(bar);
    const bool rtl = (GetWindowLongW(m.bar, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    if (rtl && v) { HideMirror(m); return; }  // a vertical right-to-left bar is not handled
    g_dpiBar = m.bar;
    // The strip's cross-bar size equals the bar's; a mismatch means the bar was resized or re-docked.
    if (!m.painted || Dpi() != m.dpi || m.size.cx <= 0 ||
        (v ? m.size.cx != bar.right - bar.left : m.size.cy != bar.bottom - bar.top)) {
        PaintMirror(m);
        g_dpiBar = m.bar;
    }
    if (!m.painted || m.size.cx <= 0 || m.size.cy <= 0) {
        g_dpiBar = nullptr;
        HideMirror(m);
        return;
    }
    RECT dragged{};
    if (DraggedRect(m.bar, m.size, dragged)) {  // dropped there with the mouse
        g_dpiBar = nullptr;
        POINT p = DraggedClientPos(m.bar, dragged, m.size, v);
        int along = v ? p.y : p.x;
        bool covered = widget::CoveredByOthers(m.wnd);
        if (!covered && Shown(m.wnd) && along == m.lastLeft) return;
        m.lastLeft = along;
        SetWindowPos(m.wnd, HWND_TOP, p.x, p.y, m.size.cx, m.size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return;
    }
    int length = v ? m.size.cy : m.size.cx;  // the strip's size along the bar
    int right = 0, minLeft = Lo(bar, v);      // read "right"/"left" as "bottom"/"top" on a vertical bar
    bool known = false;
    if (rtl) {
        // Right-to-left (PR #2853): the notification area is at the left end; sit just right of it (or of the
        // Widgets button there), and only while the task buttons leave room. Mirrors the left-to-right rules.
        int edge = 0, limit = bar.right;
        HWND rtray = FindWindowExW(m.bar, nullptr, L"TrayNotifyWnd", nullptr);
        RECT rt{};
        if (rtray && IsWindowVisible(rtray) && GetWindowRect(rtray, &rt) && rt.right > rt.left && rt.left >= bar.left &&
            rt.right < bar.right && rt.bottom > bar.top && rt.top < bar.bottom) {
            edge = rt.right;
            known = true;
        } else if (!IsXamlTaskbar(m.bar)) {
            HWND clock = FindWindowExW(m.bar, nullptr, L"ClockButton", nullptr);
            RECT cr{};
            edge = clock && IsWindowVisible(clock) && GetWindowRect(clock, &cr) ? cr.right : bar.left + Px(8);
            for (const wchar_t* cls : { L"ShellFeedsTaskbarViewWindow", L"DynamicContent2" }) {
                HWND feeds = FindWindowExW(m.bar, nullptr, cls, nullptr);
                RECT fr{};
                if (feeds && IsWindowVisible(feeds) && GetWindowRect(feeds, &fr) && fr.right > edge && fr.right > fr.left)
                    edge = fr.right;
            }
            known = true;
        } else {
            AcquireSRWLockShared(&g_wbLock);
            for (const auto& s : g_spans)
                if (s.bar == m.bar && s.measured && s.rtl) {
                    edge = s.hasClock ? s.clockRight : bar.left + Px(8);
                    if (s.hasWidgets && s.widgets.right > edge && s.widgets.left < edge + length + Px(2))
                        edge = s.widgets.right;
                    if (s.hasRtlTasks) limit = s.rtlTasksLeft - Px(4);
                    known = true;
                }
            ReleaseSRWLockShared(&g_wbLock);
        }
        DWORD off = 0, osz = sizeof(off);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"TaskbarOffset", RRF_RT_REG_DWORD, nullptr, &off,
                         &osz) == ERROR_SUCCESS)
            edge += Px((int)off);
        int left = edge + Px(2);
        g_dpiBar = nullptr;
        if (!known || length <= 0 || left + length > limit) { HideMirror(m); return; }
        // In a WS_EX_LAYOUTRTL parent, client x runs from the right edge: convert the strip's screen RIGHT edge.
        POINT p{ left + length, bar.top };
        ScreenToClient(m.bar, &p);
        int along = p.x;
        bool covered = widget::CoveredByOthers(m.wnd);
        if (!covered && Shown(m.wnd) && along == m.lastLeft) return;
        m.lastLeft = along;
        SetWindowPos(m.wnd, HWND_TOP, p.x, 0, m.size.cx, m.size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return;
    }
    // StartAllBack can put a full notification area on each secondary taskbar.
    // Use its left edge, as on the primary taskbar, to clear all of the tray icons.
    HWND tray = FindWindowExW(m.bar, nullptr, L"TrayNotifyWnd", nullptr);
    RECT tr{};
    if (tray && IsWindowVisible(tray) && GetWindowRect(tray, &tr) &&
        Lo(tr, v) > Lo(bar, v) && Hi(tr, v) <= Hi(bar, v) && Hi(tr, v) > Lo(tr, v) &&
        Hi(tr, !v) > Lo(bar, !v) && Lo(tr, !v) < Hi(bar, !v)) {
        right = Lo(tr, v);
        known = true;
    } else if (IsDisplayFusionTaskbar(m.bar)) {
        // DisplayFusion draws its buttons and clock itself (no child windows to measure): stay clear of the
        // clock and "show desktop" area at the end of the bar (the SecondaryTaskbarOffset value fine-tunes it).
        right = Hi(bar, v) - Px(v ? 72 : 96);
        known = true;
    } else if (!IsXamlTaskbar(m.bar)) {  // Windows 10: the clock is a real child window (absent when it is turned off)
        HWND clock = FindWindowExW(m.bar, nullptr, L"ClockButton", nullptr);
        RECT cr{};
        right = clock && IsWindowVisible(clock) && GetWindowRect(clock, &cr) ? Lo(cr, v) : Hi(bar, v) - Px(8);
        for (const wchar_t* cls : { L"ShellFeedsTaskbarViewWindow", L"DynamicContent2" }) {
            HWND feeds = FindWindowExW(m.bar, nullptr, cls, nullptr);
            RECT fr{};
            if (feeds && IsWindowVisible(feeds) && GetWindowRect(feeds, &fr) && Lo(fr, v) < right && Hi(fr, v) > Lo(fr, v))
                right = Lo(fr, v);
        }
        known = true;
    } else {
        AcquireSRWLockShared(&g_wbLock);
        for (const auto& s : g_spans)
            if (s.bar == m.bar && s.measured) {
                right = s.hasClock ? s.clockLeft : Hi(bar, v) - Px(8);
                if (s.hasWidgets && Lo(s.widgets, v) < right && Hi(s.widgets, v) > right - length - Px(2))
                    right = Lo(s.widgets, v);
                if (s.hasTasks) minLeft = s.tasksRight + Px(4);
                known = true;
            }
        ReleaseSRWLockShared(&g_wbLock);
    }
    DWORD offset = 0, sz = sizeof(offset);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"TaskbarOffset", RRF_RT_REG_DWORD, nullptr, &offset, &sz) ==
        ERROR_SUCCESS)
        right -= Px((int)offset);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"SecondaryTaskbarOffset", RRF_RT_REG_DWORD, nullptr, &offset, &sz) ==
        ERROR_SUCCESS)
        right -= Px((int)offset);
    int left = right - length - Px(2), farX = 0;
    bool atFarLeft = !v && (g_farLeft || g_beforeApps || g_afterApps) && FarLeftX(m.bar, m.size.cx, farX);  // horizontal bars only
    if (atFarLeft) left = farX;
    g_dpiBar = nullptr;
    if (!atFarLeft && (!known || length <= 0 || left < minLeft)) { HideMirror(m); return; }
    POINT p = v ? POINT{ bar.left, left } : POINT{ left, bar.top };
    ScreenToClient(m.bar, &p);
    int along = v ? p.y : p.x;
    bool covered = widget::CoveredByOthers(m.wnd);
    if (!covered && Shown(m.wnd) && along == m.lastLeft) return;
    m.lastLeft = along;
    RECT client{};
    GetClientRect(m.bar, &client);
    int x = v ? (int)std::max<LONG>(0, (client.right - m.size.cx) / 2) : p.x;
    SetWindowPos(m.wnd, HWND_TOP, x, v ? p.y : 0, m.size.cx, m.size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// The summary text is the strip's window name, so screen readers still read the levels.
void SetSummary(HWND w) {
    SetWindowTextW(w, g_tipText.empty() ? L"BatteryHub" : g_tipText.c_str());
}

void DestroyMirror(Mirror& m) {
    if (m.wnd && IsWindow(m.wnd)) DestroyWindow(m.wnd);
    m.wnd = nullptr;
}

void SetMeasureMirrors(bool on) {
    AcquireSRWLockExclusive(&g_wbLock);
    bool changed = g_wbMirrors != on;
    g_wbMirrors = on;
    ReleaseSRWLockExclusive(&g_wbLock);
    if (changed && on && g_wbWake) SetEvent(g_wbWake);  // measure the new taskbar now, not in 5 s
}

// DisplayFusion (opt-in, untested without DisplayFusion): its own taskbars on the other monitors are top-level
// windows of class "DFTaskbar:<GUID>" (a new GUID each time DisplayFusion starts; its start button is
// "DFTaskbarStartButtonV2:<GUID>") in DisplayFusion.exe, docked to the monitor's edge as app bars.
bool g_displayFusion = false;

bool IsDisplayFusionTaskbar(HWND w) {
    wchar_t cls[64] = {};
    if (!GetClassNameW(w, cls, ARRAYSIZE(cls)) || wcsncmp(cls, L"DFTaskbar:", 10)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    HANDLE p = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    if (!p) return false;
    wchar_t path[MAX_PATH] = {};
    DWORD n = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(p, 0, path, &n);
    CloseHandle(p);
    if (!ok) return false;
    const wchar_t* exe = wcsrchr(path, L'\\');
    return !_wcsicmp(exe ? exe + 1 : path, L"DisplayFusion.exe");
}

// DisplayFusion's visible taskbars. Only looked for while that option is on (or `always`, for the menu).
std::vector<HWND> DisplayFusionTaskbars(bool always = false) {
    std::vector<HWND> out;
    if (!g_displayFusion && !always) return out;
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        if (IsWindowVisible(w) && IsDisplayFusionTaskbar(w)) reinterpret_cast<std::vector<HWND>*>(lp)->push_back(w);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    return out;
}

std::vector<HWND> SecondaryTaskbars() {
    std::vector<HWND> out;
    for (HWND t = FindWindowExW(nullptr, nullptr, L"Shell_SecondaryTrayWnd", nullptr); t;
         t = FindWindowExW(nullptr, t, L"Shell_SecondaryTrayWnd", nullptr)) {
        if (IsWindowVisible(t)) out.push_back(t);  // horizontal or vertical: PositionMirror handles both
    }
    // DisplayFusion's taskbars count as secondary ones, except on a monitor that already has a Windows taskbar
    // (the main one, or Windows' own secondary taskbar left on), so no monitor gets two strips.
    for (HWND d : DisplayFusionTaskbars()) {
        HMONITOR mon = MonitorFromWindow(d, MONITOR_DEFAULTTONULL);
        bool taken = !mon || (g_taskbar && MonitorFromWindow(g_taskbar, MONITOR_DEFAULTTONULL) == mon);
        for (HWND t : out) taken |= MonitorFromWindow(t, MONITOR_DEFAULTTONULL) == mon;
        if (!taken) out.push_back(d);
    }
    return out;
}

// Keeps one mirror per secondary taskbar: adds them for new monitors, removes them for gone ones.
// Called from Reposition() about once a second; with one monitor it is a single FindWindowEx call.
// A monitor's lasting identity: its device interface name, which survives reboots, Explorer restarts and
// Windows renumbering the displays (falls back to "\\.\DISPLAYn").
std::wstring MonitorId(HMONITOR mon) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi)) return L"";
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME) && dd.DeviceID[0]) return dd.DeviceID;
    return mi.szDevice;
}
std::wstring MonitorId(HWND bar) { return MonitorId(MonitorFromWindow(bar, MONITOR_DEFAULTTONULL)); }

// The model part of a monitor id: "AUO7EAD" in \\?\DISPLAY#AUO7EAD#4&300ab7d&0&UID8388688#{...}.
// A laptop panel gets a different instance path when a MUX / Advanced Optimus switch moves it between the
// integrated and the NVIDIA GPU, so its full id changes from one boot to the next; this part does not.
std::wstring MonitorModel(const std::wstring& id) {
    size_t a = id.find(L"DISPLAY#");
    if (a == std::wstring::npos) return L"";
    a += 8;
    size_t b = id.find(L'#', a);
    return b == std::wstring::npos ? L"" : id.substr(a, b - a);
}

// "Display 3 (right)": the number Windows gives the display and where it sits next to the main one.
std::wstring MonitorLabel(HWND bar) {
    MONITORINFOEXW mi{}, pm{};
    mi.cbSize = pm.cbSize = sizeof(MONITORINFOEXW);
    HMONITOR mon = MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(mon, &mi)) return T(L"Other monitor");
    std::wstring dev = mi.szDevice;
    size_t d = dev.find(L"DISPLAY");
    std::wstring label = d != std::wstring::npos ? TF(L"Display {number}", { { L"number", dev.substr(d + 7) } }) : T(L"Other monitor");
    POINT origin{ 0, 0 };
    if (GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &pm)) {
        int dx = (mi.rcMonitor.left + mi.rcMonitor.right - pm.rcMonitor.left - pm.rcMonitor.right) / 2;
        int dy = (mi.rcMonitor.top + mi.rcMonitor.bottom - pm.rcMonitor.top - pm.rcMonitor.bottom) / 2;
        label += std::wstring(L" (") + T(abs(dx) >= abs(dy) ? (dx < 0 ? L"left" : L"right") : (dy < 0 ? L"above" : L"below")) + L")";
    }
    return label;
}

// Hides or shows the strip on the main taskbar (it keeps running, just out of sight).
void SetPrimaryHidden(bool hide) {
    if (hide == g_primaryHidden || !g_wnd) return;
    g_primaryHidden = hide;
    if (hide) {
        ShowWindow(g_wnd, SW_HIDE);
        ReserveBottom(0);
        if (g_rebar && IsWindow(g_rebar)) {  // Windows 10: give the task buttons their full width back
            RECT r;
            GetClientRect(g_taskbar, &r);
            PostMessageW(g_taskbar, WM_SIZE, SIZE_RESTORED, MAKELPARAM(r.right, r.bottom));
        }
    }
    g_lastW = -1;  // re-place (and show) on the next pass
}

// Destroy untracked strips
void RemoveStrayStrips(HWND bar) {
    std::vector<HWND> stray;
    for (HWND c = FindWindowExW(bar, nullptr, kClass, nullptr); c; c = FindWindowExW(bar, c, kClass, nullptr)) {
        if (c == g_wnd || GetWindowThreadProcessId(c, nullptr) != GetCurrentThreadId()) continue;
        if (std::none_of(g_mirrors.begin(), g_mirrors.end(), [c](const Mirror& m) { return m.wnd == c; })) stray.push_back(c);
    }
    for (HWND c : stray) DestroyWindow(c);
}

void SyncMirrors() {
    if (g_myFinder) return;  // MyFinder: one bar only
    std::vector<HWND> all = g_wnd ? SecondaryTaskbars() : std::vector<HWND>{}, bars;
    bool chosenFound = false;
    if (g_choice == L"all") {
        bars = all;
    } else if (g_choice != L"main") {
        std::vector<std::wstring> ids;
        for (HWND b : all) ids.push_back(MonitorId(b));
        int i = widget::FindMonitor(ids, g_choice);
        if (i >= 0) {
            bars.push_back(all[i]);
            chosenFound = true;
        }
    }
    SetPrimaryHidden(chosenFound);
    for (auto it = g_mirrors.begin(); it != g_mirrors.end();) {
        if (std::find(bars.begin(), bars.end(), it->bar) == bars.end() || !IsWindow(it->wnd)) {
            DestroyMirror(*it);
            it = g_mirrors.erase(it);
        } else {
            ++it;
        }
    }
    for (HWND b : bars) {
        if (std::any_of(g_mirrors.begin(), g_mirrors.end(), [b](const Mirror& m) { return m.bar == b; })) continue;
        Mirror m;
        m.bar = b;
        m.wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, kClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, b, nullptr,
                                g_inst, nullptr);
        if (!m.wnd) continue;
        SetSummary(m.wnd);
        g_mirrors.push_back(m);
        PaintMirror(g_mirrors.back());
    }
    if (g_wnd) {
        RemoveStrayStrips(g_taskbar);
        for (HWND b : all) RemoveStrayStrips(b);
    }
    SetMeasureMirrors(!g_mirrors.empty());
    for (auto& m : g_mirrors) PositionMirror(m);
}

// ---- floating ----

void LoadFloat() {
    if (g_floatLoaded) return;
    g_floatLoaded = true;
    DWORD v = 0, sz = sizeof(v);
    g_floatMode = RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetFloat", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS && v;
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetFloatPos", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) {
        std::wstring f = buf;  // "fx,fy,monitor id"
        size_t a = f.find(L','), b = a == std::wstring::npos ? a : f.find(L',', a + 1);
        if (b != std::wstring::npos) {
            g_floatFx = std::clamp(_wtoi(f.substr(0, a).c_str()), 0, 10000);
            g_floatFy = std::clamp(_wtoi(f.substr(a + 1, b - a - 1).c_str()), 0, 10000);
            g_floatMonitor = f.substr(b + 1);
        }
    }
}

strip_place::Rect WorkArea(HMONITOR mon) {
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    return { mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom };
}

// The monitor the floating strip was saved on, or the main one when that monitor is gone.
HMONITOR FloatMonitor() {
    HMONITOR found = nullptr;
    if (!g_floatMonitor.empty()) {
        struct Find { const std::wstring* id; HMONITOR mon; } f{ &g_floatMonitor, nullptr };
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM lp) -> BOOL {
            auto* f = reinterpret_cast<Find*>(lp);
            if (widget::MonitorIdOf(m) == *f->id) { f->mon = m; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&f));
        found = f.mon;
    }
    return found ? found : MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
}

// Saves where the floating strip (or its copy) is: its monitor and its place in that monitor's work area.
void SaveFloatPos(const RECT& r) {
    HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    strip_place::FloatFractions(WorkArea(mon), r.right - r.left, r.bottom - r.top, Px(12), r.left, r.top, g_floatFx, g_floatFy);
    g_floatMonitor = widget::MonitorIdOf(mon);
    std::wstring v = std::to_wstring(g_floatFx) + L"," + std::to_wstring(g_floatFy) + L"," + g_floatMonitor;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetFloatPos", REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}

// The floating strip is drawn like the taskbar strip, on a plate so it reads over any window.
void PaintFloat() {
    if (!g_float) return;
    const bool plate = g_background;
    g_background = true;
    if (!PaintStrip(g_float, g_taskbar, g_floatHover, g_floatSize, g_floatRects)) g_floatSize = {};
    g_background = plate;
}

// Puts the floating strip at its saved place (made and painted first if needed).
void PlaceFloat() {
    if (!g_float) {
        g_float = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, 0, 0, 1, 1,
                                  nullptr, nullptr, g_inst, nullptr);
        if (!g_float) return;
        SetSummary(g_float);
        PaintFloat();
    }
    if (g_floatSize.cx <= 0 || g_floatSize.cy <= 0) PaintFloat();
    if (g_floatSize.cx <= 0 || g_floatSize.cy <= 0) { ShowWindow(g_float, SW_HIDE); return; }
    strip_place::Rect r = strip_place::FloatRect(WorkArea(FloatMonitor()), g_floatSize.cx, g_floatSize.cy, Px(12), g_floatFx, g_floatFy);
    RECT now{};
    if (IsWindowVisible(g_float) && GetWindowRect(g_float, &now) && now.left == r.left && now.top == r.top &&
        now.right - now.left == g_floatSize.cx && now.bottom - now.top == g_floatSize.cy)
        return;  // already there (Reposition runs often)
    SetWindowPos(g_float, HWND_TOPMOST, r.left, r.top, g_floatSize.cx, g_floatSize.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void DestroyFloat() {
    if (g_float && IsWindow(g_float)) DestroyWindow(g_float);
    g_float = nullptr;
    g_floatSize = {};
    g_floatRects.clear();
    g_floatHover = false;
}

// Floating on or off (saved). On: the taskbar strips go away and the floating one shows; off: the reverse.
void SetFloatMode(bool on) {
    LoadFloat();
    if (on == g_floatMode) return;
    g_floatMode = on;
    DWORD d = on ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetFloat", REG_DWORD, &d, sizeof(d));
    if (on) {
        for (auto& m : g_mirrors) DestroyMirror(m);
        g_mirrors.clear();
        SetMeasureMirrors(false);
        SetPrimaryHidden(true);
    } else {
        DestroyFloat();
        SetPrimaryHidden(false);
    }
}

void PaintAll() {
    Paint();
    for (auto& m : g_mirrors) PaintMirror(m);
    PaintFloat();
}

// ---- hover card ----------------------------------------------------------------------------------
// Resting the mouse on a device opens a small card above it, in the style of the Windows 11 flyouts: the
// device's icon and name, its level in large type with a coloured bar, then a few lines (charging / asleep,
// estimated time to empty, connection). It replaces the plain tooltip, follows the light / dark theme and
// the taskbar's DPI, and lets the mouse through (it never takes focus or clicks).
HWND g_card;
int g_cardItem = -1;   // device shown in the card; -1 = hidden, kCardMessage = the "no devices" text
HWND g_cardStrip;      // strip the card was opened from (primary or a mirror)
constexpr int kCardMessage = -2;
constexpr UINT_PTR kCardTimer = 1;
constexpr UINT_PTR kFinderTimer = 3;  // MyFinder: follow the bar every 125 ms
constexpr UINT_PTR kMotionTimer = 2;  // the charging glyph, and the scenes of the Pixel and Christmas styles
constexpr UINT kCardDelayMs = 400;
const wchar_t* kCardClass = L"WirelessBatteryCard";

const std::vector<RECT>* RectsOf(HWND strip) {
    if (strip == g_wnd) return &g_itemRects;
    if (strip && strip == g_float) return &g_floatRects;
    for (auto& m : g_mirrors)
        if (m.wnd == strip) return &m.itemRects;
    return nullptr;
}

int ItemAt(HWND strip, POINT p) {
    if (g_items.empty()) return kCardMessage;
    const auto* rects = RectsOf(strip);
    if (!rects) return -1;
    for (size_t i = 0; i < rects->size(); i++)
        if (PtInRect(&(*rects)[i], p)) return (int)i;
    return -1;
}

void UpdateMotion();

void HideCard() {
    if (g_cardItem == -1) return;
    g_cardItem = -1;
    if (g_card) ShowWindow(g_card, SW_HIDE);
    UpdateMotion();
}

void ShowCard(HWND strip, int item) {
    const auto* rects = RectsOf(strip);
    bool message = item == kCardMessage;
    if (!rects || (!message && (item < 0 || item >= (int)g_items.size() || item >= (int)rects->size()))) {
        HideCard();
        return;
    }
    if (!g_card) {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc{ sizeof(wc) };
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = g_inst;
            wc.lpszClassName = kCardClass;
            registered = RegisterClassExW(&wc) != 0;
        }
        g_card = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, kCardClass, L"",
                                 WS_POPUP, 0, 0, 1, 1, g_notify, nullptr, g_inst, nullptr);
        if (!g_card) return;
    }
    HWND bar = strip == g_float ? g_float : GetParent(strip);  // floating: the card goes above or below the strip itself
    g_dpiBar = bar;  // Px() at the DPI of the monitor the strip is on

    RECT body{};
    auto cv = strip_view::Card(message ? nullptr : &g_items[item], g_tipText, g_chartOn, LookOf(nullptr, false), body);
    const int W = body.right - body.left, H = body.bottom - body.top;

    // Above the device (below it for a top taskbar, beside it for a left / right one), kept on its monitor.
    RECT ir{};
    if (message) GetClientRect(strip, &ir);
    else ir = (*rects)[item];
    MapWindowPoints(strip, nullptr, reinterpret_cast<POINT*>(&ir), 2);
    RECT br{};
    GetWindowRect(bar, &br);
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(bar, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& mon = mi.rcMonitor;
    int gap = Px(8), x, top;
    bool vertical = br.bottom - br.top > br.right - br.left;
    if (vertical) {
        top = (ir.top + ir.bottom) / 2 - H / 2;
        x = br.left - mon.left < mon.right - br.right ? br.right + gap : br.left - gap - W;
    } else {
        x = (ir.left + ir.right) / 2 - W / 2;
        top = br.top - mon.top > mon.bottom - br.bottom ? br.top - gap - H : br.bottom + gap;
    }
    x = std::max((int)mon.left + gap, std::min(x, (int)mon.right - gap - W));
    top = std::max((int)mon.top + gap, std::min(top, (int)mon.bottom - gap - H));
    g_dpiBar = nullptr;

    const POINT at{ x - body.left, top - body.top };
    Update(g_card, *cv, &at);
    SetWindowPos(g_card, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    g_cardItem = item;
    g_cardStrip = strip;
    UpdateMotion();
}

// Hover highlight for the strip under the mouse: the primary one or a mirror.
void SetHover(HWND h, bool on) {
    if (h && h == g_float) {
        if (g_floatHover == on) return;
        g_floatHover = on;
        PaintFloat();
        return;
    }
    if (h == g_wnd) {
        if (g_hover == on) return;
        g_hover = on;
        if (on) PostMessageW(g_notify, g_hoverMsg, 0, 0);  // refresh levels when the pointer arrives
        Paint();
        widget::Reposition();
        return;
    }
    for (auto& m : g_mirrors)
        if (m.wnd == h && m.hover != on) {
            m.hover = on;
            if (on) PostMessageW(g_notify, g_hoverMsg, 0, 0);
            PaintMirror(m);
            PositionMirror(m);
        }
}

void RepaintOne(HWND h) {
    if (h == g_wnd) PaintStrip(g_wnd, g_taskbar, g_hover, g_size, g_itemRects);
    else if (h && h == g_float) PaintFloat();
    else
        for (auto& m : g_mirrors)
            if (m.wnd == h) {
                g_dpiBar = m.bar;
                PaintStrip(m.wnd, m.bar, m.hover, m.size, m.itemRects);
                g_dpiBar = nullptr;
            }
}

// Runs the motion timer only as fast as something shown needs, and not at all when nothing moves.
unsigned g_motion;
ULONGLONG g_moved, g_quietCheck;
bool g_quiet;
void UpdateMotion() {
    if (!g_wnd) return;
    strip_view::Look look = LookOf(nullptr, g_hoverItem >= 0);
    const unsigned ms = strip_view::Next(g_items, look, g_cardItem != -1);
    if (ms == g_motion) return;
    if (!g_motion) g_moved = GetTickCount64();
    g_motion = ms;
    if (ms) SetTimer(g_wnd, kMotionTimer, ms, nullptr);
    else KillTimer(g_wnd, kMotionTimer);
}
void Animate() {
    const ULONGLONG now = GetTickCount64();
    const unsigned step = (unsigned)std::min<ULONGLONG>(250, now - g_moved);
    g_moved = now;
    if (now - g_quietCheck > 2000) {  // a full-screen game or a locked PC: nobody looks, so nothing is drawn
        g_quietCheck = now;
        QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
        g_quiet = SUCCEEDED(SHQueryUserNotificationState(&q)) && (q == QUNS_NOT_PRESENT || q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_BUSY);
    }
    if (g_quiet || g_dragging) return;
    strip_view::Step(step);
    if (g_floatMode) RepaintOne(g_float);
    else {
        if (!g_primaryHidden) RepaintOne(g_wnd);
        for (auto& m : g_mirrors) RepaintOne(m.wnd);
    }
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip) && g_look != kui::kClassic) ShowCard(g_cardStrip, g_cardItem);
}

// The taskbar a strip sits on (the main one or a mirror's, the main one for the floating strip); null otherwise.
HWND StripBar(HWND h) {
    if (h == g_wnd || (h && h == g_float)) return g_taskbar;  // floating: sized like the main taskbar's strip
    for (const auto& m : g_mirrors)
        if (m.wnd == h) return m.bar;
    return nullptr;
}

// Every strip on a taskbar can be dragged; MyFinder's popup follows MyFinder's bar.
bool CanDrag(HWND h) { return !g_myFinder && StripBar(h) != nullptr; }

std::vector<HWND> SecondaryTaskbars();

// The taskbar under `pt` that can show the strip: the main one or another monitor's.
HWND TaskbarAt(POINT pt) {
    std::vector<HWND> bars = SecondaryTaskbars();
    bars.insert(bars.begin(), g_taskbar);
    for (HWND b : bars) {
        RECT r{};
        if (b && IsWindowVisible(b) && GetWindowRect(b, &r) && PtInRect(&r, pt)) return b;
    }
    return nullptr;
}

LRESULT CALLBACK GhostProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, msg, wp, lp);
}

void DestroyGhost() {
    if (g_ghost) DestroyWindow(g_ghost);
    g_ghost = nullptr;
}

void BeginDrag(HWND h) {
    g_dragging = true;
    KillTimer(h, kCardTimer);
    g_hoverItem = -1;
    HideCard();
    RECT r{}, br{};
    GetWindowRect(h, &r);
    POINT c;
    GetCursorPos(&c);
    g_grabDx = c.x - r.left;
    g_grabDy = c.y - r.top;
    g_dragBar = g_overBar = StripBar(h);
    g_dragVertical = GetWindowRect(g_dragBar, &br) && IsVertical(br);
    g_dragLen = g_dragVertical ? r.bottom - r.top : r.right - r.left;
    g_grabFrac = g_dragLen > 0 ? (double)(g_dragVertical ? g_grabDy : g_grabDx) / g_dragLen : 0.5;
    g_dragFloat = h == g_float;
    if (g_dragFloat) {  // the floating strip moves itself
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32646)));  // IDC_SIZEALL
        return;
    }
    // The copy that follows the mouse: a click-through topmost popup with the strip's picture on a plate, so it
    // reads over the desktop too.
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = GhostProc;
        wc.hInstance = g_inst;
        wc.lpszClassName = L"WirelessBatteryWidgetDrag";
        registered = RegisterClassExW(&wc) != 0;
    }
    DestroyGhost();
    g_ghost = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              L"WirelessBatteryWidgetDrag", L"", WS_POPUP, r.left, r.top, 1, 1, nullptr, nullptr, g_inst, nullptr);
    if (g_ghost) {
        const bool plate = g_background;
        g_background = true;
        g_dpiBar = g_dragBar == g_taskbar ? nullptr : g_dragBar;
        SIZE size{};
        std::vector<RECT> rects;
        bool ok = PaintStrip(g_ghost, g_dragBar, false, size, rects);
        g_dpiBar = nullptr;
        g_background = plate;
        if (ok) SetWindowPos(g_ghost, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else DestroyGhost();
    }
    SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32646)));  // IDC_SIZEALL
}

// Keeps `c` on the taskbar under it, or on the last one it was over: the strip lives only on taskbars, so neither
// its copy nor its drop leaves them. False when there is no taskbar to hold it on.
bool HoldOnTaskbar(POINT& c) {
    if (HWND bar = TaskbarAt(c)) g_overBar = bar;
    RECT br{};
    if (!g_overBar || !IsWindow(g_overBar) || !GetWindowRect(g_overBar, &br)) return false;
    c.x = std::clamp(c.x, br.left, br.right - 1);
    c.y = std::clamp(c.y, br.top, br.bottom - 1);
    return true;
}

bool CtrlDown() { return (GetKeyState(VK_CONTROL) & 0x8000) != 0; }

// The floating strip follows the mouse, kept inside the work area of the monitor under it. A taskbar strip's copy
// slides along the taskbar it is over (or was last over), kept inside it; with Ctrl held it follows the mouse
// anywhere, to be let go on the desktop.
void DragTo(POINT c) {
    if (g_dragFloat) {
        RECT r{};
        GetWindowRect(g_float, &r);
        const int w = r.right - r.left, h = r.bottom - r.top;
        strip_place::Rect work = WorkArea(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST));
        int x = std::clamp((int)(c.x - g_grabDx), work.left, std::max(work.left, work.right - w));
        int y = std::clamp((int)(c.y - g_grabDy), work.top, std::max(work.top, work.bottom - h));
        SetWindowPos(g_float, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    if (g_ghost && CtrlDown()) {
        SetWindowPos(g_ghost, HWND_TOPMOST, c.x - g_grabDx, c.y - g_grabDy, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    if (!g_ghost || !HoldOnTaskbar(c)) return;
    RECT br{}, gr{};
    GetWindowRect(g_overBar, &br);
    GetWindowRect(g_ghost, &gr);
    const int w = gr.right - gr.left, h = gr.bottom - gr.top;
    int x = c.x - g_grabDx, y = c.y - g_grabDy;
    if (IsVertical(br)) {
        x = br.left + (br.right - br.left - w) / 2;
        y = std::clamp(y, (int)br.top, std::max((int)br.top, (int)br.bottom - h));
    } else {
        x = std::clamp(x, (int)br.left, std::max((int)br.left, (int)br.right - w));
        y = br.top + (br.bottom - br.top - h) / 2;
    }
    SetWindowPos(g_ghost, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
}

// Ends a drag. `commit`: the button was let go; otherwise the capture was taken away and the strip stays where it
// was. A taskbar strip let go off the taskbars goes onto the last one it was over, or with Ctrl held floats there;
// the floating strip stays where it was let go, or docks on the taskbar it was let go over.
void Drop(bool commit) {
    g_dragging = false;
    RECT ghostRect{};
    const bool haveGhost = g_ghost && GetWindowRect(g_ghost, &ghostRect);
    DestroyGhost();
    POINT c{};
    const bool got = commit && GetCursorPos(&c);
    HWND over = got ? TaskbarAt(c) : nullptr;
    if (g_dragFloat) {
        g_dragFloat = false;
        RECT r{};
        if (!over) {
            if (got && GetWindowRect(g_float, &r)) SaveFloatPos(r);
            g_dragBar = nullptr;
            return;
        }
        SetFloatMode(false);  // onto a taskbar: docked again, where it was let go
    } else if (got && !over && haveGhost && CtrlDown()) {
        SaveFloatPos(ghostRect);
        SetFloatMode(true);
        g_dragBar = nullptr;
        widget::Reposition();
        return;
    }
    HWND target = over ? over : (got && HoldOnTaskbar(c) ? g_overBar : nullptr);
    if (target) {
        RECT br{};
        GetWindowRect(target, &br);
        strip_place::Taskbar t;
        t.bar = { br.left, br.top, br.right, br.bottom };
        t.vertical = IsVertical(br);
        // The strip's centre where it was let go: the grabbed point stays under the mouse. Moved between a horizontal
        // and a vertical bar, it centres on the mouse.
        int along = t.vertical ? c.y : c.x;
        int centre = t.vertical == g_dragVertical ? along + (int)std::lround((0.5 - g_grabFrac) * g_dragLen) : along;
        // Snap to the nearest spot that is free of the Now Playing strip too, and save that: the battery strip never
        // steps around Now Playing afterwards (Now Playing steps around it), so a drop on top of it would push it away.
        strip_place::Taskbar bars;
        if (t.vertical == g_dragVertical && widget::ReadBar(target, bars, false)) {
            const UINT src = GetDpiForWindow(g_dragBar), dst = GetDpiForWindow(target);
            const int dpi = dst ? (int)dst : 96;
            const int len = MulDiv(g_dragLen, dpi, src ? (int)src : 96);
            const int thick = t.vertical ? br.right - br.left : br.bottom - br.top;
            std::vector<strip_place::Rect> keep;
            for (HWND np = FindWindowExW(target, nullptr, L"WirelessBatteryNowPlaying", nullptr); np;
                 np = FindWindowExW(target, np, L"WirelessBatteryNowPlaying", nullptr)) {
                RECT r{};
                if (IsWindowVisible(np) && GetWindowRect(np, &r) && r.right > r.left) keep.push_back({ r.left, r.top, r.right, r.bottom });
            }
            // Now Playing keeps 4 px from its neighbours; 3 px more cover the saved fraction's rounding.
            int snapped = 0;
            if (strip_place::DropCentre(bars, keep, MulDiv(4, dpi, 96) + 3, centre, len, thick, MulDiv(2, dpi, 96), snapped)) centre = snapped;
        }
        SaveAlong(strip_place::AlongFraction(t, centre));
        // Dropped on another monitor's taskbar: the strip moves there (only that monitor shows it).
        if (target != g_dragBar) {
            std::wstring choice = target == g_taskbar ? L"main" : MonitorId(target);
            if (!choice.empty() && choice != g_choice) {
                g_choice = choice;
                RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetMonitor", REG_SZ, choice.c_str(),
                                (DWORD)((choice.size() + 1) * sizeof(wchar_t)));
            }
        }
        widget::ApplyLeftSpot();  // measure the taskbar apps on the main taskbar too
    }
    g_dragBar = nullptr;
    g_lastLeft = -1;  // settle at the (new) spot
    g_lastW = -1;
    for (auto& m : g_mirrors) m.lastLeft = INT_MIN;
    widget::Reposition();
}

LRESULT CALLBACK WidgetProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_LBUTTONDOWN:
            if (CanDrag(h)) {
                g_pressed = true;
                GetCursorPos(&g_pressAt);
                SetCapture(h);
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (g_dragging && (HWND)lp != h) Drop(false);  // capture taken away (Esc, another window): stays where it was
            g_pressed = false;
            return 0;
        case WM_MOUSEMOVE: {
            if (g_pressed) {
                POINT c;
                GetCursorPos(&c);
                if (!g_dragging && (abs(c.x - g_pressAt.x) > GetSystemMetrics(SM_CXDRAG) ||
                                    abs(c.y - g_pressAt.y) > GetSystemMetrics(SM_CYDRAG)))
                    BeginDrag(h);
                if (g_dragging) {
                    DragTo(c);
                    return 0;
                }
            }
            TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 };
            TrackMouseEvent(&t);
            POINT p{ (short)LOWORD(lp), (short)HIWORD(lp) };
            int k = ItemAt(h, p);
            SetHover(h, true);
            if (k != g_hoverItem || h != g_cardStrip) {
                g_hoverItem = k;
                RepaintOne(h);
                UpdateMotion();
                if (g_cardItem != -1 && k != -1) {
                    ShowCard(h, k);  // already open: follow the mouse to the next device right away
                } else {
                    KillTimer(h, kCardTimer);
                    if (k == -1) HideCard();
                    else SetTimer(h, kCardTimer, kCardDelayMs, nullptr);
                }
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == kCardTimer) {
                KillTimer(h, kCardTimer);
                if (g_hoverItem != -1) ShowCard(h, g_hoverItem);
            } else if (wp == kMotionTimer) {
                Animate();
            } else if (wp == kFinderTimer) {
                widget::Reposition();
            }
            return 0;
        case WM_MOUSELEAVE:
            g_hoverItem = -1;
            SetHover(h, false);
            UpdateMotion();
            KillTimer(h, kCardTimer);
            HideCard();
            return 0;
        case WM_LBUTTONUP:
        case WM_RBUTTONUP: {
            KillTimer(h, kCardTimer);
            HideCard();
            bool dragged = g_dragging;
            g_pressed = false;
            if (dragged) Drop(msg == WM_LBUTTONUP);  // a drag is not a click
            if (msg == WM_LBUTTONUP && GetCapture() == h) ReleaseCapture();
            if (!dragged) {
                // A device reports 1 + its index; an item with its own clickId (the microphone) reports that.
                WPARAM id = 0;
                if (msg == WM_LBUTTONUP) {
                    int k = ItemAt(h, POINT{ (short)LOWORD(lp), (short)HIWORD(lp) });
                    if (k >= 0 && k < (int)g_items.size()) {
                        id = g_items[k].clickId ? (WPARAM)g_items[k].clickId : (WPARAM)(k + 1);
                        strip_view::Splash(g_items[k]);
                    }
                }
                PostMessageW(g_notify, g_clickMsg, id, 0);
            }
            return 0;
        }
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        // MyFinder's strip is a top-level popup: keep it a plain clickable field.
        case WM_SHOWWINDOW:
            if (g_myFinder && lp != 0) return 0;
            break;
        case WM_NCHITTEST:
            if (g_myFinder) return HTCLIENT;
            break;
        case WM_NCLBUTTONDBLCLK:
            if (g_myFinder) return 0;
            break;
        case WM_SYSCOMMAND:
            if (g_myFinder) {
                auto command = wp & 0xfff0;
                if (command == SC_MAXIMIZE || command == SC_MINIMIZE || command == SC_RESTORE || command == SC_MOVE ||
                    command == SC_SIZE)
                    return 0;
            }
            break;
        case WM_ERASEBKGND:
            if (g_myFinder && g_compositionReady) return 1;
            break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Explorer's primary taskbar. Programs that host the notification area themselves (RustyFiles' dock
// with its tray host) create another top-level window of class Shell_TrayWnd in front of Explorer's,
// so the first one FindWindow returns may not be the taskbar. Explorer's is the one with the
// notification area (TrayNotifyWnd) inside.
HWND ExplorerTaskbar() {
    for (HWND t = FindWindowExW(nullptr, nullptr, L"Shell_TrayWnd", nullptr); t;
         t = FindWindowExW(nullptr, t, L"Shell_TrayWnd", nullptr))
        if (FindWindowExW(t, nullptr, L"TrayNotifyWnd", nullptr)) return t;
    return nullptr;
}

// Docks such as MyDockFinder can hide Shell_TrayWnd via cloak, zero alpha or moving it off-screen
// while leaving WS_VISIBLE set; native auto-hide still overlaps the monitor by a 2 px edge.
bool IsTaskbarShown(HWND tb) {
    if (!tb || !IsWindowVisible(tb)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(tb, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
        return false;
    if (GetWindowLongW(tb, GWL_EXSTYLE) & WS_EX_LAYERED) {
        BYTE alpha = 255;
        DWORD flags = 0;
        if (GetLayeredWindowAttributes(tb, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha <= 1)
            return false;
    }
    RECT r{};
    if (!GetWindowRect(tb, &r) || r.right - r.left < 8 || r.bottom - r.top < 8) return false;
    MONITORINFO mi{ sizeof(mi) };
    RECT inter{};
    if (GetMonitorInfoW(MonitorFromWindow(tb, MONITOR_DEFAULTTONEAREST), &mi) &&
        !IntersectRect(&inter, &r, &mi.rcMonitor))
        return false;
    return true;
}

bool IsValidFinderBar(HWND w) {
    if (!w || !IsWindow(w) || !IsWindowVisible(w) || IsIconic(w)) return false;
    RECT r{};
    if (!GetWindowRect(w, &r)) return false;
    int bw = r.right - r.left, bh = r.bottom - r.top;
    return bw >= 8 && bw <= 16384 && bh >= 4 && bh <= 256;
}

HWND FindMyFinderBar() {
    HWND primary = nullptr, fallback = nullptr;
    HMONITOR mainMon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    for (HWND w = FindWindowExW(nullptr, nullptr, L"MyFinderApp", nullptr); w;
         w = FindWindowExW(nullptr, w, L"MyFinderApp", nullptr)) {
        if (!IsValidFinderBar(w)) continue;
        if (!fallback) fallback = w;
        if (!primary && MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST) == mainMon) primary = w;
    }
    return primary ? primary : fallback;
}

}  // namespace

namespace widget {

void SetMyFinder(bool on) {
    if (g_myFinder == on) return;
    Destroy();
    g_myFinder = on;
}

bool HasMyFinder() { return FindMyFinderBar() != nullptr; }

wchar_t DeviceGlyph(DeviceKind kind, bool bluetooth) { return Glyph(kind, bluetooth); }

bool Create(HINSTANCE inst, HWND notifyWnd, UINT clickMsg, UINT hoverMsg, bool lightTheme) {
    Destroy();
    g_taskbar = g_myFinder ? FindMyFinderBar() : ExplorerTaskbar();
    // A taskbar that another program has hidden (e.g. a dock that replaces it) would carry the strip
    // out of sight: report failure so the caller shows tray icons instead, and tries again later.
    if (!g_taskbar || (!g_myFinder && !IsTaskbarShown(g_taskbar))) {
        g_taskbar = nullptr;
        return false;
    }
    RECT tb;
    GetWindowRect(g_taskbar, &tb);
    g_vertical = tb.bottom - tb.top > tb.right - tb.left;  // left / right taskbar: devices stacked in a column
    // Windows 11's taskbar is a XAML island; on Windows 10 the task buttons live in ReBarWindow32
    // and have to be narrowed so they never slide under the widget.
    g_beforeXaml = !g_myFinder && !FindWindowExW(g_taskbar, nullptr, kXamlBridge, nullptr);
    g_rebar = !g_beforeXaml
                  ? nullptr
                  : FindWindowExW(g_taskbar, nullptr, L"ReBarWindow32", nullptr);
    g_notify = notifyWnd;
    g_clickMsg = clickMsg;
    g_hoverMsg = hoverMsg;
    g_light = lightTheme;
    g_inst = inst;

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = WidgetProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = kClass;
        registered = RegisterClassExW(&wc) != 0;
    }
    DWORD exStyle = WS_EX_NOACTIVATE | (g_myFinder ? WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP : WS_EX_LAYERED);
    DWORD style = g_myFinder ? WS_POPUP : WS_CHILD | WS_CLIPSIBLINGS;
    g_wnd = CreateWindowExW(exStyle, kClass, L"", style, 0, 0, 1, 1, g_myFinder ? nullptr : g_taskbar, nullptr, inst, nullptr);
    if (!g_wnd) { g_taskbar = nullptr; return false; }
    if (g_myFinder) {
        g_compositionReady = g_composition.Initialize(g_wnd);
        if (!g_compositionReady) {
            Destroy();
            return false;
        }
        g_finderOrderHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_LOCATIONCHANGE, nullptr, FinderOrderEvent, 0, 0,
                                            WINEVENT_OUTOFCONTEXT);
        g_finderForegroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, FinderOrderEvent,
                                                 0, 0, WINEVENT_OUTOFCONTEXT);
    }

    SetSummary(g_wnd);
    if (!g_myFinder) WatchWidgetsButton(g_taskbar);
    g_lastDpi = Dpi();
    Paint();
    g_lastW = -1;
    if (g_myFinder) {
        g_orderGuard.Start(g_wnd, g_taskbar);
        WatchFinder(g_taskbar);
        SetTimer(g_wnd, kFinderTimer, 125, nullptr);
    }
    Reposition();  // shows the strip once it is drawn and placed; it stays hidden until then
    return true;
}

void Destroy() {
    g_lastValidFinderPlacement = 0;
    g_orderGuard.Stop();
    if (g_finderOrderHook) UnhookWinEvent(g_finderOrderHook);
    if (g_finderForegroundHook) UnhookWinEvent(g_finderForegroundHook);
    g_finderOrderHook = g_finderForegroundHook = nullptr;
    g_finderOrderQueued = false;
    WatchFinder(nullptr);
    g_anchorLeft = -1;
    if (g_rebar && IsWindow(g_rebar) && g_taskbar && IsWindow(g_taskbar)) {
        // Let Explorer lay the task buttons out again over the full width.
        RECT r;
        GetClientRect(g_taskbar, &r);
        PostMessageW(g_taskbar, WM_SIZE, SIZE_RESTORED, MAKELPARAM(r.right, r.bottom));
    }
    g_rebar = nullptr;
    ReserveBottom(0);  // give the taskbar its full height back
    g_fill = false;
    for (auto& m : g_mirrors) DestroyMirror(m);
    g_mirrors.clear();
    SetMeasureMirrors(false);
    DestroyFloat();
    g_primaryHidden = false;  // the next Create() decides again
    if (g_wbWake) WatchWidgetsButton(nullptr);
    if (g_card) { DestroyWindow(g_card); g_card = nullptr; }
    g_cardItem = g_hoverItem = -1;
    g_cardStrip = nullptr;
    g_composition.Reset();
    g_compositionReady = false;
    if (g_wnd) { DestroyWindow(g_wnd); g_wnd = nullptr; }
    g_motion = 0;  // its timer went with the window
    g_taskbar = nullptr;
    g_hover = false;
    g_painted = false;
    g_size = {};
    g_paintedBarClient = {};
}

bool Alive() {
    if (!(g_wnd && IsWindow(g_wnd) && g_taskbar && IsWindow(g_taskbar) && (!g_myFinder || g_compositionReady))) return false;
    // Attached at sign-in before Windows 11 had put its XAML content on the taskbar: attach again, on top of it.
    if (g_beforeXaml && FindWindowExW(g_taskbar, nullptr, kXamlBridge, nullptr)) return false;
    if (g_myFinder) {
        if (!IsValidFinderBar(g_taskbar)) {
            HWND better = FindMyFinderBar();
            if (better && better != g_taskbar) return false;
        }
        return true;
    }
    // The strip is a child of Explorer's taskbar, so it is invisible whenever the taskbar is hidden
    // (RustyFiles' dock mode and similar taskbar replacements hide it with SWP_HIDEWINDOW). Once it has
    // stayed hidden for a moment, report the strip as gone so Reconcile() falls back to tray icons,
    // which such docks show. Auto-hide keeps the window visible (it only slides away), so it is unaffected.
    static ULONGLONG hiddenSince = 0;
    if (IsTaskbarShown(g_taskbar)) {
        hiddenSince = 0;
        return true;
    }
    ULONGLONG now = GetTickCount64();
    if (!hiddenSince) hiddenSince = now;
    return now - hiddenSince < 2000;
}

void Redraw() {
    PaintAll();
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip)) ShowCard(g_cardStrip, g_cardItem);
}

void SetLook(int style) {
    if (style == g_look) return;
    g_look = style;
    strip_view::Forget();
    UpdateMotion();
    PaintAll();
    if (g_wnd) Reposition();
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip)) ShowCard(g_cardStrip, g_cardItem);
}

void SetAnimateCharging(bool on) {
    g_animateCharging = on;
    UpdateMotion();
    PaintAll();
    if (g_wnd) Reposition();
}

void SetItems(const std::vector<WidgetItem>& items, const std::wstring& tooltip) {
    g_items = items;
    if (tooltip != g_tipText) {
        g_tipText = tooltip;
        if (g_wnd) SetSummary(g_wnd);
        for (const auto& m : g_mirrors) SetSummary(m.wnd);
        if (g_float) SetSummary(g_float);
    }
    PaintAll();
    Reposition();
    UpdateMotion();
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip)) {  // keep an open card up to date
        if (g_cardItem == kCardMessage ? g_items.empty() : g_cardItem < (int)g_items.size()) ShowCard(g_cardStrip, g_cardItem);
        else HideCard();
    }
}

void SetCardChart(bool chart) {
    g_chartOn = chart;
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip)) ShowCard(g_cardStrip, g_cardItem);
}

void SetLightTheme(bool light) {
    if (g_myFinder) {  // follow the glyphs MyFinder draws, not the Windows theme
        auto foreground = FinderForeground(g_taskbar);
        if (foreground != myfinder::Foreground::Unknown) light = foreground == myfinder::Foreground::Dark;
    }
    g_light = light;
    PaintAll();
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip)) ShowCard(g_cardStrip, g_cardItem);
}

void RefreshAccent() {
    if (g_cardItem != -1 && g_cardStrip && IsWindow(g_cardStrip)) ShowCard(g_cardStrip, g_cardItem);
}

void SetBackground(bool on) {
    g_background = on;
    PaintAll();
}

// One line of text with the strip's content (PR #369, for status bars such as YASB): glyph, level, a bolt
// while charging, "~" for a last known value and "!" when low.
std::wstring ItemsToText(const std::vector<WidgetItem>& items) {
    std::wstring out;
    for (const auto& it : items) {
        if (!out.empty()) out += L"  ";
        out += ItemGlyph(it);
        out += L' ';
        if (it.dim && it.percent >= 0) out += L'~';
        out += !it.text.empty() ? it.text : it.percent >= 0 ? std::to_wstring(it.percent) + L"%" : L"?";
        if (it.charging) {
            out += L' ';
            out += kBolt;
        }
        if (it.low) out += L'!';
    }
    return out;
}

void SetConnectionIcons(bool on) {
    g_connectionIcons = on;
    PaintAll();
    if (g_wnd) Reposition();
}

void SetStyle(Style style) {
    g_style = style;
    PaintAll();
    if (g_wnd) Reposition();
}

void SetShowPercentSign(bool on) {
    g_showPercentSign = on;
    PaintAll();
    if (g_wnd) Reposition();
}

void SetSmall(bool on) {
    if (on == g_small) return;
    g_small = on;
    PaintAll();
    if (g_wnd) Reposition();
}

void SetShowLevelBar(bool on) {
    g_showLevelBar = on;
    PaintAll();
    if (g_wnd) Reposition();
}

void SetMakeRoom(bool on) {
    g_makeRoom = on;
    g_lastW = -1;  // force a re-position
    if (g_wnd) Reposition();
}

void SetVerticalPlace(VerticalPlace place) {
    g_place = place;
    if (g_wnd) Reposition();
}

bool Vertical() { return g_wnd && g_vertical; }

void ApplyLeftSpot() {
    // The last two: crowding checks the task buttons, and a dragged spot steps around them.
    bool on = g_farLeft || g_beforeApps || g_afterApps || g_ringWhenCrowded || LoadAlong() >= 0;
    AcquireSRWLockExclusive(&g_wbLock);
    g_wbFarLeft = on;  // measure the primary taskbar too
    ReleaseSRWLockExclusive(&g_wbLock);
    if (on && g_wbWake) SetEvent(g_wbWake);  // measure the taskbar now, not in 5 s
    if (g_wnd) Reposition();
}

void SetFarLeft(bool on) {
    g_farLeft = on;
    ApplyLeftSpot();
}

void SetBeforeApps(bool on) {
    g_beforeApps = on;
    ApplyLeftSpot();
}

void SetAfterApps(bool on) {
    g_afterApps = on;
    ApplyLeftSpot();
}

void SetHeightOffset(int px) {
    g_heightOffset = std::clamp(px, -40, 40);
    if (!g_wnd) return;
    Paint();
    PaintAll();
}

void SetRingWhenCrowded(bool on) {
    g_ringWhenCrowded = on;
    if (!on && g_autoRing) {
        g_autoRing = false;
        if (g_wnd) { Paint(); PaintAll(); }
    }
    ApplyLeftSpot();
}

void SetMonitorChoice(const std::wstring& choice) {
    g_choice = choice.empty() ? L"all" : choice;
    SyncMirrors();  // adds, removes or hides strips right away
    if (g_wnd) Reposition();
}

void SetDisplayFusionTaskbars(bool on) {
    g_displayFusion = on;
    SyncMirrors();
    if (g_wnd) Reposition();
}

bool DisplayFusionRunning() { return !DisplayFusionTaskbars(true).empty(); }

int FindMonitor(const std::vector<std::wstring>& ids, const std::wstring& choice) {
    for (size_t i = 0; i < ids.size(); i++)
        if (ids[i] == choice) return (int)i;
    std::wstring model = MonitorModel(choice);
    int found = -1;
    if (!model.empty())
        for (size_t i = 0; i < ids.size(); i++)
            if (MonitorModel(ids[i]) == model) {
                if (found >= 0) return -1;  // two monitors of that model: can't tell which one was chosen
                found = (int)i;
            }
    return found;
}

std::vector<MonitorOption> OtherMonitors() {
    std::vector<MonitorOption> out;
    for (HWND b : SecondaryTaskbars()) out.push_back({ MonitorId(b), MonitorLabel(b) });
    std::sort(out.begin(), out.end(), [](const MonitorOption& a, const MonitorOption& b) { return a.label < b.label; });
    return out;
}

// Other apps can put their own small windows into the taskbar next to the notification area (network
// graphs, countdowns, ...). They are visible child windows of the taskbar owned by neither Explorer nor
// us. Starting at `edge` (where the strip's trailing side would go), steps past every such window packed
// against it, so the strips sit side by side. A window already sitting next to the edge keeps its spot
// and the strip goes beside it. If another app does the same, the first of the two to re-position takes
// the outer spot and the other one then stays put, so they settle within a second.
// Other apps' small widgets on `taskbar` (screen rectangles): the taskbar's own child windows, and (from PR
// #1970) top-level windows of other apps that float over the taskbar, lying entirely inside it (e.g. a monitor
// gadget docked onto the taskbar). Neither Explorer's windows nor our own count.
std::vector<RECT> OtherAppWidgets(HWND taskbar, const RECT& bar, bool vertical) {
    DWORD explorer = 0, pid = 0;
    GetWindowThreadProcessId(taskbar, &explorer);
    const DWORD self = GetCurrentProcessId();
    const LONG span = vertical ? bar.bottom - bar.top : bar.right - bar.left;
    std::vector<RECT> others;
    auto consider = [&](HWND c, bool topLevel) {
        if (!IsWindowVisible(c)) return;
        GetWindowThreadProcessId(c, &pid);
        RECT r;
        if (pid == explorer || pid == self || !GetWindowRect(c, &r) || r.right <= r.left || r.bottom <= r.top) return;
        // A window docked over the taskbar has to be topmost to show there; anything else is just behind it.
        if (topLevel && (!(GetWindowLongW(c, GWL_EXSTYLE) & WS_EX_TOPMOST) || r.left < bar.left || r.right > bar.right ||
                         r.top < bar.top || r.bottom > bar.bottom))
            return;
        if ((vertical ? r.bottom - r.top : r.right - r.left) > span / 3) return;  // not a small widget
        others.push_back(r);
    };
    for (HWND c = GetWindow(taskbar, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) consider(c, false);
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) consider(w, true);
    return others;
}

int StepPastOtherWidgets(int edge, const RECT& bar, bool vertical, bool rtl) {
    if (!g_makeRoom || !g_wnd) return edge;
    std::vector<RECT> others = OtherAppWidgets(g_taskbar, bar, vertical);
    for (int pass = 0; pass < 8; pass++) {
        bool moved = false;
        for (const RECT& r : others) {
            if (vertical) {
                if (r.right > bar.left && r.left < bar.right && r.bottom >= edge - Px(16) && r.bottom <= edge + Px(4) &&
                    r.top < edge)
                    edge = r.top, moved = true;
            } else if (r.bottom > bar.top && r.top < bar.bottom) {
                if (!rtl && r.right >= edge - Px(16) && r.right <= edge + Px(4) && r.left < edge)
                    edge = r.left, moved = true;
                else if (rtl && r.left <= edge + Px(16) && r.left >= edge - Px(4) && r.right > edge)
                    edge = r.right, moved = true;
            }
        }
        if (!moved) break;
    }
    return edge;
}

std::wstring MonitorIdAt(POINT pt) {
    HWND under = GetAncestor(WindowFromPoint(pt), GA_ROOT);
    wchar_t cls[32] = {};
    if (!under || !GetClassNameW(under, cls, ARRAYSIZE(cls))) return L"";
    if (wcscmp(cls, L"Shell_TrayWnd") && wcscmp(cls, L"Shell_SecondaryTrayWnd") && !(g_displayFusion && IsDisplayFusionTaskbar(under)))
        return L"";
    return MonitorId(under);
}

int TaskbarCount() { return 1 + (int)SecondaryTaskbars().size(); }

bool Reposition() {
    if (!Alive()) return false;
    if (g_dragging) return true;  // the mouse places the strip until the drop
    LoadFloat();
    if (g_floatMode && !g_myFinder) {  // floating: only the desktop popup shows
        SetPrimaryHidden(true);
        PlaceFloat();
        return true;
    }
    SyncMirrors();
    if (g_primaryHidden) return true;  // only another monitor's taskbar shows the strip
    if (g_myFinder) {
        if (Dpi() != g_lastDpi) { g_lastDpi = Dpi(); Paint(); }
        auto foreground = FinderForeground(g_taskbar);
        if (foreground != myfinder::Foreground::Unknown && g_light != (foreground == myfinder::Foreground::Dark)) {
            g_light = foreground == myfinder::Foreground::Dark;
            Paint();
        }
        RECT bar{};
        const auto now = GetTickCount64();
        const bool keepPlacement = IsWindowVisible(g_wnd) && g_lastValidFinderPlacement && now - g_lastValidFinderPlacement < 400;
        if (!GetClientRect(g_taskbar, &bar) || !IsWindowVisible(g_taskbar) || IsIconic(g_taskbar) || bar.right <= 0 ||
            bar.bottom <= 0) {
            if (!keepPlacement && IsWindowVisible(g_wnd)) ShowWindow(g_wnd, SW_HIDE);
            return true;
        }
        if (!g_painted || bar.bottom != g_size.cy) Paint();
        RECT screenBar;
        GetWindowRect(g_taskbar, &screenBar);
        int edge = FinderEdge(g_taskbar, screenBar);
        int left = edge - g_size.cx - Px(8);
        if (edge < 0 || left < 0) {  // not sampled yet, or no indicators found: stay hidden
            if (!keepPlacement && IsWindowVisible(g_wnd)) ShowWindow(g_wnd, SW_HIDE);
            return true;
        }
        g_lastValidFinderPlacement = now;
        POINT origin{ left, 0 };
        ClientToScreen(g_taskbar, &origin);
        const bool hostTopmost = (GetWindowLongPtrW(g_taskbar, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        const bool stripTopmost = (GetWindowLongPtrW(g_wnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (hostTopmost != stripTopmost)
            SetWindowPos(g_wnd, hostTopmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        HWND above = GetWindow(g_taskbar, GW_HWNDPREV);
        UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (!IsWindowVisible(g_wnd)) flags |= SWP_SHOWWINDOW;
        if (!FinderAboveStrip()) flags |= SWP_NOZORDER;
        else if (!above || ((GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) != hostTopmost)
            above = hostTopmost ? HWND_TOPMOST : HWND_TOP;
        RECT current{};
        GetWindowRect(g_wnd, &current);
        if (current.left == origin.x && current.top == origin.y) flags |= SWP_NOMOVE;
        if (current.right - current.left == g_size.cx && current.bottom - current.top == g_size.cy) flags |= SWP_NOSIZE;
        // An unchanged visible strip needs no window-manager transaction.
        if ((flags & (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER)) != (SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER) ||
            (flags & SWP_SHOWWINDOW))
            SetWindowPos(g_wnd, above, origin.x, origin.y, g_size.cx, g_size.cy, flags);
        return true;
    }
    RECT bar{}, client{};
    if (!GetWindowRect(g_taskbar, &bar) || !GetClientRect(g_taskbar, &client)) return true;
    int clientW = client.right - client.left, clientH = client.bottom - client.top;
    if (clientW <= 0 || clientH <= 0) return true;  // taskbar not laid out yet
    // The taskbar can be moved between a horizontal and a vertical edge while the app runs.
    bool vertical = bar.bottom - bar.top > bar.right - bar.left;
    int dpi = Dpi();
    if (!g_painted || g_size.cx <= 0 || g_size.cy <= 0 || dpi != g_lastDpi || vertical != g_vertical ||
        g_paintedBarClient.cx != clientW || g_paintedBarClient.cy != clientH) {
        g_lastDpi = dpi;
        g_vertical = vertical;
        Paint();
    }
    if (!g_painted || g_size.cx <= 0 || g_size.cy <= 0) return true;
    RECT dragged{};
    if (DraggedRect(g_taskbar, g_size, dragged)) {  // dropped there with the mouse
        ReserveBottom(0);
        if (g_fill || g_autoRing) {
            g_fill = g_autoRing = false;
            Paint();
            return true;  // placed on the next pass, at the new size
        }
        POINT p = DraggedClientPos(g_taskbar, dragged, g_size, vertical);
        const int along = vertical ? p.y : p.x;
        // Windows 10: the task buttons stop short of the strip when it sits among them.
        if (!vertical && g_rebar && IsWindow(g_rebar) && !(GetWindowLongW(g_taskbar, GWL_EXSTYLE) & WS_EX_LAYOUTRTL)) {
            RECT rr;
            GetWindowRect(g_rebar, &rr);
            POINT tl{ rr.left, rr.top };
            ScreenToClient(g_taskbar, &tl);
            if (tl.x + (rr.right - rr.left) > p.x && p.x > tl.x) MoveWindow(g_rebar, tl.x, tl.y, p.x - tl.x, rr.bottom - rr.top, TRUE);
        }
        bool covered = CoveredByOthers(g_wnd);
        const int len = vertical ? g_size.cy : g_size.cx;
        if (!covered && Shown(g_wnd) && EqualRect(&bar, &g_lastBar) && g_lastW == len && g_lastLeft == along) return true;
        g_lastBar = bar;
        g_lastTray = RECT{};
        g_lastW = len;
        g_lastLeft = along;
        SetWindowPos(g_wnd, HWND_TOP, p.x, p.y, g_size.cx, g_size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return true;
    }
    HWND tray = FindWindowExW(g_taskbar, nullptr, L"TrayNotifyWnd", nullptr);
    RECT tr{};
    if (!tray || !GetWindowRect(tray, &tr)) return true;
    if (tr.right <= tr.left || tr.bottom <= tr.top) return true;
    if (tr.right <= bar.left || tr.left >= bar.right || tr.bottom <= bar.top || tr.top >= bar.bottom)
        return true;
    if (g_vertical) {
        // Left or right taskbar (PR #321): the column sits just above the notification area, centred in
        // the bar's width.
        POINT anchor{ bar.left, StepPastOtherWidgets(tr.top, bar, true, false) };
        ScreenToClient(g_taskbar, &anchor);
        int top = anchor.y - g_size.cy - Px(2);
        DWORD offset = 0, osz = sizeof(offset);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"TaskbarOffset", RRF_RT_REG_DWORD, nullptr, &offset,
                         &osz) == ERROR_SUCCESS)
            top -= Px((int)offset);
        top = std::clamp(top, 0, (int)std::max<LONG>(0, client.bottom - g_size.cy));
        // Windows 11: the centred task list grows down to the tray and would end up under the column.
        // When that happens, move to the free end of the bar above the first button, if the column fits.
        // The menu can also pin the column to the top, keep it above the tray, or give it the bottom of the bar.
        AcquireSRWLockShared(&g_wbLock);
        Column col = g_column;
        ReleaseSRWLockShared(&g_wbLock);
        bool bottom = g_place == widget::VerticalPlace::Bottom && !g_rebar && g_size.cy > 0 &&
                      g_size.cy < client.bottom / 2;
        bool wasReserved = g_reserved;  // the content has had a pass to move up
        ReserveBottom(bottom ? g_size.cy : 0);
        COLORREF fill = 0;
        bool sampled = bottom && wasReserved && SampleBarColor(bar, bar.bottom - g_size.cy, fill);
        bool changed = sampled && (!g_fill || abs(GetRValue(fill) - GetRValue(g_fillColor)) > 4 ||
                                   abs(GetGValue(fill) - GetGValue(g_fillColor)) > 4 ||
                                   abs(GetBValue(fill) - GetBValue(g_fillColor)) > 4);
        if (changed || (!bottom && g_fill)) {
            g_fill = bottom;
            g_fillColor = fill;
            Paint();
        }
        if (bottom) {
            top = client.bottom - g_size.cy;
        } else if (g_place == widget::VerticalPlace::Top) {
            top = 0;
        } else if (g_place == widget::VerticalPlace::Auto && !g_rebar && col.bar == g_taskbar && col.measured &&
                   col.any) {
            POINT first{ bar.left, col.top }, last{ bar.left, col.bottom };
            ScreenToClient(g_taskbar, &first);
            ScreenToClient(g_taskbar, &last);
            if (last.y > top && first.y < top + g_size.cy && g_size.cy + Px(2) <= first.y) top = 0;
        }
        int left = (int)std::max<LONG>(0, (client.right - g_size.cx) / 2);
        // Windows 10: shorten the task-button area when it would reach behind the column.
        if (g_rebar && IsWindow(g_rebar)) {
            RECT rr{};
            GetWindowRect(g_rebar, &rr);
            POINT tl{ rr.left, rr.top };
            ScreenToClient(g_taskbar, &tl);
            if (tl.y < top && tl.y + (rr.bottom - rr.top) > top)
                MoveWindow(g_rebar, tl.x, tl.y, rr.right - rr.left, top - tl.y, TRUE);
        }
        bool covered = CoveredByOthers(g_wnd);
        if (!covered && Shown(g_wnd) && EqualRect(&tr, &g_lastTray) && EqualRect(&bar, &g_lastBar) &&
            g_lastW == g_size.cy && g_lastLeft == top)
            return true;
        g_lastTray = tr;
        g_lastBar = bar;
        g_lastW = g_size.cy;
        g_lastLeft = top;
        SetWindowPos(g_wnd, HWND_TOP, left, top, g_size.cx, g_size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return true;
    }
    ReserveBottom(0);  // the taskbar was moved from a vertical edge to a horizontal one
    if (g_fill) { g_fill = false; Paint(); }
    // Right-to-left Windows (Hebrew, Arabic) mirrors the taskbar: client x runs from the screen's right
    // edge, so a window's client-space left edge is its screen-space right edge.
    bool rtl = GetWindowLongW(g_taskbar, GWL_EXSTYLE) & WS_EX_LAYOUTRTL;
    int edge = rtl ? tr.right : tr.left;  // screen x we sit next to
    // Windows 10: News and Interests / Weather sits immediately left of the tray. The window that hosts it
    // depends on the build: ShellFeedsTaskbarViewWindow on some, DynamicContent2 on others (e.g. 19045,
    // where the search highlights button is DynamicContent1). Both are direct children of the taskbar and
    // only a visible one counts. Its rectangle is read on every pass because the weather text changes its
    // width, so the widget follows it.
    if (!rtl)
        for (const wchar_t* cls : { L"ShellFeedsTaskbarViewWindow", L"DynamicContent2" }) {
            HWND feeds = FindWindowExW(g_taskbar, nullptr, cls, nullptr);
            if (!feeds || !IsWindowVisible(feeds)) continue;
            RECT fr;
            GetWindowRect(feeds, &fr);
            if (fr.left < edge && fr.right > fr.left) edge = fr.left;
        }
    // Step past the Widgets button when it sits where we would go.
    RECT wb = WidgetsButtonRect();
    if (wb.right > wb.left && wb.top < bar.bottom && wb.bottom > bar.top &&
        (rtl ? wb.left < edge + g_size.cx + Px(2) && wb.right > edge : wb.right > edge - g_size.cx - Px(2) && wb.left < edge))
        edge = rtl ? wb.right : wb.left;
    edge = StepPastOtherWidgets(edge, bar, false, rtl);
    POINT p{ edge, bar.top };
    ScreenToClient(g_taskbar, &p);
    int left = p.x - g_size.cx - Px(2);
    g_anchorLeft = left;

    // Optional user override in DPI-independent pixels (e.g. for custom padding).
    DWORD customOffset = 0, sz = sizeof(customOffset);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"TaskbarOffset",
                     RRF_RT_REG_DWORD, nullptr, &customOffset, &sz) == ERROR_SUCCESS) {
        left -= Px((int)customOffset);
    }

    // Clamp only out-of-range positions. At x=0 the widget can be obscured by Start/XAML,
    // so prefer its previous valid position or the space beside a normally anchored tray (#2993).
    RECT taskbarClient{};
    if (GetClientRect(g_taskbar, &taskbarClient)) {
        left = RecoverHorizontalWidgetX(left, g_size.cx, taskbarClient.right - taskbarClient.left,
                                        tr.right - tr.left, g_lastLeft, Px(2));
    } else if (left < 0 && g_lastLeft >= 0) {
        left = g_lastLeft;
    }

    int farX = 0;
    bool atFarLeft = !rtl && (g_farLeft || g_beforeApps || g_afterApps) && FarLeftX(g_taskbar, g_size.cx, farX);
    // Not enough room: the strip would reach over the task buttons. The narrower ring style is used until there is
    // room again for the chosen style (with some slack, so it does not flip back and forth).
    if (!rtl && !atFarLeft && g_ringWhenCrowded && g_style == widget::Style::Icon) {
        int tasksRight = INT_MIN;
        AcquireSRWLockShared(&g_wbLock);
        for (const auto& sp : g_spans)
            if (sp.bar == g_taskbar && sp.measured && sp.hasTasks) tasksRight = sp.tasksRight;
        ReleaseSRWLockShared(&g_wbLock);
        if (tasksRight != INT_MIN) {
            POINT tp{ tasksRight, bar.top };
            ScreenToClient(g_taskbar, &tp);
            int fullLeft = left + g_size.cx - std::max<int>(g_fullWidth, (int)g_size.cx);
            bool crowded = left < tp.x + Px(2);
            bool roomy = fullLeft >= tp.x + Px(16);
            if (!g_autoRing && crowded) { g_autoRing = true; Paint(); PaintAll(); return true; }
            if (g_autoRing && roomy) { g_autoRing = false; Paint(); PaintAll(); return true; }
        }
    } else if (g_autoRing && (g_style != widget::Style::Icon || !g_ringWhenCrowded)) {
        g_autoRing = false;
    }
    if (atFarLeft) {
        POINT fp{ farX, bar.top };
        ScreenToClient(g_taskbar, &fp);
        left = fp.x;
    }

    // Windows 10: Explorer re-expands the task buttons on its own layout passes; narrow them again.
    if (!atFarLeft && g_rebar && IsWindow(g_rebar)) {
        RECT rr;
        GetWindowRect(g_rebar, &rr);
        POINT tl{ rtl ? rr.right : rr.left, rr.top };
        ScreenToClient(g_taskbar, &tl);
        if (tl.x + (rr.right - rr.left) > left && left > tl.x)
            MoveWindow(g_rebar, tl.x, tl.y, left - tl.x, rr.bottom - rr.top, TRUE);
    }

    // Keep us above the taskbar's own content (our sibling windows).
    bool covered = CoveredByOthers(g_wnd);
    if (!covered && Shown(g_wnd) && EqualRect(&tr, &g_lastTray) && EqualRect(&bar, &g_lastBar) &&
        EqualRect(&wb, &g_lastWidgets) && g_lastW == g_size.cx && g_lastLeft == left)
        return true;
    g_lastTray = tr;
    g_lastWidgets = wb;
    g_lastBar = bar;
    g_lastW = g_size.cx;
    g_lastLeft = left;
    SetWindowPos(g_wnd, HWND_TOP, left, 0, g_size.cx, g_size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return true;
}

// ---- for other strips on the taskbar (the Now Playing strip) ----------------------------------------------------

void MeasureTaskbars(const std::vector<HWND>& bars) {
    AcquireSRWLockExclusive(&g_wbLock);
    bool changed = g_wbExtra != bars;
    g_wbExtra = bars;
    ReleaseSRWLockExclusive(&g_wbLock);
    if (!bars.empty()) StartLookupThread();
    if (changed && g_wbWake) SetEvent(g_wbWake);  // measure the new taskbars now, not in a few seconds
}

bool CoveredByOthers(HWND w) {
    const DWORD self = GetCurrentProcessId();
    for (HWND above = GetWindow(w, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(above, &pid);
        if (pid != self) return true;
    }
    return false;
}

bool ReadBar(HWND bar, strip_place::Taskbar& out, bool withStrips) {
    RECT br{};
    if (!bar || !IsWindow(bar) || !IsWindowVisible(bar) || !GetWindowRect(bar, &br) || br.right <= br.left || br.bottom <= br.top)
        return false;
    auto conv = [](const RECT& r) { return strip_place::Rect{ r.left, r.top, r.right, r.bottom }; };
    out = strip_place::Taskbar{};
    out.bar = conv(br);
    const bool v = out.vertical = IsVertical(br);
    out.rtl = !v && (GetWindowLongW(bar, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    // The far end of the bar from `at` on (the clock / notification area and everything after it).
    auto trayFrom = [&](int at) {
        out.hasTray = true;
        out.tray = v ? strip_place::Rect{ br.left, at, br.right, br.bottom }
                 : out.rtl ? strip_place::Rect{ br.left, br.top, at, br.bottom } : strip_place::Rect{ at, br.top, br.right, br.bottom };
    };
    const UINT dpi = GetDpiForWindow(bar);
    const int endInset = MulDiv(8, dpi ? (int)dpi : 96, 96);
    const int barEnd = v ? br.bottom - endInset : out.rtl ? br.left + endInset : br.right - endInset;
    // The notification area: a real window on the main taskbar (and on StartAllBack's secondary ones).
    HWND tray = FindWindowExW(bar, nullptr, L"TrayNotifyWnd", nullptr);
    RECT tr{};
    if (tray && IsWindowVisible(tray) && GetWindowRect(tray, &tr) && tr.right > tr.left && tr.bottom > tr.top) {
        out.hasTray = true;
        out.tray = conv(tr);
    } else if (!IsXamlTaskbar(bar)) {  // Windows 10 secondary taskbar: the clock is a child window (absent when off)
        HWND clock = FindWindowExW(bar, nullptr, L"ClockButton", nullptr);
        RECT cr{};
        trayFrom(clock && IsWindowVisible(clock) && GetWindowRect(clock, &cr) ? (v ? cr.top : out.rtl ? cr.right : cr.left) : barEnd);
    }
    // Windows 11 keeps its buttons in XAML: the lookup thread's last UI Automation reading (none on Windows 10,
    // where the task buttons are not known and "after the apps" falls back to next to the levels).
    AcquireSRWLockShared(&g_wbLock);
    for (const auto& s : g_spans)
        if (s.bar == bar && s.measured) {
            if (!out.hasTray) trayFrom(!s.hasClock ? barEnd : out.rtl ? s.clockRight : s.clockLeft);
            if (s.hasApps) {
                out.hasApps = true;
                out.apps = v ? strip_place::Rect{ br.left, s.appsLo, br.right, s.appsHi } : strip_place::Rect{ s.appsLo, br.top, s.appsHi, br.bottom };
            }
            if (s.hasWidgets) out.others.push_back(conv(s.widgets));
        }
    ReleaseSRWLockShared(&g_wbLock);
    if (bar == g_taskbar) {
        RECT wb = WidgetsButtonRect();
        if (wb.right > wb.left) out.others.push_back(conv(wb));
    }
    // Windows 10 News and Interests / weather, next to the tray.
    for (const wchar_t* cls : { L"ShellFeedsTaskbarViewWindow", L"DynamicContent2" }) {
        HWND feeds = FindWindowExW(bar, nullptr, cls, nullptr);
        RECT fr{};
        if (feeds && IsWindowVisible(feeds) && GetWindowRect(feeds, &fr) && fr.right > fr.left) out.others.push_back(conv(fr));
    }
    // Windows 10's Start button is a window of its own (Windows 11's is in the apps measured above).
    if (!IsXamlTaskbar(bar)) {
        HWND start = FindWindowExW(bar, nullptr, L"Start", nullptr);
        RECT sr{};
        if (start && IsWindowVisible(start) && GetWindowRect(start, &sr) && sr.right > sr.left) out.others.push_back(conv(sr));
    }
    // The battery strip (or its copy on this monitor's taskbar), and other apps' widgets while "Make room" is on.
    for (HWND c = withStrips ? FindWindowExW(bar, nullptr, kClass, nullptr) : nullptr; c; c = FindWindowExW(bar, c, kClass, nullptr)) {
        RECT r{};
        if (IsWindowVisible(c) && GetWindowRect(c, &r) && r.right > r.left) out.others.push_back(conv(r));
    }
    if (g_makeRoom)
        for (const RECT& r : OtherAppWidgets(bar, br, v)) out.others.push_back(conv(r));
    return true;
}

bool ReadTaskbar(HWND bar, strip_place::Taskbar& out) { return ReadBar(bar, out, true); }

void ClearDraggedSpot() {
    if (g_floatMode) {  // a placement from the menu puts a floating strip back on the taskbar
        SetFloatMode(false);
        Reposition();
    }
    if (LoadAlong() < 0) return;
    SaveAlong(-1);
    g_lastW = -1;
    for (auto& m : g_mirrors) m.lastLeft = INT_MIN;
    ApplyLeftSpot();
}

bool HasDraggedSpot() { return LoadAlong() >= 0; }

const std::wstring& MonitorChoice() { return g_choice; }

std::vector<HWND> OtherTaskbars() { return SecondaryTaskbars(); }

std::wstring MonitorIdOf(HMONITOR mon) { return MonitorId(mon); }

std::wstring TaskbarMonitorId(HWND bar) { return MonitorId(bar); }

bool AccentColor(COLORREF& c) {
    Rgb rgb{};
    if (!TaskbarAccent(rgb)) return false;
    c = RGB(rgb.r, rgb.g, rgb.b);
    return true;
}

}  // namespace widget
