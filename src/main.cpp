// BatteryHub - tray app showing the battery level of wireless mice, headsets and Bluetooth devices.
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <dbt.h>
#include <initguid.h>
#include <hidclass.h>
#include <bthdef.h>
#include <bluetoothapis.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "device_aliases.h"
#include "drivers/hidpp_events.h"
#include "hid_listener.h"
#include "alert_rules.h"
#include "voltage_charge.h"
#include "devices.h"
#include "drivers/drivers.h"
#include "battery_history.h"
#include "battery_state.h"
#include "battery_intelligence.h"
#include "dashboard.h"
#include "charge_estimate.h"
#include "coarse_level.h"
#include "i18n.h"
#include "json_output.h"
#include "labels.h"
#include "reading_freshness.h"
#include "status_json.h"
#include "refresh_policy.h"
#include "memory_trim.h"
#include "greeting.h"
#include "xmas_lights.h"
#include "xmas_tree.h"
#include "device_prefs.h"
#include "icon_image.h"
#include "report.h"
#include "offset_dialog.h"
#include "widget.h"
#include "app_version.h"
#include "krispy_menu.h"
#include "krispy_ui.h"
#include "krispy_win.h"
#include "small_art.h"
#include "startup.h"
#include "strip_view.h"
#include "game_overlay.h"
#include "update_win.h"
#include "update_apply.h"
#include "audio_mute.h"
#include "hotkey_model.h"
#include "menu_devices.h"
#include "settings_window.h"
#include "shortcuts_dialog.h"
#include "headset_settings.h"
#include "drivers/headsetcontrol.h"
#include "now_playing.h"
#include "packaged.h"
#include "flags.h"

void SetAutoDetectEnabled(bool on);  // src/drivers/autodetect.cpp
#include "app_volume.h"
#include "volume_popup.h"
#include "controller_idle.h"
#include "controller_idle_model.h"

namespace {

constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_RESULTS = WM_APP + 2;
constexpr UINT WM_WIDGET_CLICK = WM_APP + 3;
constexpr UINT WM_DEVICE_EVENT = WM_APP + 4;  // lParam: ms to wait before polling (PR #535)
constexpr UINT WM_MIC_STATE = WM_APP + 5;     // default microphone muted/unmuted; wParam 1: the device changed
constexpr UINT WM_IDLE_DISCONNECTED = WM_APP + 6;  // lParam: new IdleNotice (a controller was disconnected)
constexpr UINT WM_HSC_RESULT = WM_APP + 40;   // a headset setting finished; lParam: hsc::ApplyResult* (deleted here)
constexpr UINT WM_WIDGET_HOVER = WM_APP + 7;  // pointer entered the taskbar level strip
constexpr UINT WM_MIXER_STATE = WM_APP + 8;  // from app_volume: the master volume (or the device) changed
constexpr UINT_PTR TIMER_DEBOUNCE = 1;
constexpr UINT_PTR TIMER_WIDGET = 2;
constexpr UINT_PTR TIMER_ALERT_ICON = 3;
constexpr UINT_PTR TIMER_RESUME = 4;
constexpr UINT_PTR TIMER_MIXER_HOVER = 5;  // while the mouse is over the mixer tray icon: has it left?
constexpr UINT_PTR TIMER_TRAY_PROMOTE = 6;  // a tray icon the user just turned on: move it out of the overflow
constexpr GUID kConsoleDisplayStateGuid = {
    0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 }
};
// "Check battery every" choices in seconds; 60 is the default. A poll resets an awake device's sleep timer,
// so a device only sleeps if its timer is shorter than the interval.
constexpr DWORD POLL_SECONDS[] = { 30, 60, 120, 300, 600, 900, 1800, 3600 };
constexpr int LOW_BATTERY = 20;
constexpr UINT PLACEHOLDER_ID = 1;
constexpr UINT ALERT_ICON_ID = 2;
// Keyboard shortcuts: RegisterHotKey id = index in g_bindings + 1. The default mute shortcuts use
// Ctrl+Alt+Shift rather than Ctrl+Alt: Ctrl+Alt is AltGr on many keyboard layouts (German AltGr+M types the
// micro sign, Hungarian AltGr+D a D with stroke), and Ctrl+K and friends belong to apps.
constexpr int MAX_HOTKEYS = 64;
static_assert(hotkeys::kAlt == MOD_ALT && hotkeys::kCtrl == MOD_CONTROL && hotkeys::kShift == MOD_SHIFT && hotkeys::kWin == MOD_WIN,
              "hotkey_model.h modifier bits match RegisterHotKey");
constexpr UINT MIC_ICON_ID = 3;  // tray icon showing whether the default microphone is muted
constexpr UINT MIXER_ICON_ID = 4;  // tray icon with the master volume; click: the "App volumes" mixer

enum MenuId : UINT { ID_REFRESH = 100, ID_EXIT, ID_DASHBOARD, ID_SETTINGS, ID_UPDATE, ID_DEVICE_HELP, ID_SUPPORT, ID_DEVICE_FIRST = 1000 };
bool g_displayFusionBars = false;  // "Also on DisplayFusion taskbars" (off by default)
enum DeviceCmd : UINT { DEV_TOGGLE, DEV_MONITOR, DEV_HISTORY, DEV_DASHBOARD, DEV_SETTINGS, DEV_STRIDE = 8 };
// A headset's "Headset settings": ID_HSC_FIRST + device index * kSlotCount + headset_settings slot (first 64 devices).
constexpr UINT ID_HSC_FIRST = 0xE000, HSC_MAX_DEVICES = 64;
constexpr UINT ID_NOW_PLAYING_FIRST = 0xD000;  // Now Playing's position menu (now_playing::kMenuIds ids)
// "Icon colour" presets (0xRRGGBB) and their names; "Automatic" and "Custom colour..." are separate entries.
const int kIconColors[] = { 0xE81123, 0xF7630C, 0xFFB900, 0x16C60C, 0x0078D4, 0x00B7C3, 0x8E44AD, 0xE3008C };
const wchar_t* const kIconColorNames[] = { L"Red", L"Orange", L"Yellow", L"Green", L"Blue", L"Teal", L"Purple", L"Pink" };
// "Red at or below" levels; 15 is the default.
const int kWarnLevels[] = { 50, 40, 30, 20, 15, 10, 5 };
// Where every release is listed, for "Install another version...".
const wchar_t* kReleasesPage = L"https://git.krisgfx.com/krisgfx/Wireless-Device-Battery-Monitor/releases";

const wchar_t* kAppName = L"BatteryHub";

const wchar_t* kSettingsKey = L"Software\\WirelessBattery";

HINSTANCE g_inst;
HWND g_hwnd;
HANDLE g_refreshEvt, g_stopEvt, g_worker;
// Push-event emitters (PR #535): a Logitech mouse switched on behind a receiver that stays plugged in
// produces no Windows event, so without them it would only show up at the next poll.
std::vector<std::unique_ptr<IEventSource>> g_sources;
struct WindowRefreshSink final : IRefreshSink {
    // Called on a listener thread: hand it to the window, which debounces it like a USB change.
    void RequestRefresh(std::uint32_t delayMs) override { PostMessageW(g_hwnd, WM_DEVICE_EVENT, 0, (LPARAM)delayMs); }
} g_refreshSink;
UINT g_taskbarCreatedMsg;
bool g_lightTaskbar;
// Skip device reads while the PC is idle, so they cannot keep the screen awake (PR #4275, opt-in).
std::atomic<bool> g_idleAwarePolling{ false };
void UpdateEventSources();  // starts or stops the HID event listener to match it
bool g_myFinder = false;  // widget mode on MyDockFinder's bar instead of the taskbar (PR #251)
bool g_wantWidget = true;      // user's choice: taskbar widget (default) or tray icons
bool g_useWidget = false;      // what is actually shown right now
bool g_hideLastKnown = false;  // hide (last known) / asleep devices from taskbar and tray
bool g_trayWhenEmpty = false;  // taskbar mode: swap the strip for the tray placeholder while no device is shown
bool g_emptyToTray = false;    // that swap is in effect right now
bool g_showDisconnectedDevices = false;  // opt-in, explicit driver-reported offline devices only
bool g_dimSleeping = true;  // dim a sleeping device's last known value (menu option, on by default)
bool g_recordHistory = true;  // save readings for "Battery history..." (menu option, on by default)
int g_chargeLimit = 0;        // "Notify when charged to" 80/85/90%, 0 = off (the default)
int g_defaultThreshold = alerts::kDefaultThreshold;  // "Default battery alert", kDisabled = off
bool g_chargedAlert = true;   // "fully charged" notification (PR #3946, menu option)
bool g_tieredAlerts = true;   // extra low-battery warnings at 10% and 5% (PR #3946, menu option)
std::vector<hotkeys::Binding> g_bindings;  // keyboard shortcuts (registry "Hotkeys"); both mute ones off by default
int g_registeredHotkeys = 0;                // hotkey ids 1..this may be registered
bool g_headsetControls = false;  // "Headset controls (HeadsetControl)": per-headset settings submenus (off by default)
bool g_micIcon = false;       // tray icon with the default microphone's state, click to mute (menu option, off by default)
bool g_micIconAdded = false;
HICON g_micIconHandle = nullptr;
bool g_mixerIcon = false;     // tray icon with the master volume that opens the "App volumes" mixer (menu option, off by default)
bool g_mixerIconAdded = false;
HICON g_mixerIconHandle = nullptr;
int g_mixerIconState = INT_MIN;  // app_volume::TrayIconState last drawn (INT_MIN: nothing yet)
std::wstring g_mixerIconDevice;  // and the device named in its tooltip
bool g_mixerWheelWatch = false;  // raw mouse input registered while the mouse is over the icon (for the wheel)
int g_mixerWheelRemainder = 0, g_mixerWheelPct = 0;
ULONGLONG g_mixerWheelTick = 0;  // the last wheel step: until the snapshot catches up, steps add to g_mixerWheelPct
bool g_micInStrip = false;    // the microphone's state as one more item in the taskbar strip (menu option, off by default)
int g_micState = -1;          // default microphone: 1 muted, 0 on, -1 none; kept current while the icon or the item is on
bool g_shortRuntimeAlert = true;  // "charge today" notification when the time-to-empty is under 12 h (menu option)
bool g_hoverChart = true;      // 24-hour chart in the card shown when the mouse rests on a device
bool g_animateCharging = false;  // charging icons fill in a loop on the taskbar (menu option, PR #2463)
bool g_trayDeviceIcons = false;  // tray icons show the device symbol + level bar instead of the number (PR #1632)
bool g_runtimeWidget = false;  // optionally show estimated remaining hours instead of % in taskbar widget
std::wstring g_widgetMonitor = L"all";  // which taskbars show the widget: "all", "main" or one monitor id
bool g_widgetBackground = false;  // draw a plate behind the taskbar text (transparent taskbar themes)
bool g_showPercentSign = true;  // include '%' in taskbar battery labels (menu option)
bool g_smallStrip = false;      // Classic: icons and numbers in the size of version 1.1.4 (option)
bool g_showLevelBar = false;    // thin level bar under percentage in Icon style (option)
bool g_splitEarbuds = true;     // earbuds that report both sides: one strip item per side, marked L / R (option)
widget::Style g_widgetStyle = widget::Style::Icon;  // "Battery style" on the taskbar; the fourth style, Tray, is !g_wantWidget
bool g_connectionIcons = false;  // wireless mark for 2.4 GHz devices (menu option, PR #2277)
bool g_makeRoom = true;      // step past other apps' taskbar widgets (menu option)
// "Position on the taskbar": distance from the notification area in DPI-independent pixels. Stored as
// the TaskbarOffset value the widget has always read, so a value set by hand keeps working.
const int POSITION_OFFSETS[] = { 0, 40, 80, 120, 160, 200 };
widget::VerticalPlace g_verticalPlace = widget::VerticalPlace::Auto;  // column position on a left / right taskbar
bool g_farLeft = false;      // widget at the left end of the taskbar instead of next to the clock (menu option)
bool g_beforeApps = false;   // widget just left of the taskbar apps (menu option, PR #760)
bool g_afterApps = false;    // widget just right of the last taskbar app ("next to the icons", menu option)
bool g_ringWhenCrowded = false;  // opt-in: the narrower ring style while the widget would cover task buttons (menu option)
int g_heightOffset = 0;      // "Height on the taskbar": DPI-independent pixels, - up / + down
// "Height on the taskbar" choices.
const int HEIGHT_OFFSETS[] = { -15, -10, -5, 0, 5, 10, 15 };
// The strip's microphone item reports this id when clicked (devices report 1 + their index).
constexpr WPARAM kMicClickId = 0x10000;
std::vector<std::wstring> g_stripKeys;  // the device behind each of the strip's items (earbuds can have several)
void RefreshSoon(UINT ms);
bool g_autoDetect = false;  // "Try to read unknown devices": shared protocol families on unclaimed devices (off by default)
bool g_psBtFullReports = false;  // opt-in: switch Bluetooth DS4/DualSense to full reports for immediate battery level (off by default)
bool g_keepMouseLastKnown = false;  // with "Hide last known", still show mice (menu option, PR #1422)
bool g_brandColors = false;  // off by default; known brands get their color (Razer green, Logitech blue, ...)
std::atomic<DWORD> g_pollIntervalMs{ 60 * 1000 };  // set from the menu, read by the worker thread
bool g_trackSince = false, g_trackAwake = false;  // "Battery tracking" menu, off by default
bool g_trackEmpty = false;  // Display settings: time to empty in the menu and tooltips, off by default
bool g_demo = false;         // --demo (see DemoDevices)
bool g_trace = false;        // --trace: one line per poll in %TEMP%\wirelessbattery-trace.log (PR #303)
std::atomic<long> g_lastCount{ 0 };  // devices in the previous poll, to spot one that went missing

// Battery tracking: when each device was last charged and roughly how long it was awake since.
// One REG_BINARY value per device key under HKCU\Software\WirelessBattery\ChargeTracker.
const wchar_t* kTrackerKey = L"Software\\WirelessBattery\\ChargeTracker";
struct ChargeRecord {
    ULONGLONG since = 0;     // when the last charge ended, in seconds since 1601 (0 = not yet)
    ULONGLONG awakeSec = 0;  // seconds awake since then
    LONGLONG lastPct = -1;   // last live level (a jump up means it was charged)
};

struct TrayEntry {
    UINT uid = 0;
    DeviceStatus st;
    battery_state::Reading reading;  // last confirmed percentage and its receiver identity
    ULONGLONG lastSeen = 0;
    bool added = false;
    bool lowWarned = false;
    alerts::ChargedLatch chargedLatch;
    int missStreak = 0;      // consecutive polls the device was missing from (PR #303)
    bool limitWarned = false;  // "unplug at 80%" already shown during this charge
    bool shortWarned = false;  // "charge today" already shown during this discharge
    charge::Tracker charge;    // readings of the current charge, for "full in ~40 min"
    std::wstring iconSig;    // what the current icon shows, to avoid needless redraws
    HICON icon = nullptr;
    ChargeRecord chargeRecord;  // battery tracking (PR #3648)
    bool chargeLoaded = false;
};
std::map<std::wstring, TrayEntry> g_entries;

// The text the "No battery info" menu copies, shaped like the GitHub device-request form.
std::wstring UnsupportedReport(const DeviceStatus& status) {
    std::wstring vid, pid;
    if (status.key.compare(0, 12, L"unsupported:") == 0) {
        std::wstring ids = status.key.substr(12);
        size_t colon = ids.find(L':');
        if (colon != std::wstring::npos) {
            vid = ids.substr(0, colon);
            pid = ids.substr(colon + 1);
        }
    }
    std::wstring name = status.name;
    size_t suffix = name.rfind(L" (");
    if (suffix != std::wstring::npos && !name.empty() && name.back() == L')') name = name.substr(0, suffix);
    const wchar_t* kind = L"other";
    switch (status.kind) {
        case DeviceKind::Mouse: kind = L"mouse"; break;
        case DeviceKind::Touchpad: kind = L"touchpad"; break;
        case DeviceKind::Keyboard: kind = L"keyboard"; break;
        case DeviceKind::Headset: kind = L"headset"; break;
        case DeviceKind::Gamepad: kind = L"controller"; break;
        default: break;
    }
    std::wstring text = L"Device: " + name + L"\nType: " + kind + L"\nIDs " + vid + L":" + pid + L"\nHID: ";
    bool first = true;
    for (const auto& collection : EnumHid()) {
        if (Hex4(collection.vid) != vid || Hex4(collection.pid) != pid) continue;
        wchar_t line[96];
        swprintf(line, 96, L"%sif%d %04X:%04X %u/%u/%u", first ? L"" : L", ", collection.iface, collection.page(),
                 collection.usage(), collection.inLen(), collection.outLen(), collection.featLen());
        text += line;
        first = false;
    }
    if (first) text += L"(no HID collections found)";
    return text;
}

void CopyText(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* target = GlobalLock(memory)) {
            memcpy(target, text.c_str(), bytes);
            GlobalUnlock(memory);
            if (!SetClipboardData(CF_UNICODETEXT, memory)) GlobalFree(memory);
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}
std::vector<DeviceStatus> g_unsupported;  // seen wireless mice / keyboards without a battery driver, menu only (PR #2463)
std::map<std::wstring, alerts::LowLatch> g_alertLatches;  // survive transient removal of a device
#ifdef KRISPY_SHOTS
const wchar_t* g_menuShots = nullptr;  // test builds: save the menus as pictures instead of opening them
float g_menuShotScale = 1;
#endif
int g_style = 0;  // kui::Style: Classic, Pixel or Christmas
bool g_windowsIcons = true;  // Classic: devices as Windows' own symbols (the default), not our drawings
bool g_alertIconAdded = false;  // short-lived tray icon for widget-mode notifications
bool g_placeholder = false;
HICON g_placeholderIcon = nullptr;
ULONGLONG g_lastPollTick = 0;  // when the previous poll's results arrived

ULONGLONG NowSec() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return (((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000000;
}

// A new charge cycle starts while the device charges or is full on power, when it is first seen, or when its level
// rose by 10 points or more (no charging flag, or charged while the app was closed). Each answered poll adds up to
// one interval awake.
void TrackCharge(TrayEntry& e, const DeviceStatus& s, ULONGLONG sampleMs) {
    ChargeRecord& r = e.chargeRecord;
    if (!e.chargeLoaded) {
        DWORD sz = sizeof(r);
        LSTATUS st = RegGetValueW(HKEY_CURRENT_USER, kTrackerKey, s.key.c_str(), RRF_RT_REG_BINARY, nullptr, &r, &sz);
        if (st != ERROR_SUCCESS || sz != sizeof(r))
            r = ChargeRecord{};
        e.chargeLoaded = true;
    }
    ChargeRecord before = r;
    bool awake = s.connected && !s.asleep && s.percent >= 0;
    if (s.charging || s.full || !r.since || (awake && r.lastPct >= 0 && s.percent >= r.lastPct + 10)) {
        r.since = s.reportSeconds > 0 ? static_cast<ULONGLONG>(s.reportSeconds) + 11644473600ULL : NowSec();
        r.awakeSec = 0;
    } else if (awake) {
        r.awakeSec += sampleMs / 1000;
    }
    if (awake) r.lastPct = s.percent;
    if (memcmp(&before, &r, sizeof(r)) != 0)
        RegSetKeyValueW(HKEY_CURRENT_USER, kTrackerKey, s.key.c_str(), REG_BINARY, &r, sizeof(r));
}

std::wstring Duration(ULONGLONG sec) {
    std::wstring d = std::to_wstring(sec / 86400), h = std::to_wstring(sec / 3600 % 24);
    std::wstring m = std::to_wstring(sec / 60 % 60);
    if (sec >= 86400) return TF(L"{days} d {hours} h", { { L"days", d }, { L"hours", h } });
    if (sec >= 3600) return TF(L"{hours} h {minutes} min", { { L"hours", h }, { L"minutes", m } });
    return TF(L"{minutes} min", { { L"minutes", m } });
}

// User-supplied names are presentation-only, keyed by stable DeviceStatus.key.
// Driver identity, HID polling, brand detection and device diagnostics are unchanged.
aliases::AliasMap g_aliases;

std::wstring DisplayName(const TrayEntry& e) {
    return aliases::DisplayName(g_aliases, e.st.key, e.st.name);
}

void LoadAliases() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"DeviceAliases", RRF_RT_REG_MULTI_SZ,
                     nullptr, nullptr, &size) != ERROR_SUCCESS) return;
    if (size < 2 * sizeof(wchar_t) || size > 128 * 1024 || size % sizeof(wchar_t)) return;
    std::vector<wchar_t> data(size / sizeof(wchar_t), 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"DeviceAliases", RRF_RT_REG_MULTI_SZ,
                     nullptr, data.data(), &size) == ERROR_SUCCESS)
        g_aliases = aliases::Decode(data.data(), size / sizeof(wchar_t));
}

void SaveAliases() {
    auto data = aliases::Encode(g_aliases);
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"DeviceAliases", REG_MULTI_SZ,
                    data.data(), (DWORD)(data.size() * sizeof(wchar_t)));
}

// ---- helpers ----------------------------------------------------------------------------------

UINT StableId(const std::wstring& key) {
    UINT h = 2166136261u;
    for (wchar_t c : key) { h ^= c; h *= 16777619u; }
    return (h & 0x7FFFFFFF) | 0x100;
}

bool ReadLightTaskbar() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v != 0;
    return false;
}

void ApplyMenuTheme(bool light) {
    using SetPreferredAppModeFn = int(WINAPI*)(int);
    using FlushMenuThemesFn = void(WINAPI*)();
    static HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static auto setMode = ux ? (SetPreferredAppModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135)) : nullptr;
    static auto flush = ux ? (FlushMenuThemesFn)GetProcAddress(ux, MAKEINTRESOURCEA(136)) : nullptr;
    if (setMode) setMode(light ? 3 : 2);
    if (flush) flush();
}

// Small Windows 11 icons (Segoe Fluent Icons, Segoe MDL2 Assets on Windows 10) in the menu's icon column,
// drawn in the menu's text colour for the light or dark theme. The menu stays the native Windows menu;
// check marks and radio marks keep their own column. The bitmaps live until the object goes away.
// Only for the Windows menu that a screen reader gets: the redesigned one draws its own (krispy_menu.h).
class MenuIcons {
  public:
    explicit MenuIcons(bool light) : light_(light) {
        BOOL reader = FALSE;
        SystemParametersInfoW(SPI_GETSCREENREADER, 0, &reader, 0);
        if (!reader) return;
        UINT dpi = GetDpiForWindow(g_hwnd);
        size_ = MulDiv(16, dpi ? (int)dpi : 96, 96);
        for (const wchar_t* face : { L"Segoe Fluent Icons", L"Segoe MDL2 Assets" }) {
            HFONT f = CreateFontW(-size_, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
            HDC dc = CreateCompatibleDC(nullptr);
            HGDIOBJ old = SelectObject(dc, f);
            wchar_t got[LF_FACESIZE] = {};
            GetTextFaceW(dc, LF_FACESIZE, got);
            SelectObject(dc, old);
            DeleteDC(dc);
            if (!_wcsicmp(got, face)) { font_ = f; break; }
            DeleteObject(f);
        }
    }
    ~MenuIcons() {
        for (HBITMAP b : bitmaps_) DeleteObject(b);
        if (font_) DeleteObject(font_);
    }
    MenuIcons(const MenuIcons&) = delete;
    MenuIcons& operator=(const MenuIcons&) = delete;

    // `item` is a command id, or a position when `byPosition` (submenus have no command id).
    void Set(HMENU menu, UINT item, bool byPosition, wchar_t glyph) {
        HBITMAP b = Make(glyph);
        if (!b) return;
        MENUITEMINFOW mii{ sizeof(mii) };
        mii.fMask = MIIM_BITMAP;
        mii.hbmpItem = b;
        SetMenuItemInfoW(menu, item, byPosition ? TRUE : FALSE, &mii);
    }
    void SetLast(HMENU menu, wchar_t glyph) { Set(menu, (UINT)GetMenuItemCount(menu) - 1, true, glyph); }

  private:
    HBITMAP Make(wchar_t glyph) {
        if (!font_) return nullptr;
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), size_, -size_, 1, 32, BI_RGB };
        void* bits = nullptr;
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp) { DeleteDC(dc); return nullptr; }
        HGDIOBJ ob = SelectObject(dc, bmp);
        HGDIOBJ of = SelectObject(dc, font_);
        memset(bits, 0, (size_t)size_ * size_ * 4);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT r{ 0, 0, size_, size_ };
        wchar_t s[2] = { glyph, 0 };
        DrawTextW(dc, s, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();
        // white-on-black coverage -> premultiplied alpha in the menu text colour
        const int c = light_ ? 0x1B : 0xF2;
        auto* p = static_cast<DWORD*>(bits);
        for (int i = 0; i < size_ * size_; i++) {
            int a = ((p[i] & 0xFF) + ((p[i] >> 8) & 0xFF) + ((p[i] >> 16) & 0xFF)) / 3;
            int v = c * a / 255;
            p[i] = ((DWORD)a << 24) | ((DWORD)v << 16) | ((DWORD)v << 8) | (DWORD)v;
        }
        SelectObject(dc, of);
        SelectObject(dc, ob);
        DeleteDC(dc);
        bitmaps_.push_back(bmp);
        return bmp;
    }
    bool light_;
    int size_ = 16;
    HFONT font_ = nullptr;
    std::vector<HBITMAP> bitmaps_;
};

std::wstring ExePath() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    return p;
}

// Devices the user chose to hide (by key), stored as a REG_MULTI_SZ.
std::set<std::wstring> g_hidden;

void LoadHidden() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"HiddenDevices", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || !size)
        return;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"HiddenDevices", RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) g_hidden.insert(p);
}

void SaveHidden() {
    std::wstring multi;
    for (const auto& k : g_hidden) { multi += k; multi.push_back(L'\0'); }
    multi.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"HiddenDevices", REG_MULTI_SZ, multi.data(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

bool IsHidden(const std::wstring& key) { return g_hidden.count(key) != 0; }

// The user's left-to-right order (device keys), stored as a REG_MULTI_SZ. Devices not in it follow
// in the default order (by type, then name).
std::vector<std::wstring> g_order;

void LoadOrder() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"DeviceOrder", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || !size)
        return;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"DeviceOrder", RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) g_order.push_back(p);
}

void SaveOrder() {
    if (g_order.size() > 64) g_order.resize(64);  // forget long-gone devices
    std::wstring multi;
    for (const auto& k : g_order) { multi += k; multi.push_back(L'\0'); }
    multi.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"DeviceOrder", REG_MULTI_SZ, multi.data(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

battery_state::View ViewFor(const TrayEntry& e) {
    return battery_state::Resolve(e.st, e.reading, GetTickCount64(), g_pollIntervalMs, g_dimSleeping);
}

// Low colours, estimates and "since charge" need a live reading from receiver-bound devices. Others keep
// showing them while they sleep.
bool Usable(const TrayEntry& e, const battery_state::View& view) {
    return view.live || (!e.st.rawReportPolicy && e.st.connected);
}

bool IsEntryHidden(const TrayEntry& e) {
    return battery_state::Hidden(ViewFor(e), e.st.kind, e.reading.percent >= 0, IsHidden(e.st.key),
                                 g_showDisconnectedDevices, g_hideLastKnown, g_keepMouseLastKnown);
}

bool ShouldDim(const DeviceStatus& s) {
    // An explicitly offline device keeps its dimmed "x", whatever the sleeping-device choice is.
    if (!s.connected) return true;
    // A sleeping device has no fresh reading: keep the last one, optionally at full brightness.
    if (s.asleep && !g_dimSleeping) return false;
    return s.percent < 0;
}

bool LoadBoolSetting(const wchar_t* name, bool defaultVal) {
    DWORD v = defaultVal ? 1 : 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v != 0;
}

void SaveBoolSetting(const wchar_t* name, bool on) {
    DWORD v = on ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name, REG_DWORD, &v, sizeof(v));
}

// A REG_MULTI_SZ with one "device-key<TAB>threshold" entry per override.
// Threshold -1 disables alerts; a missing key uses the default 20%.
std::map<std::wstring, int> g_alertOverrides;

void LoadAlertThresholds() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"AlertThresholds", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size < 2 * sizeof(wchar_t) || size > 128 * 1024) return;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"AlertThresholds", RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS)
        return;
    size_t limit = size / sizeof(wchar_t);
    for (size_t i = 0; i < limit && buf[i];) {
        size_t end = i;
        while (end < limit && buf[end]) ++end;
        if (end == limit) break;
        std::wstring item(buf.data() + i, end - i);
        size_t sep = item.rfind(L'\t');
        if (sep != std::wstring::npos && sep != 0) {
            std::wstring value = item.substr(sep + 1);
            wchar_t* tail = nullptr;
            long n = std::wcstol(value.c_str(), &tail, 10);
            if (tail != value.c_str() && *tail == 0 && n >= -1 && n <= 40 && alerts::ValidOverride((int)n))
                g_alertOverrides[item.substr(0, sep)] = (int)n;
        }
        i = end + 1;
    }
}

void SaveAlertThresholds() {
    std::wstring multi;
    for (const auto& [key, threshold] : g_alertOverrides) {
        multi += key + L"\t" + std::to_wstring(threshold);
        multi.push_back(L'\0');
    }
    multi.push_back(L'\0');
    if (multi.size() == 1) multi.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"AlertThresholds", REG_MULTI_SZ,
                    multi.data(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

bool LoadWidgetMode() { return LoadBoolSetting(L"TaskbarWidget", true); }
void SaveWidgetMode(bool on) { SaveBoolSetting(L"TaskbarWidget", on); }
bool LoadHideLastKnown() { return LoadBoolSetting(L"HideLastKnownDevices", false); }
void SaveHideLastKnown(bool on) { SaveBoolSetting(L"HideLastKnownDevices", on); }
bool LoadTrayWhenEmpty() { return LoadBoolSetting(L"MoveToTrayWhenEmpty", false); }
void SaveTrayWhenEmpty(bool on) { SaveBoolSetting(L"MoveToTrayWhenEmpty", on); }
bool LoadShowDisconnectedDevices() { return LoadBoolSetting(L"ShowDisconnectedDevices", false); }
void SaveShowDisconnectedDevices(bool on) { SaveBoolSetting(L"ShowDisconnectedDevices", on); }
bool LoadDimSleeping() { return LoadBoolSetting(L"DimSleepingDevices", true); }
void SaveDimSleeping(bool on) { SaveBoolSetting(L"DimSleepingDevices", on); }
bool LoadRecordHistory() { return LoadBoolSetting(L"RecordBatteryHistory", true); }
bool LoadMakeRoom() { return LoadBoolSetting(L"MakeRoomForOtherWidgets", true); }
void SaveMakeRoom(bool on) { SaveBoolSetting(L"MakeRoomForOtherWidgets", on); }
// Signed: stored as a DWORD, read back as int, so negative values move the widget towards the tray.
int LoadTaskbarOffset() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"TaskbarOffset", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return (int)v;
}
void SaveTaskbarOffset(int px) {
    DWORD v = (DWORD)px;
    if (px) RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"TaskbarOffset", REG_DWORD, &v, sizeof(v));
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"TaskbarOffset");
}
bool LoadRuntimeWidget() { return LoadBoolSetting(L"EstimatedRuntimeInWidget", false); }
bool LoadWidgetBackground() { return LoadBoolSetting(L"WidgetBackground", false); }
void SaveWidgetBackground(bool on) { SaveBoolSetting(L"WidgetBackground", on); }
std::wstring LoadWidgetMonitor() {
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetMonitor", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS && buf[0])
        return buf;
    return LoadBoolSetting(L"OtherTaskbars", true) ? L"all" : L"main";  // the earlier on/off toggle
}
void SaveWidgetMonitor(const std::wstring& v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetMonitor", REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
void SetWidgetMonitor(const std::wstring& v) {
    g_widgetMonitor = v;
    SaveWidgetMonitor(v);
    widget::SetMonitorChoice(v);
}
// "Battery style" on the taskbar. It replaced two switches, "StackedLayout" and "RingStyle" (stacked won
// when both were on), which are read once when the new value is not there yet.
widget::Style LoadWidgetStyle() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetStyle", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v == (DWORD)widget::Style::CompactPercent ? widget::Style::CompactPercent
             : v == (DWORD)widget::Style::CompactBar     ? widget::Style::CompactBar
             : v == (DWORD)widget::Style::Ring           ? widget::Style::Ring : widget::Style::Icon;
    if (LoadBoolSetting(L"StackedLayout", false)) return widget::Style::CompactPercent;
    return LoadBoolSetting(L"RingStyle", false) ? widget::Style::Ring : widget::Style::Icon;
}
void SaveWidgetStyle(widget::Style style) {
    DWORD v = (DWORD)style;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"WidgetStyle", REG_DWORD, &v, sizeof(v));
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"StackedLayout");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"RingStyle");
}
bool LoadShowPercentSign() { return LoadBoolSetting(L"ShowPercentSign", true); }
void SaveShowPercentSign(bool on) { SaveBoolSetting(L"ShowPercentSign", on); }
bool LoadShowLevelBar() { return LoadBoolSetting(L"ShowLevelBar", false); }
void SaveShowLevelBar(bool on) { SaveBoolSetting(L"ShowLevelBar", on); }
bool LoadConnectionIcons() { return LoadBoolSetting(L"ConnectionIcons", false); }
void SaveConnectionIcons(bool on) { SaveBoolSetting(L"ConnectionIcons", on); }
widget::VerticalPlace LoadVerticalPlace() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"VerticalPlace", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v == 1 ? widget::VerticalPlace::Top : v == 2 ? widget::VerticalPlace::AboveTray
         : v == 3 ? widget::VerticalPlace::Bottom : widget::VerticalPlace::Auto;
}
void SaveVerticalPlace(widget::VerticalPlace p) {
    DWORD v = p == widget::VerticalPlace::Top ? 1 : p == widget::VerticalPlace::AboveTray ? 2
              : p == widget::VerticalPlace::Bottom ? 3 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"VerticalPlace", REG_DWORD, &v, sizeof(v));
}
bool LoadFarLeft() { return LoadBoolSetting(L"WidgetFarLeft", false); }
void SaveFarLeft(bool on) { SaveBoolSetting(L"WidgetFarLeft", on); }
bool LoadBeforeApps() { return LoadBoolSetting(L"WidgetBeforeApps", false); }
void SaveBeforeApps(bool on) { SaveBoolSetting(L"WidgetBeforeApps", on); }
bool LoadAfterApps() { return LoadBoolSetting(L"WidgetAfterApps", false); }
void SaveAfterApps(bool on) { SaveBoolSetting(L"WidgetAfterApps", on); }
// Off unless the user turns it on: moving the strip near the task buttons must not turn it into rings.
bool LoadRingWhenCrowded() { return LoadBoolSetting(L"RingWhenCrowded", false); }
void SaveRingWhenCrowded(bool on) { SaveBoolSetting(L"RingWhenCrowded", on); }
// Signed, stored as a DWORD: negative moves the content up.
int LoadHeightOffset() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"TaskbarOffsetY", RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS)
        return 0;
    return std::clamp((int)v, -40, 40);
}
void SaveHeightOffset(int px) {
    DWORD v = (DWORD)px;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\WirelessBattery", L"TaskbarOffsetY", REG_DWORD, &v, sizeof(v));
}
bool LoadBrandColors() { return LoadBoolSetting(L"BrandColors", false); }
void SaveBrandColors(bool on) { SaveBoolSetting(L"BrandColors", on); }
bool LoadTrackSince() { return LoadBoolSetting(L"TrackSinceCharge", false); }
void SaveTrackSince(bool on) { SaveBoolSetting(L"TrackSinceCharge", on); }
bool LoadTrackAwake() { return LoadBoolSetting(L"TrackAwakeTime", false); }
void SaveTrackAwake(bool on) { SaveBoolSetting(L"TrackAwakeTime", on); }
bool LoadTrackEmpty() { return LoadBoolSetting(L"TrackTimeToEmpty", false); }
void SaveTrackEmpty(bool on) { SaveBoolSetting(L"TrackTimeToEmpty", on); }
DWORD LoadPollSeconds() {
    DWORD v = 60, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"PollIntervalSeconds", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return std::clamp<DWORD>(v, 30, 24 * 60 * 60);
}
void SavePollSeconds(DWORD seconds) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"PollIntervalSeconds", REG_DWORD, &seconds, sizeof(seconds));
}

bool AutostartEnabled() {
    if (packaged::IsPackaged()) return false;  // the startup task is managed in Windows settings
    return startup::Enabled(ExePath());  // off as well when it is switched off in Task Manager or Windows settings
}

void SetAutostart(bool on) {
    if (packaged::IsPackaged()) {  // MSIX: the manifest's startup task, switched on or off by the user in Windows
        ShellExecuteW(nullptr, L"open", L"ms-settings:startupapps", nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (!startup::Set(on, ExePath()) && on)  // blocked (security software, a company policy): show where to turn it on
        ShellExecuteW(nullptr, L"open", L"ms-settings:startupapps", nullptr, nullptr, SW_SHOWNORMAL);
}

// ---- icon rendering ---------------------------------------------------------------------------
// The tray icons in the chosen style (small_art.cpp).

int TrayIconSize() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    const UINT dpi = taskbar ? GetDpiForWindow(taskbar) : 0;
    return GetSystemMetricsForDpi(SM_CXSMICON, dpi ? dpi : GetDpiForSystem());
}

HICON RenderIcon(const small_art::Tray& t) { return small_art::TrayIcon(t, TrayIconSize(), g_style, !g_lightTaskbar); }

// A dash or a cross: nothing to show.
HICON EmptyIcon(const wchar_t* text) {
    small_art::Tray t;
    t.text = text, t.st = gear::St::Off, t.dim = true;
    return RenderIcon(t);
}

Accent AccentFor(const DeviceStatus& s) { return g_brandColors ? BrandOf(s) : Accent::None; }

// icon: the device's drawing with the level as the bar, instead of the number (option, PR #1632).
HICON IconFor(int pct, bool charging, bool dim, Accent accent, const char* icon = nullptr, int low = LOW_BATTERY,
              const std::wstring& label = {}, bool asleep = false) {
    small_art::Tray t;
    const auto& k = kui::Tokens(kui::kClassic, !g_lightTaskbar);
    const BrandColor bc = AccentColor(accent, g_lightTaskbar);
    const kui::Col brand = accent != Accent::None ? kui::X(bc.r << 16 | bc.g << 8 | bc.b) : 0;
    const bool isLow = !charging && pct >= 0 && pct <= low;
    t.icon = icon, t.level = pct, t.dim = dim, t.bad = isLow && !icon && !brand;
    t.text = !label.empty() ? label : pct < 0 ? L"?" : std::to_wstring(pct);
    t.st = pct < 0 ? gear::St::Unknown : asleep ? gear::St::Asleep : charging ? gear::St::Charging : isLow ? gear::St::Low : gear::St::Ok;
    // A branded device's digits (or symbol) carry the brand color and the bar shows the state: blue while
    // charging, red when low, else the brand color (no orange band).
    t.ink = brand;
    if (!charging && !isLow) t.bar = brand ? brand : pct <= 30 ? k.warn : 0;
    return RenderIcon(t);
}

// ---- tray management --------------------------------------------------------------------------

void CopyTip(wchar_t* dst, size_t cap, const std::wstring& s) {
    wcsncpy(dst, s.c_str(), cap - 1);
    dst[cap - 1] = 0;
}

// "~40 min", "~1 h 20 min": rounded to 5 minutes, then to 10 above an hour (it is an estimate).
std::wstring ApproxMinutes(int mins) {
    if (mins < 60) return TF(L"~{minutes} min", { { L"minutes", std::to_wstring(std::max(5, (mins + 2) / 5 * 5)) } });
    int h = mins / 60, m = (mins % 60 + 5) / 10 * 10;
    if (m == 60) { h++; m = 0; }
    return m ? TF(L"~{hours} h {minutes} min", { { L"hours", std::to_wstring(h) }, { L"minutes", std::to_wstring(m) } })
             : TF(L"~{hours} h", { { L"hours", std::to_wstring(h) } });
}

// Receipt time belongs to the confirmed report. Failed polls never reset it.
std::wstring FreshnessText(const battery_state::View& view) {
    if (!view.readingTick) return L"";
    const auto age = reading_freshness::AgeMinutes(view.readingTick, GetTickCount64());
    std::wstring ago = age == 0 ? std::wstring(T(L"just now"))
                     : age < 60 ? TF(L"{count} min ago", { { L"count", std::to_wstring(age) } })
                     : age < 1440 ? TF(L"{count} h ago", { { L"count", std::to_wstring(age / 60) } })
                                  : TF(L"{count} d ago", { { L"count", std::to_wstring(age / 1440) } });
    return TF(L"Last reading: {age}", { { L"age", ago } });
}

std::wstring ReasonText(battery_state::Reason reason) {
    using battery_state::Reason;
    switch (reason) {
        case Reason::SleepReported: return T(L"Sleeping");
        case Reason::NoResponse: return T(L"No recent response");
        case Reason::Unavailable: return T(L"Battery temporarily unavailable");
        case Reason::QueryFailed: return T(L"Battery read failed");
        case Reason::InvalidResponse: return T(L"Invalid battery response");
        case Reason::NotYetRead: return T(L"Waiting for first battery reading");
        case Reason::ReadingAged: return T(L"Reading aged");
        case Reason::Disconnected: return T(L"off / not connected");
        default: return L"";
    }
}

// The same in two parts for the hover card's row: "Last reading", "just now".
std::pair<std::wstring, std::wstring> FreshnessRow(const battery_state::View& view) {
    std::wstring t = FreshnessText(view);
    const size_t at = t.find(L':');
    if (at == std::wstring::npos) return { t, L"" };
    size_t from = at + 1;
    while (from < t.size() && t[from] == L' ') ++from;
    return { t.substr(0, at), t.substr(from) };
}

std::wstring StatusText(const TrayEntry& e) {
    const auto& s = e.st;
    const auto view = ViewFor(e);
    std::wstring t;
    if (view.state == battery_state::State::Disconnected) {
        t = T(L"off / not connected");
        if (view.percent >= 0)
            t += L", " + TF(L"{percent}% (last known)", { { L"percent", std::to_wstring(view.percent) } });
    } else if (view.state == battery_state::State::LastKnown)
        t = TF(L"{percent}% (last known)", { { L"percent", std::to_wstring(view.percent) } });
    else if (view.live && !s.levelText.empty()) t = T(s.levelText);
    else if (view.percent >= 0) t = std::to_wstring(view.percent) + L"%";
    else t = T(L"unknown");
    if (!view.live) {
        if (view.state != battery_state::State::Disconnected) {
            const auto reason = view.charging ? std::wstring(T(L"charging"))
                              : view.reason == battery_state::Reason::Unavailable && !s.note.empty() ? std::wstring()
                              : ReasonText(view.reason);
            if (!reason.empty()) t += L", " + reason;
            if (!s.note.empty() && s.outcome == BatteryOutcome::Unspecified) t += std::wstring(L", ") + T(s.note);
        }
        if (!Usable(e, view)) {
            if (view.readingTick) t += L", " + FreshnessText(view);
            return t;
        }
    } else if (!s.detail.empty()) t += L" (" + s.detail + L")";
    if (!view.live) {}  // the state is described above
    else if (view.full) t += std::wstring(L", ") + T(L"fully charged");
    else if (int mins = view.charging ? charge::MinutesToFull(e.charge, (int64_t)time(nullptr)) : -1; mins > 0)
        t += std::wstring(L", ") + T(L"charging") + L", " + TF(L"full in {time}", { { L"time", ApproxMinutes(mins) } });
    else if (view.charging) t += std::wstring(L", ") + T(L"charging");
    else if (const auto* warning = s.BatteryWarning()) t += std::wstring(L", ") + T(warning);
    else if (s.PowerPending()) t += std::wstring(L", ") + T(L"Power status unknown");
    const ChargeRecord& c = e.chargeRecord;
    if (c.since && !s.OnExternalPower() && !s.PowerPending()) {
        ULONGLONG now = NowSec(), age = now > c.since ? now - c.since : 0;
        if (g_trackSince) t += L", " + TF(L"{time} since charge", { { L"time", Duration(age) } });
        if (g_trackAwake) t += L", " + TF(L"~{time} awake", { { L"time", Duration(c.awakeSec) } });
    }
    if (g_trackEmpty && g_recordHistory && !device_prefs::BatteryOnly(s.key) && !s.OnExternalPower() && !s.PowerPending()) {
        std::wstring left = battery_history::TimeToEmpty(s.key);  // the "Battery history" estimate
        if (!left.empty()) t += L", " + TF(L"{time} to empty", { { L"time", left } });
    }
    if (view.readingTick) t += L", " + FreshnessText(view);
    return t;
}

void TraySetVersion(UINT uid) {
    NOTIFYICONDATAW nid{ sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = uid;
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

bool TrayCall(DWORD msg, UINT uid, HICON icon, const std::wstring& tip, const wchar_t* infoTitle = nullptr,
              const std::wstring& info = L"", DWORD infoFlags = NIIF_WARNING, HICON art = nullptr) {
    NOTIFYICONDATAW nid{ sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = uid;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = icon;
    CopyTip(nid.szTip, ARRAYSIZE(nid.szTip), tip);
    if (infoTitle) {
        nid.uFlags |= NIF_INFO;
        CopyTip(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), infoTitle);
        CopyTip(nid.szInfo, ARRAYSIZE(nid.szInfo), info);
        nid.dwInfoFlags = art ? (infoFlags & ~0xFu) | NIIF_USER | NIIF_LARGE_ICON : infoFlags;
        nid.hBalloonIcon = art;
    }
    bool ok = Shell_NotifyIconW(msg, &nid) != FALSE;
    if (ok && msg == NIM_ADD) TraySetVersion(uid);
    return ok;
}

// Adds or updates a tray icon; returns whether the shell has it. While Explorer is busy (e.g. at sign-in)
// NIM_ADD can time out and report failure although the icon was added, and NIM_MODIFY fails for an icon
// the shell no longer has, so each one falls back to the other.
bool TrayShow(bool added, UINT uid, HICON icon, const std::wstring& tip, const wchar_t* infoTitle = nullptr,
              const std::wstring& info = L"", DWORD infoFlags = NIIF_WARNING, HICON art = nullptr) {
    if (TrayCall(added ? NIM_MODIFY : NIM_ADD, uid, icon, tip, infoTitle, info, infoFlags, art)) return true;
    if (!TrayCall(added ? NIM_ADD : NIM_MODIFY, uid, icon, tip, infoTitle, info, infoFlags, art)) return false;
    if (!added) TraySetVersion(uid);
    return true;
}

void TrayDelete(UINT uid) {
    NOTIFYICONDATAW nid{ sizeof(nid) };
    nid.hWnd = g_hwnd;
    nid.uID = uid;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

using small_art::Tone;

// The picture beside a notification; Windows copies it, so one is kept and replaced.
HICON NoticeArt(const char* icon, Tone tone, int level) {
    static HICON kept = nullptr;
    if (kept) DestroyIcon(kept);
    kept = small_art::Notice(icon, tone, level, GetSystemMetricsForDpi(SM_CXICON, GetDpiForSystem()), g_style, !g_lightTaskbar);
    return kept;
}

bool g_updateNotice = false;  // the notification on the short-lived icon is about an update

void ShowNotification(TrayEntry& e, const std::wstring& title, const std::wstring& message, Tone tone) {
    const HICON art = NoticeArt(strip_view::DeviceIcon(e.st), tone, e.st.percent >= 0 ? e.st.percent : e.reading.percent);
    if (!g_useWidget && e.added) {
        TrayCall(NIM_MODIFY, e.uid, e.icon, DisplayName(e) + L"\n" + StatusText(e), title.c_str(), message, NIIF_WARNING, art);
        return;
    }
    // Windows notification balloons need a tray icon. Keep a temporary one in widget mode
    // long enough for the shell to display the notification, then remove it.
    g_updateNotice = false;
    if (!g_placeholderIcon) g_placeholderIcon = EmptyIcon(L"\u2013");
    g_alertIconAdded =
        TrayShow(g_alertIconAdded, ALERT_ICON_ID, g_placeholderIcon, L"BatteryHub", title.c_str(), message, NIIF_WARNING, art);
    if (g_alertIconAdded) SetTimer(g_hwnd, TIMER_ALERT_ICON, 60 * 1000, nullptr);
}

void ShowBatteryAlert(TrayEntry& e, alerts::LowAlert level) {
    const wchar_t* title = level == alerts::LowAlert::Emergency ? L"Battery almost empty"
                         : level == alerts::LowAlert::Critical  ? L"Battery critically low"
                                                                : L"Low battery";
    const wchar_t* text = level == alerts::LowAlert::Emergency ? L"{name} is at {percent}%. Charge it now."
                                                               : L"{name} is at {percent}%";
    ShowNotification(e, T(title), TF(text, { { L"name", DisplayName(e) }, { L"percent", std::to_wstring(e.st.percent) } }), Tone::Low);
}

void ShowChargedAlert(TrayEntry& e) {
    ShowNotification(e, T(L"Fully charged"), TF(L"{name} is fully charged.", { { L"name", DisplayName(e) } }), Tone::Full);
}

void ShowChargeLimitAlert(TrayEntry& e) {
    ShowNotification(e, T(L"You can unplug it"),
                     TF(L"{name} is charged to {percent}%. Stopping around here helps the battery last longer.",
                        { { L"name", DisplayName(e) }, { L"percent", std::to_wstring(e.st.percent) } }), Tone::Charging);
}

// The time-to-empty estimate says the device will not last the next 12 hours: once per discharge.
void ShowShortRuntimeAlert(TrayEntry& e, const std::wstring& left) {
    ShowNotification(e, T(L"Charge today"), TF(L"{name} may run out in {time}", { { L"name", DisplayName(e) }, { L"time", left } }), Tone::Warn);
}

// A notice that belongs to no device (mute hotkeys): shown on the short-lived notification icon, like
// widget-mode alerts, so it works in both display modes. Quiet: pressing a hotkey should not chime.
void ShowAppNotice(const std::wstring& title, const std::wstring& message, const char* icon = "keyboard", Tone tone = Tone::Warn) {
    g_updateNotice = false;
    if (!g_placeholderIcon) g_placeholderIcon = EmptyIcon(L"\u2013");
    g_alertIconAdded = TrayShow(g_alertIconAdded, ALERT_ICON_ID, g_placeholderIcon, L"BatteryHub", title.c_str(), message,
                                NIIF_INFO | NIIF_NOSOUND, NoticeArt(icon, tone, tone == Tone::Mute ? 0 : tone == Tone::Full ? 100 : 50));
    if (g_alertIconAdded) SetTimer(g_hwnd, TIMER_ALERT_ICON, 60 * 1000, nullptr);
}

// A new version was found by the daily check. Clicking the notification opens the update window.
void ShowUpdateNotice(const std::wstring& version) {
    ShowAppNotice(T(L"A new version is available"), TF(L"Available version: {version}", { { L"version", version } }), "headset", Tone::Full);
    if (!g_alertIconAdded) return;  // no taskbar to show it on yet: tried again on the next tick
    g_updateNotice = true;
    updates::NoticeShown();
}

// The saved shortcuts. Before any were saved, the two mute shortcuts, keeping the earlier on/off settings.
void LoadBindings() {
    g_bindings.clear();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"Hotkeys", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) {
        g_bindings = hotkeys::DefaultBindings(LoadBoolSetting(L"MicMuteHotkey", false), LoadBoolSetting(L"DeafenHotkey", false));
        return;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"Hotkeys", RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS) return;
    for (const wchar_t* p = buf.data(); *p && (int)g_bindings.size() < MAX_HOTKEYS; p += wcslen(p) + 1) {
        hotkeys::Binding b;
        if (hotkeys::FromLine(p, b)) g_bindings.push_back(b);
    }
}

void SaveBindings() {
    std::wstring multi;
    for (auto& b : g_bindings) {
        multi += hotkeys::ToLine(b);
        multi.push_back(L'\0');
    }
    if (multi.empty()) multi.push_back(L'\0');
    multi.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"Hotkeys", REG_MULTI_SZ, multi.data(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

void DropHotkeys() {
    for (int id = 1; id <= g_registeredHotkeys; id++) UnregisterHotKey(g_hwnd, id);
    g_registeredHotkeys = 0;
}

// Registers every shortcut that is on and returns the ones another app or Windows already holds; with
// `announce` it also says so in a notice. The choices are kept, so they are tried again at the next start.
std::vector<size_t> ApplyHotkeys(bool announce) {
    DropHotkeys();
    std::vector<size_t> taken;
    std::wstring keys;
    for (size_t i = 0; i < g_bindings.size() && (int)i < MAX_HOTKEYS; i++) {
        const auto& b = g_bindings[i];
        if (!b.enabled || RegisterHotKey(g_hwnd, (int)i + 1, b.combo.mods | MOD_NOREPEAT, b.combo.vk)) continue;
        taken.push_back(i);
        keys += (keys.empty() ? L"" : L", ") + hotkeys::ComboText(b.combo);
    }
    g_registeredHotkeys = std::min((int)g_bindings.size(), MAX_HOTKEYS);
    if (announce && !taken.empty())
        ShowAppNotice(T(L"Hotkey not available"),
                      TF(L"{keys} is already used by another app, so BatteryHub can't use it.", { { L"keys", keys } }));
    return taken;
}

int FirstBinding(hotkeys::Action a) {
    for (size_t i = 0; i < g_bindings.size(); i++)
        if (g_bindings[i].action == a) return (int)i;
    return -1;
}

std::wstring ShortcutKeys(hotkeys::Action a) {
    int i = FirstBinding(a);
    return hotkeys::ComboText(i >= 0 ? g_bindings[i].combo : hotkeys::DefaultCombo(a));
}

// The tray menu's ticks for the two mute shortcuts: turns the first one of that kind on or off, adding it
// with the default keys if it was removed in the "Keyboard shortcuts" window.
void ToggleMuteShortcut(hotkeys::Action a) {
    int i = FirstBinding(a);
    if (i < 0) {
        hotkeys::Binding b;
        b.action = a;
        b.combo = hotkeys::DefaultCombo(a);
        b.enabled = false;
        g_bindings.push_back(b);
        i = (int)g_bindings.size() - 1;
    }
    g_bindings[i].enabled = !g_bindings[i].enabled;
    SaveBindings();
    auto taken = ApplyHotkeys(false);
    if (!g_bindings[i].enabled) return;
    std::wstring keys = hotkeys::ComboText(g_bindings[i].combo);
    if (std::find(taken.begin(), taken.end(), (size_t)i) != taken.end())
        ShowAppNotice(T(L"Hotkey not available"),
                      TF(L"{keys} is already used by another app, so BatteryHub can't use it.", { { L"keys", keys } }));
    else
        ShowAppNotice(T(L"Mute hotkeys"), TF(a == hotkeys::Action::MicMute ? L"Press {keys} to mute or unmute the microphone."
                                                                            : L"Press {keys} to mute or unmute the headset sound.",
                                             { { L"keys", keys } }));
}

// What a dialog belongs to: the settings window while it is used, so that waits for the answer.
HWND DialogOwner() {
    const HWND w = settings_window::Handle();
    return w && GetForegroundWindow() == w ? w : g_hwnd;
}

void OpenShortcuts() {
    static bool open = false;
    if (open) return;
    open = true;
    DropHotkeys();  // so pressing the current keys reaches the key box
    std::vector<hotkeys::Binding> edit = g_bindings;
    if (shortcuts_dialog::Show(DialogOwner(), edit)) {
        g_bindings = edit;
        SaveBindings();
    }
    ApplyHotkeys(true);
    open = false;
}

// Shows, updates or removes the microphone tray icon: the microphone glyph with a green bar while it is on,
// crossed out and red while muted, dimmed when there is no microphone. Works in both display modes.
void UpdateMicIcon() {
    if (!g_micIcon) {
        if (g_micIconAdded) { TrayDelete(MIC_ICON_ID); g_micIconAdded = false; }
        if (g_micIconHandle) { DestroyIcon(g_micIconHandle); g_micIconHandle = nullptr; }
        return;
    }
    int state = g_micState;
    small_art::Tray t;
    t.icon = state > 0 ? "micoff" : "mic";
    t.level = state == 0 ? 100 : -1, t.bad = state > 0, t.dim = state < 0;
    t.st = state > 0 ? gear::St::Low : state == 0 ? gear::St::Ok : gear::St::Off;
    HICON icon = RenderIcon(t);
    std::wstring tip = state > 0    ? T(L"Microphone muted (click to unmute)")
                     : state == 0 ? T(L"Microphone on (click to mute)")
                                  : T(L"No microphone found");
    g_micIconAdded = TrayShow(g_micIconAdded, MIC_ICON_ID, icon, tip);
    if (g_micIconHandle) DestroyIcon(g_micIconHandle);
    g_micIconHandle = icon;
}

void UpdateWidget();

// Reads the default microphone's state again and shows it in the tray icon and the taskbar strip.
void RefreshMic() {
    g_micState = g_micIcon || g_micInStrip ? audio_mute::GetMute(audio_mute::Flow::Capture) : -1;
    UpdateMicIcon();
    UpdateWidget();
}

// Mute changes are watched while the tray icon or the strip item shows the microphone.
void UpdateMicWatch() {
    if (g_micIcon || g_micInStrip) audio_mute::Watch(g_hwnd, WM_MIC_STATE);
    else audio_mute::Unwatch();
}

// Windows 11 puts every new tray icon in the hidden overflow (^) menu, so an icon the user just turned on
// from our menu seems not to appear. The shell keeps one HKCU\Control Panel\NotifyIconSettings\<n> key per
// icon (executable path + uID), written shortly after NIM_ADD; IsPromoted = 1 there is the same as switching
// it on under Settings > Personalization > Taskbar > Other system tray icons, and Explorer applies it at once.
// Only called when the user turns an icon on, never at start-up, so hiding it again in Settings sticks.
std::set<UINT> g_promotePending;
int g_promoteTries = 0;

bool SamePath(std::wstring a, const std::wstring& b) {
    if (a.size() > 38 && a[0] == L'{' && a[37] == L'}') {  // "{known folder GUID}\rest"
        GUID id;
        PWSTR base = nullptr;
        if (SUCCEEDED(CLSIDFromString(a.substr(0, 38).c_str(), &id)) &&
            SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &base)))
            a = std::wstring(base) + a.substr(38);
        CoTaskMemFree(base);
    }
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool PromoteTrayIcon(UINT uid) {
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
    HKEY root;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\NotifyIconSettings", 0, KEY_READ, &root) != ERROR_SUCCESS)
        return false;
    bool found = false;
    wchar_t name[64];
    for (DWORD i = 0;; ++i) {
        DWORD len = ARRAYSIZE(name);
        if (RegEnumKeyExW(root, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        HKEY k;
        if (RegOpenKeyExW(root, name, 0, KEY_READ | KEY_SET_VALUE, &k) != ERROR_SUCCESS) continue;
        DWORD id = 0, size = sizeof(id);
        wchar_t path[MAX_PATH * 2] = {};
        DWORD psize = sizeof(path) - sizeof(wchar_t);
        if (RegGetValueW(k, nullptr, L"UID", RRF_RT_REG_DWORD, nullptr, &id, &size) == ERROR_SUCCESS && id == uid &&
            RegGetValueW(k, nullptr, L"ExecutablePath", RRF_RT_REG_SZ, nullptr, path, &psize) == ERROR_SUCCESS &&
            SamePath(path, exe)) {
            DWORD one = 1;
            RegSetValueExW(k, L"IsPromoted", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
            found = true;
        }
        RegCloseKey(k);
        if (found) break;
    }
    RegCloseKey(root);
    return found;
}

// Explorer writes the key a moment after the icon is added, so this retries for a few seconds.
void PromoteTrayIconSoon(UINT uid) {
    g_promotePending.insert(uid);
    g_promoteTries = 0;
    SetTimer(g_hwnd, TIMER_TRAY_PROMOTE, 500, nullptr);
}

void PromoteTick() {
    for (auto it = g_promotePending.begin(); it != g_promotePending.end();)
        it = PromoteTrayIcon(*it) ? g_promotePending.erase(it) : std::next(it);
    if (g_promotePending.empty() || ++g_promoteTries >= 20) {
        g_promotePending.clear();
        KillTimer(g_hwnd, TIMER_TRAY_PROMOTE);
    }
}

void SetMicIcon(bool on) {
    g_micIcon = on;
    SaveBoolSetting(L"MicTrayIcon", on);
    UpdateMicWatch();
    RefreshMic();
    if (on) PromoteTrayIconSoon(MIC_ICON_ID);
}

// Shows, updates or removes the volume mixer tray icon: the speaker glyph for the default playback device's
// volume with a level bar, crossed out and red while muted, dimmed without a device. A click opens the
// "App volumes" mixer, the wheel over it changes the master volume, a middle click mutes. `force` redraws it
// although the volume is the same (theme, language, Explorer restarted).
void UpdateMixerIcon(bool force = false) {
    if (!g_mixerIcon) {
        if (g_mixerIconAdded) { TrayDelete(MIXER_ICON_ID); g_mixerIconAdded = false; }
        if (g_mixerIconHandle) { DestroyIcon(g_mixerIconHandle); g_mixerIconHandle = nullptr; }
        g_mixerIconState = INT_MIN;
        return;
    }
    app_volume::Snapshot s = app_volume::Get();
    int state = s.ready ? app_volume::TrayIconState(s.masterPresent, s.masterVolume, s.masterMuted) : INT_MAX;  // MAX: not read yet
    if (!force && g_mixerIconAdded && state == g_mixerIconState && s.deviceName == g_mixerIconDevice) return;
    small_art::Tray t;
    t.icon = "volume";
    std::wstring tip;
    if (state == INT_MAX) {
        tip = T(L"Volume mixer");
    } else if (state == app_volume::kNoDevice) {
        t.dim = true, t.st = gear::St::Off;
        tip = T(L"No playback device found");
    } else {
        bool muted = state == app_volume::kMuted;
        int pct = app_volume::ToPercent(s.masterVolume);
        if (muted) t.icon = "volumeoff", t.bad = true, t.st = gear::St::Low;
        else t.level = pct;
        std::wstring name = s.deviceName.empty() ? std::wstring(T(L"Volume")) : s.deviceName;
        if (muted) tip = TF(L"{app}: muted", { { L"app", name } });
        else if (s.deviceName.empty()) tip = name + L": " + std::to_wstring(pct) + L"%";
        else tip = TF(L"{app} volume: {percent}%", { { L"app", name }, { L"percent", std::to_wstring(pct) } });
        tip += L"\n";
        tip += T(L"Click for app volumes, scroll to change the volume");
    }
    HICON icon = RenderIcon(t);
    g_mixerIconAdded = TrayShow(g_mixerIconAdded, MIXER_ICON_ID, icon, tip);
    if (g_mixerIconHandle) DestroyIcon(g_mixerIconHandle);
    g_mixerIconHandle = icon;
    g_mixerIconState = state;
    g_mixerIconDevice = s.deviceName;
}

bool CursorOnMixerIcon() {
    NOTIFYICONIDENTIFIER id{ sizeof(id) };
    id.hWnd = g_hwnd;
    id.uID = MIXER_ICON_ID;
    RECT r;
    POINT p;
    return g_mixerIconAdded && SUCCEEDED(Shell_NotifyIconGetRect(&id, &r)) && GetCursorPos(&p) && PtInRect(&r, p);
}

// Tray icons get no wheel messages, so while the mouse is over the mixer icon the mouse's raw input comes
// here too (WM_INPUT) and wheel turns change the master volume; a timer notices when the mouse leaves.
void WatchMixerWheel(bool on) {
    if (on == g_mixerWheelWatch) return;
    RAWINPUTDEVICE d{ 0x01, 0x02, on ? (DWORD)RIDEV_INPUTSINK : (DWORD)RIDEV_REMOVE, on ? g_hwnd : nullptr };  // generic desktop: mouse
    if (!RegisterRawInputDevices(&d, 1, sizeof(d))) return;
    g_mixerWheelWatch = on;
    if (on) SetTimer(g_hwnd, TIMER_MIXER_HOVER, 250, nullptr);
    else KillTimer(g_hwnd, TIMER_MIXER_HOVER);
}

void MixerWheel(int delta) {
    app_volume::Snapshot s = app_volume::Get();
    if (!s.ready || !s.masterPresent) return;
    ULONGLONG now = GetTickCount64();
    int base = now - g_mixerWheelTick < 1000 ? g_mixerWheelPct : app_volume::ToPercent(s.masterVolume);
    if (now - g_mixerWheelTick >= 1000) g_mixerWheelRemainder = 0;
    int pct = app_volume::ApplyWheel(base, delta, g_mixerWheelRemainder);
    g_mixerWheelTick = now;
    g_mixerWheelPct = pct;
    if (pct != base) app_volume::SetMasterVolume(app_volume::ToScalar(pct));
    if (s.masterMuted && pct > base) app_volume::SetMasterMute(false);  // turning it up unmutes, like Windows' volume keys
}

void SetMixerIcon(bool on) {
    g_mixerIcon = on;
    SaveBoolSetting(L"MixerTrayIcon", on);
    if (on) app_volume::Subscribe(g_hwnd, WM_MIXER_STATE);
    else { app_volume::Unsubscribe(g_hwnd); WatchMixerWheel(false); }
    UpdateMixerIcon(true);
    if (on) PromoteTrayIconSoon(MIXER_ICON_ID);
}

void SetMicInStrip(bool on) {
    g_micInStrip = on;
    SaveBoolSetting(L"MicInWidget", on);
    UpdateMicWatch();
    RefreshMic();
}

// "Switch output/input device": makes the next connected device of the shortcut's list the default.
void SwitchDevice(const hotkeys::Binding& b) {
    bool input = b.action == hotkeys::Action::SwitchInput;
    std::vector<std::wstring> list, available;
    for (auto& d : b.cycle) list.push_back(d.id);
    for (auto& d : audio_mute::ListDevices())
        if (d.capture == input) available.push_back(d.id);
    int next = hotkeys::NextDevice(list, audio_mute::DefaultId(input ? audio_mute::Flow::Capture : audio_mute::Flow::Render), available);
    const wchar_t* title = input ? T(L"Switch input device") : T(L"Switch output device");
    if (next < 0) { ShowAppNotice(title, T(L"Fewer than two of the chosen devices are connected.")); return; }
    std::wstring name = audio_mute::DeviceName(b.cycle[next].id);
    if (name.empty()) name = b.cycle[next].name;
    if (!audio_mute::SetDefault(b.cycle[next].id)) { ShowAppNotice(T(L"Default device not changed"), name); return; }
    ShowAppNotice(TF(input ? L"Input: {device}" : L"Output: {device}", { { L"device", name } }),
                  TF(L"{device} is now the default.", { { L"device", name } }) + L"\n" +
                      TF(L"Press {keys} to switch again.", { { L"keys", hotkeys::ComboText(b.combo) } }),
                  input ? "mic" : "speaker", Tone::Full);
}

void OnHotkey(int id) {
    if (id < 1 || id > (int)g_bindings.size()) return;
    const hotkeys::Binding b = g_bindings[id - 1];
    const std::wstring keys = hotkeys::ComboText(b.combo);
    auto again = [&](int muted) { return TF(muted ? L"Press {keys} to unmute." : L"Press {keys} to mute.", { { L"keys", keys } }); };
    switch (b.action) {
        case hotkeys::Action::MicMute:
        case hotkeys::Action::Deafen: {
            bool mic = b.action == hotkeys::Action::MicMute;
            int state = audio_mute::Toggle(mic ? audio_mute::Flow::Capture : audio_mute::Flow::Render);
            if (state < 0) ShowAppNotice(T(L"Mute hotkeys"), mic ? T(L"No microphone found") : T(L"No playback device found"), mic ? "mic" : "headset");
            else ShowAppNotice(mic ? (state ? T(L"Microphone muted") : T(L"Microphone on")) : (state ? T(L"Headset muted") : T(L"Headset sound on")),
                               again(state), !mic ? "headset" : state ? "micoff" : "mic", state ? Tone::Mute : Tone::Full);
            break;
        }
        case hotkeys::Action::MuteDevice: {
            std::wstring name = audio_mute::DeviceName(b.deviceId);
            int state = audio_mute::ToggleDevice(b.deviceId);
            if (state < 0) ShowAppNotice(T(L"Device not connected"), b.deviceName, "speaker");
            else ShowAppNotice(state ? T(L"Device muted") : T(L"Device on"), name + L"\n" + again(state), "speaker", state ? Tone::Mute : Tone::Full);
            break;
        }
        case hotkeys::Action::DefaultDevice: {
            std::wstring name = audio_mute::DeviceName(b.deviceId);
            if (name.empty()) ShowAppNotice(T(L"Device not connected"), b.deviceName, "speaker");
            else if (audio_mute::SetDefault(b.deviceId)) ShowAppNotice(T(L"Default device changed"), TF(L"{device} is now the default.", { { L"device", name } }), "speaker", Tone::Full);
            else ShowAppNotice(T(L"Default device not changed"), name, "speaker");
            break;
        }
        case hotkeys::Action::SwitchOutput:
        case hotkeys::Action::SwitchInput:
            SwitchDevice(b);
            break;
        case hotkeys::Action::AppVolumes:
            volume_popup::ToggleMixer(g_inst);
            break;
    }
}

void UpdatePlaceholder() {
    if (g_useWidget && !g_emptyToTray) {
        if (g_placeholder) { TrayDelete(PLACEHOLDER_ID); g_placeholder = false; }
        return;
    }
    bool any = false;
    for (auto& [k, e] : g_entries) any |= e.added;
    if (!any && !g_placeholder) {
        if (!g_placeholderIcon) g_placeholderIcon = EmptyIcon(L"\u2013");
        g_placeholder = TrayShow(false, PLACEHOLDER_ID, g_placeholderIcon,
                                 std::wstring(L"BatteryHub\n") + T(L"No devices with battery info found"));
    } else if (any && g_placeholder) {
        TrayDelete(PLACEHOLDER_ID);
        g_placeholder = false;
    }
}

void ApplyEntry(TrayEntry& e) {
    const auto& s = e.st;
    bool visible = !g_useWidget && !IsEntryHidden(e) && (s.connected || g_showDisconnectedDevices);
    if (!visible) {
        if (e.added) { TrayDelete(e.uid); e.added = false; }
        return;
    }
    const auto view = ViewFor(e);
    const int shown = view.percent;
    const bool dim = view.dim;
    const bool charging = view.charging && !view.full;
    Accent accent = AccentFor(s);
    const int warn = !Usable(e, view) || s.PowerPending() || view.full ? -1 : device_prefs::WarnLevel(s.key);
    // A coarse level ("Full", "Medium") is drawn as its first letter, never as a made-up number.
    const std::wstring label = Usable(e, view) && (s.percent >= 0 || (charging && shown < 0))
                                   ? coarse_level::IconLabel(T(s.levelText)) : std::wstring();
    std::wstring sig = L"w" + std::to_wstring(warn) + L"|" + std::to_wstring(shown) + label + (charging ? L"c" : L"") + (dim ? L"d" : L"") +
                       (view.asleep ? L"z" : L"") + L"s" + std::to_wstring(g_style) + (g_lightTaskbar ? L"l" : L"k") +
                       L"a" + std::to_wstring((int)accent) + (s.connected ? L"|on" : L"|off") +
                       (g_trayDeviceIcons ? L"|g" + std::to_wstring((int)s.kind) + (s.via == L"Bluetooth" ? L"b" : L"") : L"");
    if (sig != e.iconSig || !e.icon) {
        if (e.icon) DestroyIcon(e.icon);
        e.icon = (s.connected || shown >= 0) ? IconFor(shown, charging, dim, accent,
                                                       g_trayDeviceIcons ? strip_view::DeviceIcon(s) : nullptr, warn, label, view.asleep)
                                             : EmptyIcon(L"\u00D7");
        e.iconSig = sig;
    }
    std::wstring tip = DisplayName(e) + L"\n" + StatusText(e);

    e.added = TrayShow(e.added, e.uid, e.icon, tip);
}

int KindOrder(DeviceKind k) {  // default order: headset first, then mouse, ...
    switch (k) {
        case DeviceKind::Headset:  return 0;
        case DeviceKind::Mouse:    return 1;
        case DeviceKind::Touchpad: return 2;
        case DeviceKind::Keyboard: return 3;
        case DeviceKind::Gamepad:  return 4;
        case DeviceKind::Phone:    return 5;
        default:                   return 6;
    }
}

bool IsShown(const TrayEntry& e) { return (e.st.connected || g_showDisconnectedDevices) && !IsEntryHidden(e); }

// Entries in left-to-right order: the user's order first, then the rest by type and name. Works the
// same for every kind of device (receivers, Bluetooth, controllers, HeadsetControl) as it only uses
// the device key.
std::vector<TrayEntry*> OrderedEntries(bool shownOnly) {
    std::vector<TrayEntry*> list;
    for (auto& [k, e] : g_entries)
        if (!shownOnly || IsShown(e)) list.push_back(&e);
    auto rank = [](const TrayEntry* e) {
        auto it = std::find(g_order.begin(), g_order.end(), e->st.key);
        return it == g_order.end() ? INT_MAX : (int)(it - g_order.begin());
    };
    std::stable_sort(list.begin(), list.end(), [&](const TrayEntry* a, const TrayEntry* b) {
        int ra = rank(a), rb = rank(b);
        if (ra != rb) return ra < rb;
        int ka = KindOrder(a->st.kind), kb = KindOrder(b->st.kind);
        if (ka != kb) return ka < kb;
        return DisplayName(*a) != DisplayName(*b) ? DisplayName(*a) < DisplayName(*b) : a->st.key < b->st.key;  // same name: keep a fixed order
    });
    return list;
}

void UpdateStatusSnapshot();

std::vector<std::wstring> HiddenMonitors(const std::wstring& key);

// Which mark the strip shows for a connection: 1 2.4 GHz receiver, 2 Bluetooth, 3 USB cable, 0 none.
int ConnectionKind(const std::wstring& via) {
    if (via == L"Bluetooth") return 2;
    if (via == L"USB cable" || via == L"USB base station") return 3;
    if (via.find(L"receiver") != std::wstring::npos || via.find(L"dongle") != std::wstring::npos || via.rfind(L"2.4 GHz", 0) == 0 ||
        via == L"Wireless adapter" || via == L"Base station")
        return 1;
    return 0;
}

// ---- game overlay ------------------------------------------------------------------------------------------------

// What the game overlay shows: BatteryHubOverlayNames (device names, off by default: icon and level only), BatteryHubOverlayLowOnly (only
// devices at or below their warning level), BatteryHubOverlayHidden (REG_MULTI_SZ: device keys left out).
bool g_ovNames = false, g_ovLowOnly = false;
std::vector<std::wstring> g_ovHidden;

void LoadOverlayContent() {
    g_ovNames = LoadBoolSetting(L"BatteryHubOverlayNames", false);
    g_ovLowOnly = LoadBoolSetting(L"BatteryHubOverlayLowOnly", false);
    g_ovHidden.clear();
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"BatteryHubOverlayHidden", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS || !bytes) return;
    std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 2, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"BatteryHubOverlayHidden", RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &bytes) != ERROR_SUCCESS) return;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) g_ovHidden.push_back(p);
}

void SaveOverlayHidden() {
    std::wstring multi;
    for (const auto& k : g_ovHidden) multi += k + L'\0';
    multi += L'\0';
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"BatteryHubOverlayHidden", REG_MULTI_SZ, multi.c_str(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

bool OverlayHides(const std::wstring& key) { return std::find(g_ovHidden.begin(), g_ovHidden.end(), key) != g_ovHidden.end(); }

// One line per connected device the taskbar shows (in its order): its icon, name and level; red when low, a green
// icon while charging.
void UpdateOverlay() {
    std::vector<game_overlay::Line> lines;
    for (auto* e : OrderedEntries(true)) {
        const auto view = ViewFor(*e);
        if (!e->st.connected || view.percent < 0 || OverlayHides(e->st.key)) continue;
        const bool charging = view.charging;
        const bool low = Usable(*e, view) && !charging && !view.full && !e->st.PowerPending() && view.percent <= device_prefs::WarnLevel(e->st.key);
        if (g_ovLowOnly && !low) continue;
        game_overlay::Line l;
        l.glyph = widget::DeviceGlyph(e->st.kind, e->st.via == L"Bluetooth");
        l.icon = strip_view::DeviceIcon(e->st);
        l.color = l.glyphColor = RGB(255, 255, 255);
        std::wstring level = view.live && !e->st.levelText.empty() ? std::wstring(T(e->st.levelText)) : std::to_wstring(view.percent) + L"%";
        if (g_ovNames) l.text = DisplayName(*e);
        l.right = level;
        if (low) l.color = l.glyphColor = RGB(255, 138, 128);
        else if (view.dim) l.color = l.glyphColor = RGB(180, 180, 189);
        else if (charging) l.glyphColor = RGB(74, 222, 128);
        lines.push_back(l);
    }
    game_overlay::SetLines(lines);
}

// The state beside a device's level, on the hover card and in the menu.
std::wstring SideText(const TrayEntry& e) {
    const DeviceStatus& s = e.st;
    const auto view = ViewFor(e);
    if (view.state == battery_state::State::Disconnected) return T(L"off / not connected");
    if (view.full) return T(L"fully charged");
    if (view.charging) {
        const int mins = charge::MinutesToFull(e.charge, (int64_t)time(nullptr));
        return mins > 0 ? TF(L"full in {time}", { { L"time", ApproxMinutes(mins) } }) : std::wstring(T(L"charging"));
    }
    if (view.asleep) return T(L"asleep");
    if (!view.live) {
        if (view.percent >= 0) return T(L"last known");
        return !s.note.empty() ? std::wstring(T(s.note)) : ReasonText(view.reason);
    }
    if (const auto* warning = s.BatteryWarning()) return T(warning);
    if (s.PowerPending()) return T(L"Power status unknown");
    if (!g_recordHistory || device_prefs::BatteryOnly(s.key) || s.OnExternalPower()) return L"";
    const std::wstring left = battery_history::TimeToEmpty(s.key);
    return left.empty() ? left : TF(L"{time} left", { { L"time", left } });
}

void UpdateWidget() {
    UpdateOverlay();  // also while the strip is swapped for the tray
    if (!g_useWidget || !widget::Alive()) return;  // not alive while the strip is swapped for the tray
    std::vector<TrayEntry*> list = OrderedEntries(true);
    // Two devices of one kind share an icon: give each a tiny caption so they can be told apart.
    std::vector<LabelInput> labelIn;
    for (auto* e : list) labelIn.push_back({ e->st.kind, DisplayName(*e) });
    std::vector<std::wstring> labels = ShortLabels(labelIn, 6);
    std::vector<WidgetItem> items;
    std::wstring tip;
    size_t labelIndex = 0;
    g_stripKeys.clear();
    for (auto* e : list) {
        WidgetItem it;
        it.kind = e->st.kind;
        bool offline = !e->st.connected;
        const device_prefs::Prefs* prefs = device_prefs::Find(e->st.key);
        const bool batteryOnly = prefs && prefs->batteryOnly;
        const auto view = ViewFor(*e);
        it.percent = view.percent;
        if (offline) {
            if (it.percent < 0) it.text = L"\u00D7";
        } else if (it.percent < 0 && view.charging) {
            it.text = T(e->st.levelText);
        } else if (view.live || (Usable(*e, view) && e->st.percent >= 0)) {
            // Never present a prediction as a live measurement for asleep, charging or full devices.
            if (g_runtimeWidget && g_recordHistory && !batteryOnly && !e->st.asleep &&
                !e->st.OnExternalPower() && !e->st.PowerPending())
                it.text = battery_history::EstimatedRuntimeText(e->st.key);
            // Insufficient, stale or otherwise unavailable estimates keep the normal battery readout.
            if (it.text.empty()) it.text = T(e->st.levelText);
        }
        it.charging = view.charging;
        it.full = view.full;
        it.dim = view.dim;
        it.low = Usable(*e, view) && !it.charging && !it.full && !e->st.PowerPending() &&
                 it.percent >= 0 && it.percent <= device_prefs::WarnLevel(e->st.key);
        it.bluetooth = e->st.via == L"Bluetooth";
        it.wirelessLink = !offline && e->st.via.rfind(L"2.4 GHz", 0) == 0;
        it.link = offline ? 0 : ConnectionKind(e->st.via);
        if (prefs) {
            it.color = prefs->color;
            it.glow = prefs->glow;
            it.iconFile = prefs->icon;
            it.hiddenOn = HiddenMonitors(e->st.key);
        }
        it.scufOutline = e->st.key.rfind(L"scuf:", 0) == 0;
        it.label = labels[labelIndex++];
        it.accent = AccentFor(e->st);
        it.name = DisplayName(*e);
        if (Usable(*e, view) && !e->st.OnExternalPower() && !e->st.PowerPending() && !batteryOnly) {
            it.hoursLeft = battery_history::HoursRemaining(e->st.key);
            it.hoursLeftText = battery_history::RemainingText(e->st.key);
            if (it.hoursLeft < 0) {  // not enough for the estimate yet: a rough one, marked as approximate
                it.hoursLeft = battery_history::RoughHoursRemaining(e->st.key);
                if (it.hoursLeft >= 0)
                    it.hoursLeftText = TF(L"{time} (approx.)", { { L"time", battery_history::FormatHours(it.hoursLeft) } });
            }
        }
        if (g_hoverChart && g_recordHistory && !batteryOnly)
            for (const auto& pt : battery_history::Recent(e->st.key, 24)) it.trend.push_back({ pt.secondsAgo, pt.percent });
        // The redesigned card: the state beside the level, then rows of label and value.
        it.offline = offline;
        it.asleep = !offline && view.asleep;
        if (const std::wstring& lv = e->st.levelText; Usable(*e, view) && !lv.empty() && lv[0] != L'~')
            it.steps = lv == L"Low" || lv == L"Critical" || lv == L"Empty" ? 1 : lv == L"Medium" ? 2 : 3;
        if (!e->st.via.empty() && e->st.via != L"demo") it.via = T(e->st.via);
        it.side = SideText(*e);
        // Why there is no fresh level, or what the device warns about.
        std::wstring status;
        if (it.asleep) status = T(L"Asleep");
        else if (!view.live && !offline && !view.charging)
            status = !e->st.note.empty() && (view.reason == battery_state::Reason::Unavailable || e->st.outcome == BatteryOutcome::Unspecified)
                         ? std::wstring(T(e->st.note)) : ReasonText(view.reason);
        else if (view.live && !it.full && !it.charging) {
            if (const auto* warning = e->st.BatteryWarning()) status = T(warning);
            else if (e->st.PowerPending()) status = T(L"Power status unknown");
        }
        if (!status.empty()) it.rows.push_back({ T(L"Status"), status });
        if (const ChargeRecord& c = e->chargeRecord; Usable(*e, view) && c.since && !e->st.OnExternalPower() && !e->st.PowerPending()) {
            const ULONGLONG now = NowSec();
            if (g_trackSince) it.rows.push_back({ T(L"Since charge"), Duration(now > c.since ? now - c.since : 0) });
            if (g_trackAwake) it.rows.push_back({ T(L"Awake time (rough)"), L"~" + Duration(c.awakeSec) });
        }
        if (view.readingTick) it.rows.push_back(FreshnessRow(view));
        // Earbuds that report their parts: one item for each, with its own level. One out of reach stays as "?".
        const BatteryComponent *left = nullptr, *right = nullptr, *box = nullptr;
        for (const auto& b : e->st.batteries) {
            if (b.name == L"Left") left = &b;
            if (b.name == L"Right") right = &b;
            if (b.name == L"Case" && b.percent >= 0) box = &b;
        }
        if (!Usable(*e, view) || (left && left->percent < 0 && (!right || right->percent < 0))) left = right = nullptr;
        if (left && right) {
            it.icon = "buds";
            if (!offline) {
                it.buds = { { "budL", T(L"Left"), left->percent, left->charging }, { "budR", T(L"Right"), right->percent, right->charging } };
                if (box) it.buds.push_back({ "budCase", T(L"Case"), box->percent, box->charging });
            }
        }
        if (g_splitEarbuds && !offline && left && right) {
            for (const BatteryComponent* b : { left, right, box }) {
                if (!b) continue;
                WidgetItem side = it;
                const bool isLeft = b == left;
                side.icon = b == box ? "budCase" : isLeft ? "budL" : "budR";
                if (b->percent < 0) side.dim = true;
                side.percent = b->percent;
                side.text.clear();  // a level text or runtime estimate describes the pair, not this earbud
                side.charging = !view.asleep && b->charging;
                side.full = b->full || (b->charging && b->percent >= 100);
                side.low = !side.charging && !side.full && b->percent >= 0 && b->percent <= device_prefs::WarnLevel(e->st.key);
                side.steps = 0;
                side.label.clear();  // the glyph tells left, right and case apart
                items.push_back(side);
                g_stripKeys.push_back(e->st.key);
            }
        } else {
            items.push_back(it);
            g_stripKeys.push_back(e->st.key);
        }
        if (!tip.empty()) tip += L"\n";
        tip += DisplayName(*e) + L": " + StatusText(*e);
    }
    if (g_micInStrip) {  // the default microphone, after the devices; a click mutes or unmutes it
        WidgetItem it;
        it.kind = DeviceKind::Microphone;
        it.glyph = g_micState > 0 ? 0xEC54 : 0xE720;  // MicOff / Microphone
        it.text = g_micState > 0 ? T(L"Muted") : g_micState == 0 ? T(L"Live") : T(L"No mic");
        it.alert = g_micState > 0;
        it.dim = g_micState < 0;
        it.clickId = kMicClickId;
        it.name = T(L"Microphone");
        it.side = g_micState > 0 ? T(L"Muted. Click to unmute.") : g_micState == 0 ? T(L"On. Click to mute.") : T(L"No microphone found");
        if (!tip.empty()) tip += L"\n";
        tip += it.name + L": " + it.text;
        items.push_back(it);
    }
    if (tip.empty()) tip = std::wstring(L"BatteryHub: ") + T(L"No devices with battery info found");
    widget::SetItems(items, tip);
}

// %LOCALAPPDATA%\WirelessBattery\status.json for external tools (PR #378: YASB, Rainmeter, scripts): the
// devices the widget shows, in its order and with its hiding rules, rewritten whenever they change and
// deleted on exit. Its document format is its own (see docs/yasb.md); `--json` keeps its array format.
StatusDevice ToStatus(const DeviceStatus& s, int lastPct) {
    StatusDevice d;
    d.key = s.key;
    d.name = s.name;
    d.via = s.via;
    d.detail = s.detail;
    d.levelText = s.levelText;
    d.kind = s.kind;
    d.percent = s.percent;
    d.lastPct = lastPct;
    d.millivolts = s.millivolts;
    d.charging = s.charging;
    d.full = s.full;
    d.chargeKnown = s.chargeKnown;
    d.batteryBand = s.batteryBand;
    d.asleep = s.asleep;
    d.connected = s.connected;
    return d;
}

void UpdateStatusSnapshot() {
    if (g_demo) return;
    std::vector<StatusDevice> devices;
    for (auto* e : OrderedEntries(true)) {
        auto d = ToStatus(e->st, e->reading.percent);
        d.view = ViewFor(*e);
        d.readingAgeSeconds = reading_freshness::AgeMs(d.view->readingTick, GetTickCount64()) / 1000;
        d.receiverBound = e->st.rawReportPolicy;
        if (!d.view->live && d.receiverBound) {
            d.millivolts = 0;
            d.detail.clear();
            d.levelText.clear();
        }
        devices.push_back(std::move(d));
    }
    WriteStatusSnapshot(devices, "snapshot", LOW_BATTERY);
}

void Reconcile();

// Last percentage read while NOT charging, per device name (the name, not the key: a device moved
// from its receiver to a cable gets a new key). Some devices restart their charge estimate when a
// cable goes in -- a Logitech G502 X reports ~50% at first and only reaches its real 70-something
// after a while -- but a battery does not drop while charging, so until the reading catches up the
// last value from before charging is shown.
battery_state::ChargeSmoother g_chargeSmoother;

// Devices whose percent comes from their voltage (Logitech G headsets: G PRO X Wireless, G733...) read far too
// high while charging and just after; see voltage_charge.h.
std::map<std::wstring, voltage_charge::State> g_voltageCharge;

void SmoothCharging(DeviceStatus& s) {
    if (s.rawReportPolicy || s.batteryBand != BatteryBand::Unreported) return;
    if (s.percent < 0 || s.name.empty() || s.name.find(L"wireless device") != std::wstring::npos) return;
    ULONGLONG now = GetTickCount64();
    if (s.percentFromVoltage) {
        int shown = voltage_charge::Adjust(g_voltageCharge[s.name], s.charging, s.full, s.percent, s.millivolts,
                                           (voltage_charge::Curve)s.chargeCurve, now);
        if (shown != s.percent) {
            s.percent = shown;
            s.levelText.clear();
        }
        return;
    }
    g_chargeSmoother.Apply(s, now);
}

// ---- per-device data: two connections of one device, battery only, reset, delete, forget ------------------

bool g_prefsDirty = false;
ULONGLONG g_lastForgetCheck = 0;  // set on the first poll, so the first check runs an hour after the start
constexpr long long kForgetAfterSec = 7LL * 24 * 3600;

// The key a connection is shown under: its own, or the device it was joined to (one step; joins never chain).
std::wstring JoinTarget(const std::wstring& key) {
    const device_prefs::Prefs* p = device_prefs::Find(key);
    return p && !p->joinTo.empty() && p->joinTo != key ? p->joinTo : key;
}

// Connections joined to `key`.
std::vector<std::wstring> JoinedTo(const std::wstring& key) {
    std::vector<std::wstring> out;
    for (const auto& [k, p] : device_prefs::All())
        if (p.joinTo == key && k != key) out.push_back(k);
    return out;
}

// Remembers when a device was last listed (hourly, so the registry is not written on every poll) and its name,
// which names a joined device while only its other connection answers and labels it in "Forget a device".
void NoteSeen(const DeviceStatus& s) {
    long long now = (long long)time(nullptr);
    auto& p = device_prefs::Get(s.key);
    if (now - p.lastSeen >= 3600) {
        p.lastSeen = now;
        g_prefsDirty = true;
    }
    std::wstring name = s.name;
    name.erase(std::remove_if(name.begin(), name.end(), [](wchar_t c) { return c == L'\t' || c == L'\r' || c == L'\n'; }), name.end());
    if (!name.empty() && p.extra[L"name"] != name) {
        p.extra[L"name"] = name;
        g_prefsDirty = true;
    }
}

// Two connections of one device (e.g. a keyboard's Bluetooth and 2.4 GHz) are shown as one: every reading of a
// joined connection is listed under the device it was joined to, and when both answer, one reading wins (the more
// complete one; never an average). They share one history, settings and statistics from then on.
void JoinConnections(std::vector<DeviceStatus>& results) {
    std::map<std::wstring, DeviceKind> kinds;
    for (const auto& s : results) kinds[s.key] = s.kind;
    if (device_prefs::SeparateMismatched(kinds)) g_prefsDirty = true;
    std::map<std::wstring, size_t> best;  // target key -> index of the winning reading
    auto score = [](const DeviceStatus& s) { return !s.connected ? 0 : s.percent < 0 ? 1 : s.asleep ? 2 : 3; };
    std::vector<bool> keep(results.size(), true), own(results.size(), true);
    for (size_t i = 0; i < results.size(); i++) {
        std::wstring target = JoinTarget(results[i].key);
        own[i] = target == results[i].key;
        if (!own[i]) results[i].joinedFrom = results[i].key;
        results[i].key = target;
        auto it = best.find(target);
        if (it == best.end()) { best[target] = i; continue; }
        size_t j = it->second;
        int si = score(results[i]), sj = score(results[j]);
        bool iWins = si != sj ? si > sj : (own[i] != own[j] ? (bool)own[i] : results[i].charging && !results[j].charging);
        if (iWins) {
            keep[j] = false;
            it->second = i;
        } else {
            keep[i] = false;
        }
    }
    std::vector<DeviceStatus> out;
    for (size_t i = 0; i < results.size(); i++) {
        if (!keep[i]) continue;
        if (!own[i]) {  // the kept device's own name while only the other connection answers
            const device_prefs::Prefs* p = device_prefs::Find(results[i].key);
            if (p) {
                auto n = p->extra.find(L"name");
                if (n != p->extra.end() && !n->second.empty()) results[i].name = n->second;
            }
        }
        out.push_back(std::move(results[i]));
    }
    results = std::move(out);
}

void DeleteTrackerRecord(const std::wstring& key) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kTrackerKey, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueW(k, key.c_str());
        RegCloseKey(k);
    }
}

// Deletes a device's recorded readings, charging sessions and battery-tracking record.
void ClearMeasurements(const std::wstring& key) {
    battery_history::ClearDevice(key);
    battery_intelligence::ClearChargingHistory(key);
    DeleteTrackerRecord(key);
    auto it = g_entries.find(key);
    if (it != g_entries.end()) {
        it->second.charge = charge::Tracker{};
        it->second.chargeRecord = ChargeRecord{};
    }
}

// Forgets everything about a device: readings, statistics, name, place, settings, alerts.
void ForgetDevice(const std::wstring& key) {
    ClearMeasurements(key);
    device_prefs::Forget(key);
    g_prefsDirty = true;
    if (g_aliases.erase(key)) SaveAliases();
    if (g_hidden.erase(key)) SaveHidden();
    auto o = std::find(g_order.begin(), g_order.end(), key);
    if (o != g_order.end()) { g_order.erase(o); SaveOrder(); }
    if (g_alertOverrides.erase(key)) SaveAlertThresholds();
    g_alertLatches.erase(key);
    auto it = g_entries.find(key);
    if (it != g_entries.end()) {
        if (it->second.added) TrayDelete(it->second.uid);
        if (it->second.icon) DestroyIcon(it->second.icon);
        g_entries.erase(it);
    }
}

// Devices known from earlier (readings, a name, a place or other settings) that are not listed right now.
std::vector<std::wstring> GoneDevices() {
    std::set<std::wstring> keys = battery_history::Keys();
    for (const auto& [k, p] : device_prefs::All()) keys.insert(k);
    for (const auto& [k, v] : g_aliases) keys.insert(k);
    for (const auto& k : g_hidden) keys.insert(k);
    for (const auto& k : g_order) keys.insert(k);
    for (const auto& [k, v] : g_alertOverrides) keys.insert(k);
    std::vector<std::wstring> out;
    for (const auto& k : keys)
        if (!g_entries.count(k) && JoinTarget(k) == k) out.push_back(k);
    return out;
}

std::wstring KnownName(const std::wstring& key) {
    auto a = g_aliases.find(key);
    if (a != g_aliases.end() && !a->second.empty()) return a->second;
    const device_prefs::Prefs* p = device_prefs::Find(key);
    if (p) {
        auto n = p->extra.find(L"name");
        if (n != p->extra.end() && !n->second.empty()) return n->second;
    }
    return key;
}

// A device not listed for 7 days loses its readings, place, name and settings, so a device plugged in once does
// not stay around. Its age is when it was last listed, else its newest reading; with neither, the clock starts now.
void ForgetGoneDevices() {
    long long now = (long long)time(nullptr);
    for (const auto& key : GoneDevices()) {
        const device_prefs::Prefs* p = device_prefs::Find(key);
        long long last = std::max<long long>(battery_history::LastReadingTime(key), p ? p->lastSeen : 0);
        for (const auto& source : JoinedTo(key)) {  // a connection that answers keeps the device it is joined to
            const device_prefs::Prefs* sp = device_prefs::Find(source);
            if (sp) last = std::max(last, sp->lastSeen);
        }
        if (last <= 0) {
            device_prefs::Get(key).lastSeen = now;
            g_prefsDirty = true;
        } else if (now - last > kForgetAfterSec) {
            for (const auto& source : JoinedTo(key)) ForgetDevice(source);
            ForgetDevice(key);
        }
    }
}

void SavePrefsIfDirty() {
    if (!g_prefsDirty || g_demo) return;
    device_prefs::Save();
    g_prefsDirty = false;
}

void UpdateDashboard() {
    if (!dashboard::IsOpen()) return;
    std::vector<dashboard::Device> devices;
    for (auto* e : OrderedEntries(false)) {
        auto view = ViewFor(*e);
        devices.push_back({battery_state::ForDashboard(e->st, view), view.percent,
                           ReasonText(view.reason), FreshnessText(view), view.dim});
    }
    dashboard::UpdateDevices(std::move(devices), battery_history::GetStore());
}

// Idle-aware polling can suspend queries for hours. Age the displayed reading
// without waking hardware or feeding another sample to history and alerts.
void RefreshReadingAge() {
    static ULONGLONG previousTick = 0;
    const auto now = GetTickCount64();
    const auto previous = std::max(previousTick, g_lastPollTick);
    previousTick = now;
    bool changed = false;
    for (auto& [key, entry] : g_entries) {
        const auto tick = entry.reading.tick;
        if (!tick || (reading_freshness::AgeMinutes(tick, previous) == reading_freshness::AgeMinutes(tick, now) &&
                      reading_freshness::Classify(tick, previous, g_pollIntervalMs) ==
                      reading_freshness::Classify(tick, now, g_pollIntervalMs))) continue;
        ApplyEntry(entry);
        changed = true;
    }
    if (changed) {
        UpdatePlaceholder();
        UpdateWidget();
        UpdateDashboard();
        UpdateStatusSnapshot();
    }
}

void OnResults(DevicePollSnapshot& poll) {
    auto& results = poll.devices;
    g_unsupported.clear();
    results.erase(std::remove_if(results.begin(), results.end(), [](const DeviceStatus& s) {
                      if (s.unsupported) g_unsupported.push_back(s);
                      return s.unsupported;
                  }), results.end());
    for (auto& s : results) SmoothCharging(s);
    if (!g_demo) for (const auto& s : results) NoteSeen(s);  // every connection, before joined ones take another key
    JoinConnections(results);
    std::map<std::wstring, bool> seen;
    ULONGLONG tick = GetTickCount64();
    ULONGLONG sampleMs = g_lastPollTick ? std::min<ULONGLONG>(tick - g_lastPollTick, g_pollIntervalMs) : 0;
    g_lastPollTick = tick;
    for (auto& s : results) {
        // A missing model/unit lookup does not prove that the receiver changed.
        if (s.transportSlot >= 0 && std::any_of(g_entries.begin(), g_entries.end(), [&](const auto& pair) {
                return battery_state::AmbiguousSlot(s, pair.second.reading);
            })) {
            poll.slotOutcomes[{s.transportId, s.transportSlot}] = BatteryOutcome::QueryFailed;
            continue;
        }
        auto found = g_entries.find(s.key);
        if (found != g_entries.end() && !battery_state::CanApply(s, found->second.reading)) {
            const auto& r = found->second.reading;
            poll.slotOutcomes[{r.transport, r.slot}] = BatteryOutcome::QueryFailed;
            continue;
        }
        auto& e = g_entries[s.key];
        if (!e.uid) {
            e.uid = StableId(s.key);
            if (!s.rawReportPolicy && s.showLastBatteryOffline && s.percent < 0 && g_recordHistory &&
                !device_prefs::BatteryOnly(s.key)) {
                const auto now = static_cast<int64_t>(time(nullptr));
                e.reading.percent = battery_history::GetStore().Summarize(s.key, now - battery_history::kRetentionSeconds, now).last;
            }
        }
        const int previous = e.st.connected && !e.st.asleep ? e.st.percent : -1;  // the last fresh reading
        bool replaced = false;
        if (s.rawReportPolicy && !battery_state::Confirmed(s)) {
            auto prior = poll.priorReports.find(s.cacheIdentity);
            if (prior != poll.priorReports.end())
                replaced = battery_state::Observe(e.reading, prior->second, tick).resetTracking;
        }
        const auto observation = battery_state::Observe(e.reading, s, tick);
        if (observation.sample && e.reading.utc.empty()) e.reading.utc = IsoTimestampNow();
        replaced = replaced || observation.resetTracking;
        if (replaced) {
            g_alertLatches.erase(s.key);
            e.chargedLatch = {};
            e.lowWarned = e.limitWarned = e.shortWarned = false;
            e.charge = {};
            e.chargeRecord = {};
            e.chargeLoaded = true;
        }
        const int previousPercent = replaced ? -1 : previous;
        if (!replaced && s.percent < 0 && e.st.batteryBand != BatteryBand::Unreported) {
            s.batteryBand = e.st.batteryBand;
            s.MissedPowerReport();
        }
        e.st = s;
        e.lastSeen = tick;
        e.missStreak = 0;
        seen[s.key] = true;
        // The rules below ignore levels that are missing or asleep, and some follow a charge without a level.
        if (s.rawReportPolicy && !battery_state::CanMeasure(s, e.reading, observation, tick, g_pollIntervalMs)) {
            ApplyEntry(e);
            continue;
        }
        const int64_t receivedAt = s.reportSeconds > 0 ? s.reportSeconds : (int64_t)time(nullptr);
        // Evaluate even in widget mode: ApplyEntry only manages tray icons.
        // Alert latches are kept by stable device key even if the driver briefly stops reporting it.
        alerts::LowLatch& latch = g_alertLatches[s.key];
        alerts::LowAlert low = IsHidden(s.key) ? alerts::LowAlert::None
                             : alerts::EvaluateLow(s, alerts::EffectiveThreshold(g_alertOverrides, s.key, g_defaultThreshold), latch, g_tieredAlerts);
        e.lowWarned = latch.low;
        bool notify = low != alerts::LowAlert::None;
        if (g_alertLatches.size() > 256) g_alertLatches.erase(g_alertLatches.begin());
        bool charged = alerts::ShouldNotifyCharged(s, previousPercent, e.chargedLatch) && g_chargedAlert && !IsHidden(s.key);
        const bool batteryOnly = device_prefs::BatteryOnly(s.key);  // nothing recorded or worked out for it
        if (g_recordHistory && !batteryOnly && !s.PowerPending()) {
            if (s.connected && !s.asleep && s.percent >= 0)
                battery_history::Observe(s.key, s.percent, s.HistoryOnPower(), receivedAt);
            if (!g_demo) battery_intelligence::ObserveDevice(s, receivedAt, previousPercent);
        }
        bool limit = !IsHidden(s.key) && alerts::ShouldNotifyChargeLimit(s, g_chargeLimit, previousPercent, e.limitWarned);
        if (s.connected && !s.asleep && !batteryOnly && !s.PowerPending())
            charge::Observe(e.charge, s.charging, s.percent, receivedAt);
        bool shortRuntime = false;
        std::wstring left;
        if (g_shortRuntimeAlert && !batteryOnly && !notify && !IsHidden(s.key) &&
            s.connected && !s.asleep && s.percent >= 0 && !s.PowerPending() && !s.full) {
            int threshold = alerts::EffectiveThreshold(g_alertOverrides, s.key, g_defaultThreshold);
            double hours = s.charging ? -1 : battery_history::HoursRemaining(s.key);
            if (threshold != alerts::kDisabled &&
                charge::ShouldWarnShortRuntime(hours, s.charging, s.percent, threshold, e.shortWarned)) {
                shortRuntime = true;
                left = battery_history::RemainingText(s.key);
            }
        } else if (s.OnExternalPower()) {
            e.shortWarned = false;
        }
        if (!g_demo && !batteryOnly && !s.PowerPending() && (g_trackSince || g_trackAwake)) TrackCharge(e, s, sampleMs);
        ApplyEntry(e);
        if (notify) ShowBatteryAlert(e, low);
        else if (charged) ShowChargedAlert(e);
        else if (limit) ShowChargeLimitAlert(e);
        else if (shortRuntime && !left.empty()) ShowShortRuntimeAlert(e, left);
    }
    // Devices answering right now, by name: a device plugged in by cable (or on Bluetooth) also
    // has an entry from its receiver, which stops answering then. Generic names are not matched.
    std::set<std::wstring> liveNames;
    for (auto& s : results)
        if (s.connected && !s.asleep && s.percent >= 0 && s.name.find(L"wireless device") == std::wstring::npos)
            liveNames.insert(s.name);
    for (auto it = g_entries.begin(); it != g_entries.end();) {
        auto& e = it->second;
        if (seen.count(it->first)) { ++it; continue; }
        using battery_state::MissingAction;
        const auto missing = battery_state::Missing(e.st, e.reading, poll, e.lastSeen, tick,
                                                    g_pollIntervalMs, liveNames.count(e.st.name) != 0);
        if (missing == MissingAction::KeepBound || missing == MissingAction::KeepGrace) {
            ++e.missStreak;
            if (missing == MissingAction::KeepBound) {
                battery_state::MarkMissing(e.st, battery_state::MissingOutcome(e.reading, poll));
            } else if (e.missStreak >= 2) {
                // One missed answer is usually a receiver busy with input reports, not a sleeping device:
                // keep the value solid and only dim it from the second missed poll on (PR #303).
                e.st.percent = -1;
                e.st.asleep = true;
            }
            ApplyEntry(e);
            ++it;
        } else {
            if (missing == MissingAction::Invalidate) g_alertLatches.erase(it->first);
            if (e.added) TrayDelete(e.uid);
            if (e.icon) DestroyIcon(e.icon);
            it = g_entries.erase(it);
        }
    }
    // Hourly, and the first check only an hour after the app started: right after a start (or a week with the PC
    // off) a sleeping or slow device may not have answered yet, and must not be forgotten for that.
    if (!g_lastForgetCheck) g_lastForgetCheck = GetTickCount64();
    if (!g_demo && GetTickCount64() - g_lastForgetCheck > 3600ULL * 1000) {
        g_lastForgetCheck = GetTickCount64();
        ForgetGoneDevices();
    }
    SavePrefsIfDirty();
    Reconcile();  // react to the new device list now, not at the next timer tick
    UpdatePlaceholder();
    UpdateWidget();
    UpdateDashboard();
    // Write the snapshot here, not in UpdateWidget(): that function returns early
    // when the taskbar widget is unavailable (tray-icon mode), and YASB must
    // still see the devices after every poll.
    UpdateStatusSnapshot();
    memory_trim::Soon();  // the poll (HID, Bluetooth, drivers) is done: give its pages back until the next one
}

bool NothingShown() {
    for (const auto& [k, e] : g_entries)
        if (IsShown(e)) return false;
    return true;
}

// Makes the actual display match the chosen mode; falls back to tray icons if the taskbar
// widget cannot be created (e.g. Explorer not ready yet). Called once a second.
// With "Move to tray when no devices" the strip gives way to the tray placeholder while nothing is shown.
void Reconcile() {
    // Taskbar mode, option on, nothing to show: the strip is replaced by the tray placeholder.
    bool emptyToTray = g_wantWidget && g_trayWhenEmpty && NothingShown();
    bool wasAlive = widget::Alive();
    // Keep, create or remove the strip.
    bool alive = g_wantWidget && !emptyToTray && wasAlive;
    if (g_wantWidget && !emptyToTray && !alive) alive = widget::Create(g_inst, g_hwnd, WM_WIDGET_CLICK, WM_WIDGET_HOVER, g_lightTaskbar);
    if (!g_wantWidget || emptyToTray) widget::Destroy();
    // Stays in widget mode while swapped, so device icons are not added to the tray in between.
    bool useWidget = alive || emptyToTray;
    bool changed = useWidget != g_useWidget || emptyToTray != g_emptyToTray;
    g_useWidget = useWidget;
    g_emptyToTray = emptyToTray;
    // Refresh after a change, or when the strip was just re-created.
    if (changed || (alive && !wasAlive)) {
        for (auto& [k, e] : g_entries) ApplyEntry(e);
        UpdatePlaceholder();
        UpdateWidget();
    } else if (g_useWidget) {
        widget::Reposition();
    } else {
        // Retry tray icons whose NIM_ADD failed while the shell notification area was starting.
        bool anyAdded = false;
        for (auto& [k, e] : g_entries) {
            if (!e.added && IsShown(e)) ApplyEntry(e);
            anyAdded |= e.added;
        }
        if (anyAdded == g_placeholder) UpdatePlaceholder();
    }
}

void SetMode(bool useWidget) {
    g_wantWidget = useWidget;
    SaveWidgetMode(useWidget);
    Reconcile();
}

void SetWidgetBackground(bool on) {
    g_widgetBackground = on;
    SaveWidgetBackground(on);
    widget::SetBackground(on);
}

void SetKeepMouseLastKnown(bool on) {
    g_keepMouseLastKnown = on;
    SaveBoolSetting(L"KeepMouseLastKnown", on);
    for (auto& [k, e] : g_entries) ApplyEntry(e);
    UpdatePlaceholder();
    UpdateWidget();
    UpdateStatusSnapshot();
}

void SetHideLastKnown(bool on) {
    g_hideLastKnown = on;
    SaveHideLastKnown(on);
    for (auto& [k, e] : g_entries) ApplyEntry(e);
    UpdatePlaceholder();
    UpdateWidget();
    UpdateStatusSnapshot();
}

void SetTrayWhenEmpty(bool on) {
    g_trayWhenEmpty = on;
    SaveTrayWhenEmpty(on);
    Reconcile();
}

void SetShowDisconnectedDevices(bool on) {
    g_showDisconnectedDevices = on;
    SaveShowDisconnectedDevices(on);
    for (auto& [k, e] : g_entries) ApplyEntry(e);
    UpdatePlaceholder();
    UpdateWidget();
}

void SetDimSleeping(bool on) {
    g_dimSleeping = on;
    SaveDimSleeping(on);
    for (auto& [k, e] : g_entries) ApplyEntry(e);
    UpdateWidget();
    UpdateDashboard();
}

void ReAddAll() {
    g_placeholder = false;
    for (auto& [k, e] : g_entries) { e.added = false; ApplyEntry(e); }
    UpdatePlaceholder();
}

// Switches the UI language ("" = follow Windows) and redraws everything that shows text.
void SetLanguage(const std::wstring& code);

void RedrawAll() {
    if (g_alertIconAdded) {  // alert icon shares the placeholder's HICON
        KillTimer(g_hwnd, TIMER_ALERT_ICON);
        TrayDelete(ALERT_ICON_ID);
        g_alertIconAdded = false;
    }
    if (g_placeholderIcon) {
        DestroyIcon(g_placeholderIcon);
        g_placeholderIcon = nullptr;
        if (g_placeholder) { TrayDelete(PLACEHOLDER_ID); g_placeholder = false; }
    }
    for (auto& [k, e] : g_entries) { e.iconSig.clear(); ApplyEntry(e); }
    UpdatePlaceholder();
    UpdateMicIcon();  // follows the taskbar theme and the language
    UpdateMixerIcon(true);
}

void SetLanguage(const std::wstring& code) {
    i18n::SetChoice(code);
    RedrawAll();  // tray tooltips and the placeholder text
    UpdateWidget();
}

void SetConnectionIcons(bool on) {
    g_connectionIcons = on;
    SaveConnectionIcons(on);
    widget::SetConnectionIcons(on);
}

void SetWidgetStyle(widget::Style style) {
    g_widgetStyle = style;
    SaveWidgetStyle(style);
    widget::SetStyle(style);
}

void SetShowPercentSign(bool on) {
    g_showPercentSign = on;
    SaveShowPercentSign(on);
    widget::SetShowPercentSign(on);
}

void SetShowLevelBar(bool on) {
    g_showLevelBar = on;
    SaveShowLevelBar(on);
    widget::SetShowLevelBar(on);
}

void SetMakeRoom(bool on) {
    g_makeRoom = on;
    SaveMakeRoom(on);
    widget::SetMakeRoom(on);
}

// Choosing a placement in the menu replaces the spot the widget was dragged to.
void SetTaskbarOffset(int px) {
    SaveTaskbarOffset(px);
    widget::ClearDraggedSpot();
    if (g_useWidget) widget::Reposition();
}

void SetWidgetPlace(widget::VerticalPlace p) {
    g_verticalPlace = p;
    SaveVerticalPlace(p);
    widget::ClearDraggedSpot();
    widget::SetVerticalPlace(p);
}

void SetBeforeApps(bool on) {
    if (on) widget::ClearDraggedSpot();
    g_beforeApps = on;
    SaveBeforeApps(on);
    widget::SetBeforeApps(on);
}

void SetAfterApps(bool on) {
    if (on) widget::ClearDraggedSpot();
    g_afterApps = on;
    SaveAfterApps(on);
    widget::SetAfterApps(on);
}

void SetRingWhenCrowded(bool on) {
    g_ringWhenCrowded = on;
    SaveRingWhenCrowded(on);
    widget::SetRingWhenCrowded(on);
}

void SetHeightOffset(int px) {
    g_heightOffset = px;
    SaveHeightOffset(px);
    widget::SetHeightOffset(px);
}

void SetFarLeft(bool on) {
    if (on) widget::ClearDraggedSpot();
    g_farLeft = on;
    SaveFarLeft(on);
    widget::SetFarLeft(on);
}

void SetBrandColors(bool on) {
    g_brandColors = on;
    SaveBrandColors(on);
    RedrawAll();
    UpdateWidget();
}

void SetChargeLimit(int limit) {
    g_chargeLimit = limit;
    DWORD v = (DWORD)limit;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"ChargeLimitAlert", REG_DWORD, &v, sizeof(v));
    for (auto& [k, e] : g_entries) e.limitWarned = false;
}

// DefaultAlertThreshold: -1 = off; missing or invalid = 20%.
int LoadDefaultThreshold() {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"DefaultAlertThreshold", RRF_RT_REG_DWORD, nullptr, &v, &sz) != ERROR_SUCCESS)
        return alerts::kDefaultThreshold;
    return alerts::ValidOverride((int)v) ? (int)v : alerts::kDefaultThreshold;
}

// After a device's level changes: its low-battery alert may show again. The caller asks for a fresh
// reading, so the new level is never judged on stale data.
void RearmLowAlert(const std::wstring& key) {
    g_alertLatches.erase(key);
    auto it = g_entries.find(key);
    if (it != g_entries.end()) it->second.lowWarned = false;
}

void SetDefaultThreshold(int threshold) {
    if (!alerts::ValidOverride(threshold) || threshold == g_defaultThreshold) return;
    g_defaultThreshold = threshold;
    DWORD v = (DWORD)threshold;
    if (threshold == alerts::kDefaultThreshold) RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"DefaultAlertThreshold");
    else RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"DefaultAlertThreshold", REG_DWORD, &v, sizeof(v));
    for (auto& [k, e] : g_entries)
        if (alerts::OverrideFor(g_alertOverrides, k) == alerts::kUseDefault) RearmLowAlert(k);
    SetEvent(g_refreshEvt);
}

// "Use this level for all devices": drops the per-device levels.
void ResetAlertOverrides() {
    std::map<std::wstring, int> dropped;
    dropped.swap(g_alertOverrides);
    SaveAlertThresholds();
    for (auto& [k, threshold] : dropped) RearmLowAlert(k);
    SetEvent(g_refreshEvt);
}

bool Confirm(const std::wstring& title, const std::wstring& text, const char* icon);

void ClearAllHistory() {
    if (!Confirm(T(L"Battery history"), T(L"Clear the battery history of every device? This cannot be undone."), "trash")) return;
    if (!battery_history::ClearAll()) {
        kwin::Say(DialogOwner(), T(L"Battery history"), T(L"Could not save history changes."));
        return;
    }
    UpdateDashboard();
    UpdateWidget();  // time-to-empty and the card's chart
}

int LoadChargeLimit() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"ChargeLimitAlert", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    for (int l : alerts::kChargeLimits)
        if ((int)v == l) return l;
    return 0;
}

void SetTrackSince(bool on) {
    g_trackSince = on;
    SaveTrackSince(on);
    RedrawAll();
    UpdateWidget();
}

void SetTrackAwake(bool on) {
    g_trackAwake = on;
    SaveTrackAwake(on);
    RedrawAll();
    UpdateWidget();
}

void SetTrackEmpty(bool on) {
    g_trackEmpty = on;
    SaveTrackEmpty(on);
    RedrawAll();
    UpdateWidget();
}

void SetPollSeconds(DWORD seconds) {
    g_pollIntervalMs = seconds * 1000;
    SavePollSeconds(seconds);
    SetEvent(g_refreshEvt);  // poll now, so the new interval starts right away
}

void ToggleHidden(const std::wstring& key) {
    if (!g_hidden.erase(key)) g_hidden.insert(key);
    SaveHidden();
    auto it = g_entries.find(key);
    if (it != g_entries.end()) ApplyEntry(it->second);
    UpdatePlaceholder();
    UpdateWidget();
    UpdateStatusSnapshot();
}

void SetDeviceName(const std::wstring& key, const std::wstring& chosen) {
    auto it = g_entries.find(key);
    if (it == g_entries.end() || !aliases::ValidName(chosen)) return;
    if (chosen == it->second.st.name) g_aliases.erase(key);
    else if (g_aliases.count(key) || g_aliases.size() < aliases::kMaxAliases) g_aliases[key] = chosen;
    else return;  // bounded registry value; don't silently drop other users' names
    SaveAliases();
    ApplyEntry(it->second);
    UpdateWidget();
    UpdateStatusSnapshot();
}

void ResetDeviceName(const std::wstring& key) {
    if (!g_aliases.erase(key)) return;
    SaveAliases();
    auto it = g_entries.find(key);
    if (it != g_entries.end()) ApplyEntry(it->second);
    UpdateWidget();
    UpdateStatusSnapshot();
}

void SetAlertOverride(const std::wstring& key, int threshold) {
    if (threshold == alerts::kUseDefault) g_alertOverrides.erase(key);
    else if (alerts::ValidOverride(threshold)) g_alertOverrides[key] = threshold;
    else return;
    SaveAlertThresholds();
    RearmLowAlert(key);
    SetEvent(g_refreshEvt);  // reconsider with a fresh reading; never alert from stale data
}

// Swaps a shown device with its neighbour (dir -1 = left, +1 = right) and remembers the new order.
void MoveEntry(const std::wstring& key, int dir) {
    std::vector<TrayEntry*> list = OrderedEntries(true);
    auto pos = std::find_if(list.begin(), list.end(), [&](const TrayEntry* e) { return e->st.key == key; });
    if (pos == list.end()) return;
    ptrdiff_t i = pos - list.begin(), j = i + dir;
    if (j < 0 || j >= (ptrdiff_t)list.size()) return;
    std::swap(list[i], list[j]);
    std::vector<std::wstring> order;
    for (auto* e : list) order.push_back(e->st.key);
    for (auto& k : g_order)  // keep the places of devices that are not shown right now
        if (std::find(order.begin(), order.end(), k) == order.end()) order.push_back(k);
    g_order = order;
    SaveOrder();
    UpdateWidget();
    UpdateStatusSnapshot();
}

// ---- per-device look and data, from the device menu ----------------------------------------------------

std::wstring EntryName(const std::wstring& key) {
    auto it = g_entries.find(key);
    return it != g_entries.end() ? DisplayName(it->second) : KnownName(key);
}

bool Confirm(const std::wstring& title, const std::wstring& text, const char* icon) { return kwin::Ask(DialogOwner(), title, text, icon); }

void PrefsChanged() {
    g_prefsDirty = true;
    SavePrefsIfDirty();
    for (auto& [k, e] : g_entries) ApplyEntry(e);
    UpdateWidget();
}

// --trace: a free-form line in the trace log (any thread).
void TraceText(const std::wstring& text) {
    if (!g_trace) return;
    wchar_t path[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, path)) return;
    wcscat_s(path, L"wirelessbattery-trace.log");
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"a, ccs=UTF-8") != 0 || !f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"%02d:%02d:%02d.%03d  %ls\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, text.c_str());
    fclose(f);
}

// "Disconnect idle Bluetooth controllers" (opt-in, off by default; see controller_idle.h).
int g_idleMinutes = 0;                            // 0 = off, else one of controller_idle::kIntervals
controller_idle::Disconnector* g_idle = nullptr;  // owned by g_sources
struct IdleNotice { std::wstring key, name; int minutes; };

int LoadIdleMinutes() {
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"IdleControllerDisconnectMinutes", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return controller_idle::ValidInterval(v);
}

bool NoIdleDisconnect(const std::wstring& key) {
    const device_prefs::Prefs* p = device_prefs::Find(key);
    return p && p->extra.count(L"noidle");
}

// Hands the listed Bluetooth game controllers to the watcher (nothing while the option is off).
void UpdateIdleTargets() {
    if (!g_idle) return;
    std::vector<controller_idle::Target> targets;
    if (g_idleMinutes)
        for (const auto& [k, e] : g_entries)
            if (e.st.connected && e.st.kind == DeviceKind::Gamepad && !e.st.btContainer.empty())
                targets.push_back({ k, DisplayName(e), e.st.btContainer, NoIdleDisconnect(k) });
    g_idle->Configure(g_idleMinutes, std::move(targets));
}

void SetIdleMinutes(int minutes) {
    g_idleMinutes = controller_idle::ValidInterval((std::uint32_t)minutes);
    DWORD v = (DWORD)g_idleMinutes;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, L"IdleControllerDisconnectMinutes", REG_DWORD, &v, sizeof(v));
    UpdateIdleTargets();
}

void ToggleNoIdleDisconnect(const std::wstring& key) {
    auto& extra = device_prefs::Get(key).extra;
    if (extra.count(L"noidle")) extra.erase(L"noidle");
    else extra[L"noidle"] = L"1";
    PrefsChanged();
    UpdateIdleTargets();
}

// The common dialogs are loaded when used, so the app does not need comdlg32 at start.
template <class Fn>
Fn CommonDialog(const char* name) {
    static HMODULE dll = LoadLibraryW(L"comdlg32.dll");
    return dll ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(dll, name))) : nullptr;
}

void ChooseDeviceIcon(const std::wstring& key) {
    auto open = CommonDialog<BOOL(WINAPI*)(LPOPENFILENAMEW)>("GetOpenFileNameW");
    if (!open) return;
    wchar_t file[MAX_PATH] = {};
    std::wstring filter = std::wstring(T(L"Images")) + L" (*.ico;*.png;*.bmp;*.gif;*.jpg;*.jpeg)";
    filter.push_back(L'\0');
    filter += L"*.ico;*.png;*.bmp;*.gif;*.jpg;*.jpeg";
    filter.push_back(L'\0');
    filter.push_back(L'\0');
    std::wstring title = T(L"Custom icon...");
    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner = DialogOwner();
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (!open(&ofn)) return;
    if (!icon_image::Readable(file)) {
        kwin::Say(DialogOwner(), T(L"Custom icon"), T(L"This picture cannot be read. Choose an ICO, PNG, BMP, GIF or JPEG file."));
        return;
    }
    icon_image::ClearCache();
    device_prefs::Get(key).icon = file;
    PrefsChanged();
}

void ChooseDeviceColor(const std::wstring& key) {
    auto choose = CommonDialog<BOOL(WINAPI*)(LPCHOOSECOLORW)>("ChooseColorW");
    if (!choose) return;
    static COLORREF custom[16] = {};
    auto& p = device_prefs::Get(key);
    CHOOSECOLORW cc{ sizeof(cc) };
    cc.hwndOwner = DialogOwner();
    cc.lpCustColors = custom;
    cc.rgbResult = p.color >= 0 ? RGB((p.color >> 16) & 0xFF, (p.color >> 8) & 0xFF, p.color & 0xFF) : RGB(0, 120, 212);
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!choose(&cc)) return;
    p.color = (GetRValue(cc.rgbResult) << 16) | (GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult);
    PrefsChanged();
}

void SetBatteryOnly(const std::wstring& key, bool on) {
    if (on) {
        std::wstring q = TF(L"Only the level of {name} will be shown: nothing is recorded or worked out for it, and its battery history and statistics are deleted now. Continue?",
                            { { L"name", EntryName(key) } });
        if (!Confirm(T(L"Battery only"), q, "warn")) return;
        ClearMeasurements(key);
    }
    device_prefs::Get(key).batteryOnly = on;
    PrefsChanged();
}

void ResetMeasurements(const std::wstring& key) {
    std::wstring q = TF(L"Delete the battery history and statistics of {name}? Measuring starts again from now.", { { L"name", EntryName(key) } });
    if (!Confirm(T(L"Reset measurements"), q, "refresh")) return;
    ClearMeasurements(key);
    UpdateWidget();
}

void DeleteDevice(const std::wstring& key) {
    std::wstring q = TF(L"Forget {name}? Its battery history, statistics, name and settings are deleted. If it connects again, it shows up as a new device.",
                        { { L"name", EntryName(key) } });
    if (!Confirm(T(L"Delete device"), q, "trash")) return;
    for (const auto& source : JoinedTo(key)) ForgetDevice(source);
    ForgetDevice(key);
    SavePrefsIfDirty();
    UpdatePlaceholder();
    UpdateWidget();
}

// Shows `key` (and the connections joined to it) under `target` from now on.
void JoinDevices(const std::wstring& key, const std::wstring& target) {
    std::wstring into = JoinTarget(target);
    if (into == key) return;
    for (const auto& source : JoinedTo(key)) device_prefs::Get(source).joinTo = into;
    device_prefs::Get(key).joinTo = into;
    g_prefsDirty = true;
    SavePrefsIfDirty();
    auto it = g_entries.find(key);
    if (it != g_entries.end()) {
        if (it->second.added) TrayDelete(it->second.uid);
        if (it->second.icon) DestroyIcon(it->second.icon);
        g_entries.erase(it);
    }
    UpdateWidget();
    SetEvent(g_refreshEvt);  // read both connections now, under the one device
}

// "hideon" in a device's prefs: the monitors whose taskbar leaves it out, separated by '|'.
std::vector<std::wstring> HiddenMonitors(const std::wstring& key) {
    std::vector<std::wstring> out;
    const device_prefs::Prefs* p = device_prefs::Find(key);
    if (!p) return out;
    auto it = p->extra.find(L"hideon");
    if (it == p->extra.end()) return out;
    size_t start = 0;
    while (start <= it->second.size()) {
        size_t end = it->second.find(L'|', start);
        std::wstring id = it->second.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (!id.empty()) out.push_back(id);
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return out;
}

bool HiddenOnMonitor(const std::wstring& key, const std::wstring& monitor) {
    auto ids = HiddenMonitors(key);
    return std::find(ids.begin(), ids.end(), monitor) != ids.end();
}

void ToggleOnMonitor(const std::wstring& key, const std::wstring& monitor) {
    if (monitor.empty()) return;
    auto ids = HiddenMonitors(key);
    auto it = std::find(ids.begin(), ids.end(), monitor);
    if (it != ids.end()) ids.erase(it);
    else ids.push_back(monitor);
    std::wstring joined;
    for (const auto& id : ids) joined += (joined.empty() ? L"" : L"|") + id;
    auto& p = device_prefs::Get(key);
    if (joined.empty()) p.extra.erase(L"hideon");
    else p.extra[L"hideon"] = joined;
    PrefsChanged();
}

void SeparateDevices(const std::wstring& key) {
    for (const auto& source : JoinedTo(key)) device_prefs::Get(source).joinTo.clear();
    g_prefsDirty = true;
    SavePrefsIfDirty();
    SetEvent(g_refreshEvt);
}

// ---- opt-in headset settings (HeadsetControl) ------------------------------------------------
// The one exception to the read-only rule: with "Headset controls (HeadsetControl)" on, a headset's menu offers
// the settings HeadsetControl lists for it, and headsetcontrol.exe runs only when one is clicked. Nothing is
// sent on a poll, at startup, on a timer or after a reconnect. Headsets don't report most of these values back,
// so the tick shows the last value set from this menu (saved per device key), not a reading.

// The HeadsetControl headset behind a menu entry: its own "hsc:VID:PID" entry, or a headset read by a built-in
// driver whose vendor id matches exactly one headset in HeadsetControl's list.
const hsc::Info* HeadsetControlFor(const TrayEntry& e, const std::vector<hsc::Info>& devices) {
    const std::wstring& k = e.st.key;
    if (k.rfind(L"hsc:", 0) == 0 && k.size() >= 13) {
        USHORT vid = (USHORT)wcstoul(k.substr(4, 4).c_str(), nullptr, 16), pid = (USHORT)wcstoul(k.substr(9, 4).c_str(), nullptr, 16);
        for (const auto& d : devices)
            if (d.vid == vid && d.pid == pid) return &d;
        return nullptr;
    }
    if (e.st.kind != DeviceKind::Headset || !e.st.vid) return nullptr;
    const hsc::Info* match = nullptr;
    for (const auto& d : devices)
        if (d.vid == e.st.vid) {
            if (match) return nullptr;  // two headsets of that brand: can't tell which one this is
            match = &d;
        }
    return match;
}

const wchar_t* HeadsetSettingName(headset_settings::Setting s) {
    using headset_settings::Setting;
    switch (s) {
        case Setting::Lights: return T(L"Lights");
        case Setting::Sidetone: return T(L"Sidetone");
        case Setting::InactiveTime: return T(L"Auto power-off");
        case Setting::VoicePrompts: return T(L"Voice prompts");
        case Setting::EqPreset: return T(L"Equalizer preset");
    }
    return L"";
}

std::wstring HeadsetChoiceLabel(headset_settings::Setting s, int value, const hsc::Info& info) {
    using headset_settings::Setting;
    switch (s) {
        case Setting::Lights:
        case Setting::VoicePrompts: return T(value ? L"On" : L"Off");
        case Setting::Sidetone: return T(value == 0 ? L"Off" : value == 32 ? L"Low" : value == 64 ? L"Medium" : L"High");
        case Setting::InactiveTime: return value == 0 ? T(L"Never") : TF(L"{minutes} min", { { L"minutes", std::to_wstring(value) } });
        case Setting::EqPreset:
            if (value >= 0 && value < (int)info.eqPresets.size() && !info.eqPresets[value].empty()) return info.eqPresets[value];
            return TF(L"Preset {number}", { { L"number", std::to_wstring(value + 1) } });
    }
    return L"";
}

HMENU AppendHeadsetSettings(HMENU sub, const std::wstring& key, const hsc::Info& info, UINT first) {
    HMENU hs = CreatePopupMenu();
    const device_prefs::Prefs* prefs = device_prefs::Find(key);
    int eqCount = (int)info.eqPresets.size();
    for (const auto& i : headset_settings::Settings()) {
        int n = headset_settings::ChoiceCount(i, info.caps, eqCount);
        if (!n) continue;
        int last = INT_MIN;  // last value set from this menu (headsets don't report most of these back)
        if (prefs) {
            auto it = prefs->extra.find(i.pref);
            if (it != prefs->extra.end()) last = _wtoi(it->second.c_str());
        }
        HMENU choices = CreatePopupMenu();
        for (int c = 0; c < n; c++) {
            int v = headset_settings::ChoiceValue(i, c);
            AppendMenuW(choices, MF_STRING | (v == last ? MF_CHECKED : 0), first + i.firstSlot + c,
                        HeadsetChoiceLabel(i.setting, v, info).c_str());
        }
        AppendMenuW(hs, MF_POPUP, (UINT_PTR)choices, HeadsetSettingName(i.setting));
    }
    if (!GetMenuItemCount(hs)) AppendMenuW(hs, MF_STRING | MF_GRAYED, 0, T(L"HeadsetControl lists no settings for this headset"));
    AppendMenuW(hs, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hs, MF_STRING | MF_GRAYED, 0, T(L"Ticks show the last choice made here"));
    AppendMenuW(sub, MF_POPUP, (UINT_PTR)hs, T(L"Headset settings"));
    return hs;
}

void TraceLine(const std::wstring& text) {
    if (!g_trace) return;
    wchar_t path[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, path)) return;
    wcscat_s(path, L"wirelessbattery-trace.log");
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"a, ccs=UTF-8") != 0 || !f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"%02d:%02d:%02d.%03d  %ls\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, text.c_str());
    fclose(f);
}

// A click in "Headset settings": the slot is checked against the headset's capabilities again before anything runs.
void ApplyHeadsetSetting(const std::wstring& key, const hsc::Info& info, int slot) {
    headset_settings::Setting setting;
    int value = 0;
    std::vector<std::wstring> argv;
    int eqCount = (int)info.eqPresets.size();
    if (!g_headsetControls || !headset_settings::DecodeSlot(slot, info.caps, eqCount, setting, value) ||
        !headset_settings::BuildArgs(info.caps, eqCount, info.vid, info.pid, setting, value, argv))
        return;
    if (!hsc::ApplyAsync(g_hwnd, WM_HSC_RESULT, key, headset_settings::Find(setting)->pref, value, argv))
        ShowAppNotice(T(L"Headset settings"), T(L"HeadsetControl was not found."), "headset");
}

void OnHeadsetSettingResult(hsc::ApplyResult* r) {
    TraceLine(L"headsetcontrol: " + r->command + L"  -> " + (r->ok ? L"ok" : L"failed") + (r->output.empty() ? L"" : L": " + r->output));
    auto it = g_entries.find(r->key);
    std::wstring name = it != g_entries.end() ? DisplayName(it->second) : L"Headset";
    std::wstring setting;
    for (const auto& i : headset_settings::Settings())
        if (r->pref == i.pref) setting = HeadsetSettingName(i.setting);
    if (r->ok) {
        device_prefs::Get(r->key).extra[r->pref] = std::to_wstring(r->value);
        PrefsChanged();
        ShowAppNotice(T(L"Headset settings"), TF(L"{setting} changed on {name}.", { { L"setting", setting }, { L"name", name } }), "headset", Tone::Full);
    } else {
        ShowAppNotice(T(L"Headset settings"), TF(L"Could not change {setting} on {name}: {error}",
                                                 { { L"setting", setting }, { L"name", name }, { L"error", r->output } }), "headset");
    }
    delete r;
}

void ApplyStyle(int style) {
    g_style = style;
    kui::WindowsIcons(g_windowsIcons && style == kui::kClassic);  // the other styles have their own
    widget::SetLook(style);
    kwin::SetStyle(style);
    dashboard::Restyle();
    battery_history::Restyle();
    settings_window::Restyle();
    small_art::SetOverlayStyle(style);
    game_overlay::Redraw();
    RedrawAll();
    UpdateWidget();
}

void SetStyle(int style) {
    kui::SaveStyle(L"BatteryHubStyle", style);
    ApplyStyle(style);
}

void SetSmallStrip(bool on) {
    g_smallStrip = on;
    SaveBoolSetting(L"SmallTaskbarIcons", on);
    widget::SetSmall(on);
}

void SetWindowsIcons(bool on) {
    g_windowsIcons = on;
    SaveBoolSetting(L"WindowsDeviceIcons", on);
    ApplyStyle(g_style);  // draws the windows and tray icons again
    widget::Redraw();
}

// The menu row of a device: its name, how long is left or its state, and its level.
kmenu::Decor DeviceDecor(const TrayEntry& e) {
    const DeviceStatus& s = e.st;
    kmenu::Decor d;
    d.icon = strip_view::DeviceIcon(s);
    d.device = true;
    d.text = DisplayName(e);
    const auto view = ViewFor(e);
    const bool offline = view.state == battery_state::State::Disconnected;
    d.level = view.percent;
    d.second = SideText(e);
    if (d.second.empty() && !s.via.empty() && s.via != L"demo") d.second = T(s.via);
    if (offline && d.level < 0) d.levelText = L"\u2013";
    else if (d.level < 0) d.levelText = view.charging && !s.levelText.empty() ? T(s.levelText) : L"?";
    else if (view.live && !s.levelText.empty()) d.levelText = T(s.levelText);
    d.st = offline ? gear::St::Off : view.full ? gear::St::Full : view.charging ? gear::St::Charging : d.level < 0 ? gear::St::Unknown
         : view.asleep || !view.live ? gear::St::Asleep
         : !s.PowerPending() && d.level <= device_prefs::WarnLevel(s.key) ? gear::St::Low : gear::St::Ok;
    return d;
}
gear::Cfg DeviceBanner(const kmenu::Decor& d, bool tag) {
    gear::Cfg c;
    c.id = std::string(d.icon) == "bt" ? "device" : d.icon;
    c.st = d.st, c.v = (float)std::max(0, d.level);
    if (tag) c.tag = d.text;
    if (!d.levelText.empty()) c.ownValue = true, c.value = d.levelText;
    return c;
}

// ---- the settings window (settings_window.h): what is on its pages, and what each row does ----------------------

using settings_window::Group;
using settings_window::Option;
using settings_window::Row;
using SettingsButton = settings_window::Push;
using SettingsAction = settings_window::Action;

Row SwitchRow(const std::wstring& label, bool on, SettingsAction run, bool enabled = true, const std::wstring& note = L"") {
    Row r;
    r.kind = Row::Switch, r.label = label, r.on = on, r.run = std::move(run), r.enabled = enabled, r.note = note;
    return r;
}
// A switch for a setting that is only a flag and its registry value; `after` puts it into effect.
Row FlagRow(const std::wstring& label, bool& flag, const wchar_t* value, void (*after)() = nullptr, bool enabled = true, const std::wstring& note = L"") {
    return SwitchRow(label, flag, [&flag, value, after] {
        flag = !flag;
        SaveBoolSetting(value, flag);
        if (after) after();
    }, enabled, note);
}
Row RadioRow(const std::wstring& label, bool on, SettingsAction run, bool enabled = true, const std::wstring& note = L"") {
    Row r = SwitchRow(label, on, std::move(run), enabled, note);
    r.kind = Row::Radio;
    return r;
}
Row PickRow(const std::wstring& label, std::vector<Option> options, bool enabled = true, const std::wstring& note = L"") {
    Row r;
    r.kind = Row::Pick, r.label = label, r.options = std::move(options), r.enabled = enabled, r.note = note;
    return r;
}
Row ButtonRow(const std::wstring& label, std::vector<SettingsButton> buttons, const std::wstring& note = L"") {
    Row r;
    r.label = label, r.buttons = std::move(buttons), r.note = note;
    return r;
}
// A phrase that ends in brackets, "Brand colors (Razer green, ...)", as a label and the small line under it. Every
// translation has the whole phrase.
Row Noted(Row r, const std::wstring& phrase) {
    r.label = phrase;
    const size_t open = phrase.find_last_of(L"(\uFF08");
    if (phrase.empty() || open == std::wstring::npos || !open || (phrase.back() != L')' && phrase.back() != L'\uFF09')) return r;
    r.label = phrase.substr(0, open);
    while (!r.label.empty() && r.label.back() == L' ') r.label.pop_back();
    r.note = phrase.substr(open + 1, phrase.size() - open - 2);
    if (!r.note.empty()) CharUpperBuffW(r.note.data(), 1);
    return r;
}
std::wstring Percent(int v) { return std::to_wstring(v) + L"%"; }
std::wstring Minutes(int v) { return TF(L"{minutes} min", { { L"minutes", std::to_wstring(v) } }); }

void OpenDashboard(const std::wstring& key = L"") {
    dashboard::Show(g_hwnd);
    UpdateDashboard();
    if (!key.empty()) dashboard::SelectDevice(key);
}
void OpenHistory(const std::wstring& key) {
    auto it = g_entries.find(key);
    if (it != g_entries.end()) battery_history::Show(g_hwnd, key, DisplayName(it->second), strip_view::DeviceIcon(it->second.st));
}

// Where the strip sits on the taskbar: one of these at a time.
enum class Spot { Dragged, Tray, FarLeft, BeforeApps, AfterApps };
Spot CurrentSpot() {
    return widget::HasDraggedSpot() ? Spot::Dragged : g_farLeft ? Spot::FarLeft : g_beforeApps ? Spot::BeforeApps : g_afterApps ? Spot::AfterApps : Spot::Tray;
}
void SetSpot(Spot s) {
    if (s == Spot::Dragged) return;  // only dragging it does that
    if (g_farLeft && s != Spot::FarLeft) SetFarLeft(false);
    if (g_beforeApps && s != Spot::BeforeApps) SetBeforeApps(false);
    if (g_afterApps && s != Spot::AfterApps) SetAfterApps(false);
    if (s == Spot::FarLeft) SetFarLeft(true);
    else if (s == Spot::BeforeApps) SetBeforeApps(true);
    else if (s == Spot::AfterApps) SetAfterApps(true);
    else SetTaskbarOffset(LoadTaskbarOffset());
}

void SetStripMode(bool widgetMode, bool myFinder) {
    if (widgetMode && g_myFinder != myFinder) {
        g_myFinder = myFinder;
        SaveBoolSetting(L"MyFinderWidget", g_myFinder);
        widget::SetMyFinder(g_myFinder);
        g_useWidget = false;  // the host changed: Reconcile re-creates the strip and refreshes it
    }
    SetMode(widgetMode);
}

// "Headset settings" of one device: a list per setting HeadsetControl offers for it (nothing is run to list them).
Group HeadsetGroup(const std::wstring& key, const hsc::Info& info) {
    Group g{ T(L"Headset settings"), {}, T(L"Shows the last choice made here.") };
    const device_prefs::Prefs* prefs = device_prefs::Find(key);
    for (const auto& i : headset_settings::Settings()) {
        const int n = headset_settings::ChoiceCount(i, info.caps, (int)info.eqPresets.size());
        if (!n) continue;
        int last = INT_MIN;
        if (prefs)
            if (auto it = prefs->extra.find(i.pref); it != prefs->extra.end()) last = _wtoi(it->second.c_str());
        std::vector<Option> options;
        for (int c = 0; c < n; c++) {
            const int v = headset_settings::ChoiceValue(i, c), slot = (int)i.firstSlot + c;
            options.push_back({ HeadsetChoiceLabel(i.setting, v, info), v == last, [key, info, slot] { ApplyHeadsetSetting(key, info, slot); } });
        }
        g.rows.push_back(PickRow(HeadsetSettingName(i.setting), std::move(options)));
    }
    if (g.rows.empty()) g.rows.push_back(ButtonRow(T(L"HeadsetControl lists no settings for this headset"), {})), g.note.clear();
    return g;
}

std::vector<Group> DeviceGroups(const std::wstring& key) {
    auto found = g_entries.find(key);
    if (found == g_entries.end()) return {};
    const TrayEntry& e = found->second;
    const device_prefs::Prefs* prefs = device_prefs::Find(key);
    const auto change = [key](void (*set)(device_prefs::Prefs&, int), int v) { return [key, set, v] { set(device_prefs::Get(key), v); PrefsChanged(); }; };
    std::vector<Group> out;
    {
        Group g{ g_wantWidget ? T(L"On the taskbar") : T(L"In the tray"), {}, L"" };
        g.rows.push_back(SwitchRow(g_wantWidget ? T(L"Show on the taskbar") : T(L"Show in the tray"), !IsHidden(key), [key] { ToggleHidden(key); }));
        if (g_wantWidget && widget::TaskbarCount() > 1) {
            RECT r{};
            if (HWND w = settings_window::Handle()) GetWindowRect(w, &r);
            const std::wstring monitor = widget::MonitorIdAt({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 });
            if (!monitor.empty())
                g.rows.push_back(SwitchRow(T(L"Show on this monitor's taskbar"), !HiddenOnMonitor(key, monitor), [key, monitor] { ToggleOnMonitor(key, monitor); }));
        }
        const auto shown = OrderedEntries(true);
        const auto pos = std::find(shown.begin(), shown.end(), &e);
        const bool left = pos != shown.end() && pos != shown.begin(), right = pos != shown.end() && pos + 1 != shown.end();
        g.rows.push_back(ButtonRow(T(L"Order"), { { g_wantWidget ? T(L"Move left") : T(L"Move up"), [key] { MoveEntry(key, -1); }, left },
                                                  { g_wantWidget ? T(L"Move right") : T(L"Move down"), [key] { MoveEntry(key, +1); }, right } }));
        out.push_back(std::move(g));
    }
    {
        Group g{ T(L"Name and icon"), {}, L"" };
        Row name;
        name.kind = Row::Name, name.label = T(L"Name"), name.value = DisplayName(e);
        name.buttons.push_back({ T(L"Reset"), [key] { ResetDeviceName(key); }, g_aliases.count(key) != 0 });
        g.rows.push_back(std::move(name));
        g.rows.push_back(ButtonRow(T(L"Icon"), { { T(L"Custom icon..."), [key] { ChooseDeviceIcon(key); } },
                                                 { T(L"Use the built-in icon"), [key] { device_prefs::Get(key).icon.clear(); PrefsChanged(); }, prefs && !prefs->icon.empty() } }));
        const int color = prefs ? prefs->color : -1;
        Row colors;
        colors.kind = Row::Colours, colors.label = T(L"Icon colour");
        const auto paint = [](device_prefs::Prefs& p, int v) { p.color = v; };
        colors.options.push_back({ T(L"Automatic"), color < 0, change(paint, -1) });
        bool preset = color < 0;
        for (size_t c = 0; c < ARRAYSIZE(kIconColors); c++) {
            colors.options.push_back({ T(kIconColorNames[c]), color == kIconColors[c], change(paint, kIconColors[c]), kui::X((std::uint32_t)kIconColors[c]) });
            preset |= color == kIconColors[c];
        }
        colors.options.push_back({ T(L"Custom colour..."), !preset, [key] { ChooseDeviceColor(key); } });
        g.rows.push_back(std::move(colors));
        g.rows.push_back(SwitchRow(T(L"Glowing icon"), prefs && prefs->glow, change([](device_prefs::Prefs& p, int) { p.glow = !p.glow; }, 0)));
        std::vector<Option> warn;
        for (int level : kWarnLevels)
            warn.push_back({ Percent(level), device_prefs::WarnLevel(key) == level, change([](device_prefs::Prefs& p, int v) { p.warn = v == 15 ? 0 : v; }, level) });
        g.rows.push_back(PickRow(T(L"Red at or below"), std::move(warn)));
        out.push_back(std::move(g));
    }
    {
        Group g{ T(L"Battery"), {}, L"" };
        const int now = alerts::OverrideFor(g_alertOverrides, key);
        std::vector<Option> levels;
        const auto level = [&](const std::wstring& label, int v) { levels.push_back({ label, now == v, [key, v] { SetAlertOverride(key, v); } }); };
        level(g_defaultThreshold == alerts::kDisabled ? std::wstring(T(L"Use default (off)"))
                                                       : TF(L"Use default ({percent}%)", { { L"percent", std::to_wstring(g_defaultThreshold) } }), alerts::kUseDefault);
        level(T(L"Disable notifications"), alerts::kDisabled);
        for (int i = 0; i < alerts::kThresholdCount; ++i) level(Percent(alerts::kThresholds[i]), alerts::kThresholds[i]);
        levels[2].gap = true;
        g.rows.push_back(PickRow(T(L"Battery alerts"), std::move(levels)));
        g.rows.push_back(Noted(SwitchRow(L"", prefs && prefs->batteryOnly, [key] { SetBatteryOnly(key, !device_prefs::BatteryOnly(key)); }),
                                   T(L"Battery only (no history, statistics or forecast)")));
        if (device_prefs::IsG435AcbDevice(key))
            g.rows.push_back(SwitchRow(T(L"Read battery during audio"), device_prefs::G435ReadDuringAudio(), [] {
                const bool enabled = !device_prefs::G435ReadDuringAudio();
                if (enabled && !Confirm(L"BatteryHub", T(L"Battery reads may briefly interrupt audio playback and the microphone. "
                                                         L"Enable reads during audio?"), "warn")) return;
                device_prefs::SetG435ReadDuringAudio(enabled);
                PrefsChanged();
            }));
        if (key.rfind(L"ps:", 0) == 0 && e.st.via == L"Bluetooth")
            g.rows.push_back(Noted(SwitchRow(L"", g_psBtFullReports, [] {
                const bool enabled = !g_psBtFullReports;
                if (enabled && !Confirm(L"BatteryHub", T(L"Switches Bluetooth PlayStation controllers to extended reports so BatteryHub "
                                                         L"can read the battery right away. Steam and modern games with DualSense "
                                                         L"support handle this, but older games without Steam, browsers and joy.cpl "
                                                         L"may not see input until you reconnect the controller. Enable extended Bluetooth mode?"), "warn")) return;
                g_psBtFullReports = enabled;
                SetPlayStationBtFullReports(g_psBtFullReports);
                SaveBoolSetting(L"PlayStationBtFullReports", g_psBtFullReports);
                RefreshSoon(0);
            }), T(L"Read battery without Steam / game (extended Bluetooth mode)")));
        g.rows.push_back(ButtonRow(T(L"History"), { { T(L"Battery history..."), [key] { OpenHistory(key); } }, { T(L"View in dashboard..."), [key] { OpenDashboard(key); } } }));
        out.push_back(std::move(g));
    }
    if (g_headsetControls) {
        const std::vector<hsc::Info> list = hsc::Devices();
        if (const hsc::Info* info = HeadsetControlFor(e, list)) out.push_back(HeadsetGroup(key, *info));
    }
    {
        Group g{ T(L"Connection"), {}, L"" };
        Row join = PickRow(T(L"Join with another connection"), {});
        join.value = T(L"Choose a device");
        for (TrayEntry* other : OrderedEntries(false)) {
            if (other == &e || join.options.size() >= 64 || !device_prefs::CanJoin(e.st.kind, other->st.kind)) continue;
            std::wstring label = DisplayName(*other);
            if (!other->st.via.empty()) label += L"  \u00B7  " + std::wstring(T(other->st.via));
            const std::wstring target = other->st.key;
            join.options.push_back({ label, false, [key, target] { JoinDevices(key, target); } });
        }
        if (join.options.empty()) join.enabled = false, join.value = T(L"No other device is listed");
        g.rows.push_back(std::move(join));
        const auto joined = JoinedTo(key);
        if (!joined.empty()) {
            std::wstring names;
            for (const auto& k : joined) names += (names.empty() ? L"" : L", ") + KnownName(k);
            g.rows.push_back(ButtonRow(T(L"Joined connections"), { { T(L"Separate the connections again"), [key] { SeparateDevices(key); } } }, names));
        }
        out.push_back(std::move(g));
    }
    if (e.st.kind == DeviceKind::Gamepad && !e.st.btContainer.empty())
        out.push_back({ T(L"Controller"), { SwitchRow(T(L"Never disconnect this controller when idle"), NoIdleDisconnect(key), [key] { ToggleNoIdleDisconnect(key); }, g_idleMinutes != 0) }, L"" });
    out.push_back({ T(L"Data"), { ButtonRow(L"", { { T(L"Reset measurements..."), [key] { ResetMeasurements(key); } },
                                                  { T(L"Delete device..."), [key] { DeleteDevice(key); }, true, kwin::Look::Danger } }) }, L"" });
    return out;
}

SettingsAction Report(bool bug) {
    if (!bug) return [] { report::Show(g_inst, g_hwnd); };
    return [] {
        std::vector<DeviceStatus> devices;
        for (auto& [k, e] : g_entries) devices.push_back(e.st);
        std::vector<std::wstring> unsupported;
        for (const auto& s : g_unsupported) unsupported.push_back(s.name);
        report::ShowBug(g_inst, g_hwnd, std::move(devices), std::move(unsupported));
    };
}

std::vector<Group> GoneGroups() {
    Group g{ T(L"Not connected"), {}, T(L"Known from earlier. Forgetting one removes its name, settings and history.") };
    for (const auto& key : GoneDevices()) g.rows.push_back(ButtonRow(KnownName(key), { { T(L"Forget..."), [key] { DeleteDevice(key); }, true, kwin::Look::Danger } }));
    return { std::move(g) };
}

std::vector<Group> UnreadGroups() {
    std::vector<Group> out;
    Group g{ T(L"No battery info"), {}, T(L"Found, but BatteryHub cannot read their battery yet. The button copies the device's info and opens the request form.") };
    for (const auto& s : g_unsupported)
        g.rows.push_back(ButtonRow(s.name, { { T(L"Request support..."), [s] {
            CopyText(UnsupportedReport(s));
            // One click, one paste: the issue form opens with the info already in the clipboard.
            ShellExecuteW(nullptr, L"open", L"https://github.com/krisgfx9/Wireless-Device-Battery-Monitor/issues/new?template=device-request.yml",
                          nullptr, nullptr, SW_SHOWNORMAL);
        } } }));
    if (!g.rows.empty()) out.push_back(std::move(g));
    out.push_back({ T(L"What you can do"), { ButtonRow(T(L"A device is missing"), { { T(L"Request support for a device..."), Report(false) } }),
        SwitchRow(T(L"Try to read unknown devices (experimental)"), g_autoDetect, [] {
            g_autoDetect = !g_autoDetect;
            SetAutoDetectEnabled(g_autoDetect);
            SaveBoolSetting(L"AutoDetect", g_autoDetect);
            RefreshSoon(0);
        }) }, L"" });
    return out;
}

settings_window::Content LookPage() {
    settings_window::Content c;
    const bool strip = g_wantWidget;
    Group mode{ T(L"Battery style"), {}, L"" };
    const auto taskbar = [&](const wchar_t* label, widget::Style style) {
        mode.rows.push_back(RadioRow(T(label), strip && g_widgetStyle == style, [style] { SetWidgetStyle(style); SetMode(true); }));
    };
    taskbar(L"Icon", widget::Style::Icon);
    taskbar(L"Icon (compact, percentage)", widget::Style::CompactPercent);
    taskbar(L"Icon (compact, bar)", widget::Style::CompactBar);
    taskbar(L"Ring", widget::Style::Ring);
    const auto tray = [&](const wchar_t* label, bool icons) {
        mode.rows.push_back(RadioRow(T(label), !strip && g_trayDeviceIcons == icons, [icons] {
            g_trayDeviceIcons = icons;
            SaveBoolSetting(L"TrayDeviceIcons", icons);
            for (auto& [k, e] : g_entries) ApplyEntry(e);  // already in the tray: redraw the icons now
            SetMode(false);
        }));
    };
    tray(L"Tray (device icon)", true);
    tray(L"Tray (battery percentage)", false);
    // Offered once MyDockFinder is running, or while it is the chosen place.
    if (g_myFinder || widget::HasMyFinder())
        mode.rows.push_back(SwitchRow(T(L"Show on MyDockFinder (experimental)"), strip && g_myFinder, [] { SetStripMode(true, !(g_wantWidget && g_myFinder)); }, true,
                                      T(L"On the bar of the MyDockFinder app, which gives Windows a Mac-like dock")));
    Row style;
    style.kind = Row::Segments;
    const wchar_t* styles[] = { T(L"Classic"), T(L"Pixel"), T(L"Christmas") };
    for (int i = 0; i < kui::kStyleCount; i++) style.options.push_back({ styles[i], g_style == i, [i] { SetStyle(i); } });
    Row icons;
    icons.kind = Row::Segments, icons.label = T(L"Device icons"), icons.enabled = g_style == kui::kClassic;
    icons.options = { { T(L"New"), !g_windowsIcons, [] { SetWindowsIcons(false); } }, { L"Windows", g_windowsIcons, [] { SetWindowsIcons(true); } } };
    icons.note = T(L"Windows: the symbols from before");
    Row size;
    size.kind = Row::Segments, size.label = T(L"Size on the taskbar"), size.enabled = strip && g_style == kui::kClassic;
    size.options = { { T(L"Normal"), !g_smallStrip, [] { SetSmallStrip(false); } }, { T(L"Small"), g_smallStrip, [] { SetSmallStrip(true); } } };
    size.note = T(L"Small: as in version 1.1.4");
    c.left = { std::move(mode), { T(L"Style"), { style, icons, size }, L"" },
               { T(L"Colours"), { Noted(SwitchRow(L"", g_brandColors, [] { SetBrandColors(!g_brandColors); }), T(L"Brand colors (Razer green, Logitech blue, ...)")),
                                  Noted(SwitchRow(L"", g_widgetBackground, [] { SetWidgetBackground(!g_widgetBackground); }, strip), T(L"Background behind taskbar text (for transparent taskbars)")) }, L"" } };
    c.right = {
        { T(L"On the taskbar"), {
            SwitchRow(T(L"Show percent sign (%)"), g_showPercentSign, [] { SetShowPercentSign(!g_showPercentSign); }, strip),
            SwitchRow(T(L"Show level bar under percentage"), g_showLevelBar, [] { SetShowLevelBar(!g_showLevelBar); }, strip && g_widgetStyle == widget::Style::Icon),
            FlagRow(T(L"Show left and right earbuds separately"), g_splitEarbuds, L"SplitEarbuds", [] { UpdateWidget(); }, strip),
            SwitchRow(T(L"Show connection icons (2.4 GHz, Bluetooth, USB)"), g_connectionIcons, [] { SetConnectionIcons(!g_connectionIcons); }, strip),
            FlagRow(T(L"Animate charging devices"), g_animateCharging, L"AnimateCharging", [] { widget::SetAnimateCharging(g_animateCharging); }, strip),
            FlagRow(T(L"Show estimated time instead of % (when available)"), g_runtimeWidget, L"EstimatedRuntimeInWidget", [] { UpdateWidget(); }, strip),
            SwitchRow(T(L"Switch to the ring style when there is no room"), g_ringWhenCrowded, [] { SetRingWhenCrowded(!g_ringWhenCrowded); }, strip && g_widgetStyle != widget::Style::Ring) }, L"" },
        { T(L"Card"), {
            FlagRow(T(L"Show the last 24 hours in the card"), g_hoverChart, L"HoverCardChart", [] { widget::SetCardChart(g_hoverChart); UpdateWidget(); }, strip && g_recordHistory) },
          T(L"Rest the mouse on a device to see its card") } };
    return c;
}

settings_window::Content PositionPage() {
    settings_window::Content c;
    const bool strip = g_wantWidget;
    const Spot spot = CurrentSpot();
    Group place{ T(L"Place"), {}, T(L"Tip: drag the widget to move it to any taskbar") };
    if (spot == Spot::Dragged) place.rows.push_back(RadioRow(T(L"Where you dragged it"), true, [] {}, strip));
    const std::pair<Spot, const wchar_t*> spots[] = { { Spot::Tray, L"Next to the notification area" }, { Spot::FarLeft, L"At the left end of the taskbar" },
                                                      { Spot::BeforeApps, L"Just before the taskbar apps" }, { Spot::AfterApps, L"Next to the taskbar apps" } };
    for (const auto& [s, label] : spots) place.rows.push_back(RadioRow(T(label), spot == s, [s = s] { SetSpot(s); }, strip));
    Group fine{ T(L"Fine tuning"), {}, L"" };
    {
        const int now = LoadTaskbarOffset();
        std::vector<Option> list;
        bool preset = false;
        for (int px : POSITION_OFFSETS) list.push_back({ std::to_wstring(px) + L" px", px == now, [px] { SetTaskbarOffset(px); } }), preset |= px == now;
        // Any other value (typed in, or set by hand in the registry) shows as the custom entry.
        list.push_back({ preset ? std::wstring(T(L"Custom...")) : TF(L"Custom ({px} px)...", { { L"px", std::to_wstring(now) } }), !preset, [] {
            int px = 0;
            if (PromptTaskbarOffset(DialogOwner(), LoadTaskbarOffset(), px)) SetTaskbarOffset(px);
        } });
        fine.rows.push_back(PickRow(T(L"Distance from the notification area"), std::move(list), strip && spot == Spot::Tray));
    }
    if (!widget::Vertical()) {
        std::vector<Option> list;
        for (int px : HEIGHT_OFFSETS)
            list.push_back({ px < 0 ? TF(L"{px} px up", { { L"px", std::to_wstring(-px) } }) : px > 0 ? TF(L"{px} px down", { { L"px", std::to_wstring(px) } }) : std::wstring(T(L"Centred")),
                             px == g_heightOffset, [px] { SetHeightOffset(px); } });
        fine.rows.push_back(PickRow(T(L"Height on the taskbar"), std::move(list), strip));
    } else {  // left / right taskbar: where the column sits
        using widget::VerticalPlace;
        const std::pair<VerticalPlace, const wchar_t*> places[] = { { VerticalPlace::Auto, L"Automatic (keeps clear of app icons)" }, { VerticalPlace::Top, L"Top of the taskbar" },
            { VerticalPlace::AboveTray, L"Above the notification area" }, { VerticalPlace::Bottom, L"Bottom of the taskbar (moves the taskbar icons up, Windows 11)" } };
        std::vector<Option> list;
        for (const auto& [p, label] : places) list.push_back({ T(label), g_verticalPlace == p, [p = p] { SetWidgetPlace(p); } });
        fine.rows.push_back(PickRow(T(L"Position on a vertical taskbar"), std::move(list), strip));
    }
    c.left = { std::move(place), std::move(fine) };

    // With more than one monitor: which taskbars show the strip (all, main only, or one monitor).
    Group bars{ T(L"Taskbars"), {}, L"" };
    auto monitors = widget::OtherMonitors();
    g_widgetMonitor = widget::MonitorChoice();  // dragging the strip to another monitor's taskbar changes it
    const bool displayFusion = g_displayFusionBars || widget::DisplayFusionRunning();
    if (!monitors.empty() || displayFusion) {
        std::vector<Option> list = { { T(L"All monitors"), g_widgetMonitor == L"all", [] { SetWidgetMonitor(L"all"); } },
                                     { T(L"Main monitor only"), g_widgetMonitor == L"main", [] { SetWidgetMonitor(L"main"); } } };
        std::vector<std::wstring> ids;
        for (const auto& mo : monitors) ids.push_back(mo.id);
        const bool found = g_widgetMonitor == L"all" || g_widgetMonitor == L"main";
        const int chosen = found ? -1 : widget::FindMonitor(ids, g_widgetMonitor);
        for (size_t i = 0; i < monitors.size(); i++) {
            const std::wstring id = monitors[i].id;
            list.push_back({ TF(L"{monitor} only", { { L"monitor", monitors[i].label } }), (int)i == chosen, [id] { SetWidgetMonitor(id); } });
        }
        // The chosen monitor is unplugged: the main taskbar shows the strip meanwhile.
        if (!found && chosen < 0) list.push_back({ T(L"Chosen monitor (not connected, shown on main)"), true, nullptr });
        bars.rows.push_back(PickRow(T(L"Show the widget on"), std::move(list), strip));
        if (displayFusion)
            bars.rows.push_back(FlagRow(T(L"Also on DisplayFusion taskbars"), g_displayFusionBars, L"DisplayFusionTaskbars", [] { widget::SetDisplayFusionTaskbars(g_displayFusionBars); }, strip));
    }
    bars.rows.push_back(SwitchRow(T(L"Make room for other taskbar widgets"), g_makeRoom, [] { SetMakeRoom(!g_makeRoom); }, strip));
    c.right = { std::move(bars), { T(L"Sleeping and missing devices"), {
        SwitchRow(T(L"Hide last known / asleep devices"), g_hideLastKnown, [] { SetHideLastKnown(!g_hideLastKnown); }),
        SwitchRow(T(L"Keep last known battery for mice"), g_keepMouseLastKnown, [] { SetKeepMouseLastKnown(!g_keepMouseLastKnown); }, g_hideLastKnown),
        SwitchRow(T(L"Dim sleeping devices"), g_dimSleeping, [] { SetDimSleeping(!g_dimSleeping); }),
        SwitchRow(T(L"Show disconnected devices"), g_showDisconnectedDevices, [] { SetShowDisconnectedDevices(!g_showDisconnectedDevices); }),
        SwitchRow(T(L"Move to tray when no devices"), g_trayWhenEmpty, [] { SetTrayWhenEmpty(!g_trayWhenEmpty); }, strip) }, L"" } };
    return c;
}

settings_window::Content AlertsPage() {
    settings_window::Content c;
    std::vector<Option> limits = { { T(L"Off"), g_chargeLimit == 0, [] { SetChargeLimit(0); } } };
    for (int l : alerts::kChargeLimits) limits.push_back({ Percent(l), g_chargeLimit == l, [l] { SetChargeLimit(l); } });
    std::vector<Option> levels = { { T(L"Off"), g_defaultThreshold == alerts::kDisabled, [] { SetDefaultThreshold(alerts::kDisabled); } } };
    for (int i = 0; i < alerts::kThresholdCount; ++i) {
        const int l = alerts::kThresholds[i];
        levels.push_back({ Percent(l), g_defaultThreshold == l, [l] { SetDefaultThreshold(l); } });
    }
    c.left = { { T(L"Low battery"), { PickRow(T(L"Default battery alert"), std::move(levels)),
                                      ButtonRow(T(L"Devices with their own level"), { { T(L"Use this level for all devices"), [] { ResetAlertOverrides(); }, !g_alertOverrides.empty() } }),
                                      FlagRow(T(L"Warn again at 10% and 5%"), g_tieredAlerts, L"TieredAlerts"),
                                      FlagRow(T(L"Warn when a battery won't last the day"), g_shortRuntimeAlert, L"ShortRuntimeAlert", nullptr, g_recordHistory) },
                 T(L"Each device can have its own level under Devices.") },
               { T(L"Charging"), { Noted(PickRow(L"", std::move(limits)), T(L"Notify when charged to (saves the battery)")),
                                   FlagRow(T(L"Notify when fully charged"), g_chargedAlert, L"ChargedAlert") }, L"" } };
    c.right = { { T(L"History"), { FlagRow(T(L"Record battery history"), g_recordHistory, L"RecordBatteryHistory", [] { UpdateWidget(); }),
                                    ButtonRow(T(L"Recorded readings"), { { T(L"Clear all battery history"), [] { ClearAllHistory(); }, !battery_history::GetStore().samples.empty(), kwin::Look::Danger } }) }, L"" },
                { T(L"In tooltips"), { SwitchRow(T(L"Show time to empty in the menu and tooltips"), g_trackEmpty, [] { SetTrackEmpty(!g_trackEmpty); }, g_recordHistory),  // needs the recorded history
                                       SwitchRow(T(L"Time since charge"), g_trackSince, [] { SetTrackSince(!g_trackSince); }),
                                       SwitchRow(T(L"Awake time (rough)"), g_trackAwake, [] { SetTrackAwake(!g_trackAwake); }) }, L"" } };
    return c;
}

settings_window::Content OverlayPage() {
    using namespace game_overlay;
    settings_window::Content c;
    const Settings& s = Current();
    const bool on = s.on, placed = Placed();
    const auto run = [](UINT cmd) { return [cmd] { Run(cmd); }; };
    Row size;
    size.kind = Row::Segments, size.label = T(L"Size"), size.enabled = on;
    const wchar_t* sizes[] = { T(L"Small"), T(L"Normal"), T(L"Large") };
    for (int i = 0; i < 3; i++) size.options.push_back({ sizes[i], s.size == i, run(M_SIZE_FIRST + i) });
    std::vector<Option> clear, colors = { { T(L"Automatic (green while charging, red when low)"), IconColor() == overlay_model::kAutoColor, run(M_COLOR_AUTO) } };
    for (int i = 0; i < overlay_model::kTransparencyCount; i++) {
        const int v = overlay_model::kTransparencies[i];
        std::wstring label = Percent(v);
        if (v == 0) label += std::wstring(L" (") + T(L"solid") + L")";
        else if (v == 100) label += std::wstring(L" (") + T(L"no background, outline only") + L")";
        clear.push_back({ label, overlay_model::Transparency(s.opacity) == v, run(M_OPACITY_FIRST + i) });
    }
    const wchar_t* names[] = { T(L"White"), T(L"Red"), T(L"Orange"), T(L"Yellow"), T(L"Green"), T(L"Blue"), T(L"Teal"), T(L"Purple"), T(L"Pink") };
    static_assert(ARRAYSIZE(names) == overlay_model::kIconColorCount, "one name per kIconColors entry");
    bool preset = colors[0].on;
    for (int i = 0; i < overlay_model::kIconColorCount; i++) {
        const bool now = IconColor() == overlay_model::kIconColors[i];
        colors.push_back({ names[i], now, run(M_COLOR_FIRST + i), kui::X(overlay_model::kIconColors[i]), nullptr, !i }), preset |= now;
    }
    colors.push_back({ T(L"Custom colour..."), !preset, run(M_COLOR_CUSTOM), 0, nullptr, true });
    Row color = PickRow(T(L"Icon colour"), std::move(colors), on);
    if (color.options[0].on) color.value = T(L"Automatic");
    c.left = { { T(L"Overlay"), { SwitchRow(T(L"Show over games"), on, run(M_ON)), ButtonRow(T(L"Try it"), { { T(L"Preview for a few seconds"), run(M_PREVIEW) } }) }, L"" },
               { T(L"Where"), { RadioRow(T(L"Top left corner"), !placed && s.corner == Corner::TopLeft, run(M_TOP_LEFT), on),
                                RadioRow(T(L"Top right corner"), !placed && s.corner == Corner::TopRight, run(M_TOP_RIGHT), on),
                                RadioRow(placed ? T(L"Moved by you (click to move again)") : T(L"Move it anywhere (drag it)..."), placed, run(M_MOVE)) }, L"" },
               { T(L"When"), { RadioRow(T(L"Only over full-screen games"), s.when == When::Fullscreen, run(M_FULLSCREEN), on),
                               RadioRow(T(L"Always on top"), s.when == When::Always, run(M_ALWAYS), on) }, L"" } };
    Row devices = PickRow(T(L"Devices"), {});
    devices.many = true;
    int in = 0;
    for (auto* e : OrderedEntries(true)) {
        const std::wstring key = e->st.key;
        const bool shows = !OverlayHides(key);
        in += shows;
        devices.options.push_back({ DisplayName(*e), shows, [key] {
            auto it = std::find(g_ovHidden.begin(), g_ovHidden.end(), key);
            if (it == g_ovHidden.end()) g_ovHidden.push_back(key);
            else g_ovHidden.erase(it);
            SaveOverlayHidden();
            UpdateOverlay();
        } });
    }
    const std::wstring all = std::to_wstring(devices.options.size());
    devices.enabled = !devices.options.empty();
    devices.value = TF(L"{count} of {all}", { { L"count", std::to_wstring(in) }, { L"all", all } });
    c.right = { { T(L"Look"), { size, PickRow(T(L"Background transparency"), std::move(clear), on), color,
                                SwitchRow(T(L"Hide from screenshots and streams"), s.hideFromCapture, run(M_HIDE_CAPTURE), on) }, L"" },
                { T(L"What it shows"), { FlagRow(T(L"Device names"), g_ovNames, L"BatteryHubOverlayNames", UpdateOverlay),
                                         FlagRow(T(L"Only devices with a low battery"), g_ovLowOnly, L"BatteryHubOverlayLowOnly", UpdateOverlay), devices }, L"" } };
    return c;
}

// Now Playing's own position menu, as rows (its commands stay in now_playing.cpp).
void AddNowPlayingRows(Group& g) {
    HMENU parent = CreatePopupMenu();
    now_playing::AddMenu(parent, ID_NOW_PLAYING_FIRST);
    HMENU sub = GetSubMenu(parent, 0);
    std::vector<Option> spots, bars;
    Row lock, reset;
    for (int i = 0, n = GetMenuItemCount(sub); i < n; i++) {
        wchar_t text[256] = {};
        MENUITEMINFOW mii{ sizeof(mii) };
        mii.fMask = MIIM_ID | MIIM_STATE | MIIM_FTYPE | MIIM_STRING;
        mii.dwTypeData = text, mii.cch = ARRAYSIZE(text);
        if (!GetMenuItemInfoW(sub, i, TRUE, &mii) || (mii.fType & MFT_SEPARATOR)) continue;
        const UINT id = mii.wID, cmd = id - ID_NOW_PLAYING_FIRST;
        const bool on = mii.fState & MFS_CHECKED, enabled = !(mii.fState & MFS_DISABLED);
        const auto run = [id] { now_playing::Command(id); };
        if (cmd < now_playing::kCmdBars) spots.push_back({ text, on, run });
        else if (cmd < now_playing::kCmdLock) bars.push_back({ text, on, run });
        else if (cmd == now_playing::kCmdLock) lock = SwitchRow(text, on, run, enabled);
        else reset = ButtonRow(T(L"Moved by you"), { { text, run, enabled } });
    }
    DestroyMenu(parent);
    const bool on = now_playing::Enabled();
    g.rows.push_back(PickRow(T(L"Now Playing position"), std::move(spots), on));
    if (!bars.empty()) g.rows.push_back(PickRow(T(L"Taskbars"), std::move(bars), on));
    g.rows.push_back(std::move(lock));
    g.rows.push_back(std::move(reset));
}

settings_window::Content SoundPage() {
    settings_window::Content c;
    const auto mute = [](const wchar_t* label, hotkeys::Action a) {
        const int i = FirstBinding(a);
        Row r = SwitchRow(T(label), i >= 0 && g_bindings[(size_t)i].enabled, [a] { ToggleMuteShortcut(a); });
        r.keys = ShortcutKeys(a);
        return r;
    };
    c.left = { { T(L"Mute with a shortcut"), { mute(L"Microphone", hotkeys::Action::MicMute), mute(L"Headset sound", hotkeys::Action::Deafen) }, L"" },
               { T(L"Microphone state"), { SwitchRow(T(L"Show the microphone state next to the devices"), g_micInStrip, [] { SetMicInStrip(!g_micInStrip); }, g_wantWidget),
                                           SwitchRow(T(L"Show the microphone state in the tray"), g_micIcon, [] { SetMicIcon(!g_micIcon); }) }, L"" } };
    if (const int sw = FirstBinding(hotkeys::Action::SwitchOutput); sw >= 0) {
        const std::wstring now = audio_mute::DeviceName(audio_mute::DefaultId(audio_mute::Flow::Render));
        Row r = ButtonRow(now.empty() ? std::wstring(T(L"Switch output device")) : now, { { T(L"Switch"), [] {
            if (int i = FirstBinding(hotkeys::Action::SwitchOutput); i >= 0) SwitchDevice(g_bindings[(size_t)i]);
        } } });
        r.keys = hotkeys::ComboText(g_bindings[(size_t)sw].combo);
        c.left.push_back({ T(L"Output"), { r }, L"" });
    }
    Group playing{ T(L"Now Playing"), { SwitchRow(T(L"Show what is playing on the taskbar"), now_playing::Enabled(), [] {
        if (now_playing::Enabled()) now_playing::Disable();
        else now_playing::Enable(g_inst, g_lightTaskbar, true);
        SaveBoolSetting(L"NowPlayingPanel", now_playing::Enabled());
    }) }, L"" };
    AddNowPlayingRows(playing);
    c.right = { std::move(playing),
                { T(L"Volume mixer"), { ButtonRow(T(L"Volume of each app"), { { T(L"App volumes..."), [] { volume_popup::ToggleMixer(g_inst); } } }),
                                        SwitchRow(T(L"Show a volume mixer icon in the tray"), g_mixerIcon, [] { SetMixerIcon(!g_mixerIcon); }) }, L"" },
                { T(L"Shortcuts"), { ButtonRow(T(L"All shortcuts"), { { T(L"Keyboard shortcuts..."), [] { OpenShortcuts(); } } }) }, L"" },
                { T(L"Headset"), { FlagRow(T(L"Headset controls (HeadsetControl)"), g_headsetControls, L"HeadsetControls", nullptr, true,
                                           T(L"Lights, sidetone and more, in the menu of a headset")) }, L"" } };
    return c;
}

settings_window::Content GeneralPage() {
    static bool idleAware;
    idleAware = g_idleAwarePolling;
    settings_window::Content c;
    std::vector<Option> poll, idle = { { T(L"Off"), !g_idleMinutes, [] { SetIdleMinutes(0); } } };
    for (DWORD s : POLL_SECONDS)
        poll.push_back({ s < 60 ? TF(L"{seconds} s", { { L"seconds", std::to_wstring(s) } }) : Minutes((int)(s / 60)), s * 1000 == g_pollIntervalMs, [s] { SetPollSeconds(s); } });
    for (int m : controller_idle::kIntervals)
        idle.push_back({ TF(L"After {minutes} minutes without input", { { L"minutes", std::to_wstring(m) } }), m == g_idleMinutes, [m] { SetIdleMinutes(m); } });
    Row start = SwitchRow(T(L"Start with Windows"), AutostartEnabled(), [] { SetAutostart(!AutostartEnabled()); });
    if (packaged::IsPackaged()) start = ButtonRow(T(L"Start with Windows"), { { T(L"Windows settings..."), [] { SetAutostart(true); } } });
    Row off = PickRow(T(L"Disconnect when idle"), std::move(idle));
    if (g_idleMinutes) off.value = Minutes(g_idleMinutes);
    c.left = { { L"BatteryHub", { PickRow(T(L"Check battery every"), std::move(poll)),
                                Noted(FlagRow(L"", idleAware, L"IdleAwarePolling", [] {
                                    g_idleAwarePolling = idleAware;
                                    UpdateEventSources();
                                    SetEvent(g_refreshEvt);  // let the worker pick up the new mode now
                                }), T(L"Pause while the PC is idle (lets the screen turn off)")), start }, L"" },
               { T(L"Bluetooth controllers"), { off }, T(L"They stay paired: press the home button to reconnect") } };
    // Automatic, every built-in or user-added language (in its own name), and a way to add one.
    i18n::Init();  // picks up language files added since the last time
    const std::wstring choice = i18n::Choice();
    std::vector<Option> languages = { { T(L"Automatic (Windows language)"), choice.empty(), [] { SetLanguage(L""); } } };
    for (const auto& l : i18n::Available())
        languages.push_back({ l.name, !choice.empty() && !_wcsicmp(l.code.c_str(), choice.c_str()), [code = l.code] { SetLanguage(code); }, 0, LanguageFlag(l.code), languages.size() == 1 });
    Row language = PickRow(T(L"Language"), std::move(languages));
    if (choice.empty()) language.value = T(L"Automatic");
    c.right = { { T(L"Language"), { std::move(language), ButtonRow(T(L"Missing yours?"), { { T(L"Add your own language..."), [] { i18n::OpenUserFolder(); } } }) }, L"" } };
    if (xmas_tree::InSeason())
        c.right.push_back({ T(L"Until 10 January"), { SwitchRow(T(L"Christmas tree"), xmas_tree::Showing(), [] { xmas_tree::Command(xmas_tree::kMenuId); }),
                                                    SwitchRow(T(L"String lights"), xmas_lights::Showing(), [] { xmas_tree::Command(xmas_tree::kLightsMenuId); }) }, L"" });
    if (greeting::Today()) c.right.push_back({ T(L"Merry Krismas"), { ButtonRow(T(L"Krismas greeting"), { { T(L"Play"), [] { greeting::Play(); } } }) }, L"" });
    return c;
}

void OpenSupportPage() { ShellExecuteW(nullptr, L"open", L"https://github.com/sponsors/krisgfx9", nullptr, nullptr, SW_SHOWNORMAL); }

settings_window::Content HelpPage() {
    settings_window::Content c;
    if (!packaged::IsPackaged())  // the Microsoft Store updates the packaged app
        c.left = { { T(L"Updates"), {
            ButtonRow(std::wstring(L"BatteryHub ") + appversion::wide, { { updates::MenuLabel(), [] { updates::Activate(g_hwnd); }, !updates::Busy(), updates::Found() ? kwin::Look::Primary : kwin::Look::Plain } }),
            SwitchRow(T(L"Automatically check for updates"), updates::AutomaticEnabled(), [] { updates::ToggleAutomatic(); }, updates::Supported()),
            // Every release, older ones included; each has its setup and checksum to download.
            ButtonRow(T(L"Older or newer version"), { { T(L"Install another version..."), [] { ShellExecuteW(nullptr, L"open", kReleasesPage, nullptr, nullptr, SW_SHOWNORMAL); } } }) }, L"" } };
    Group help{ T(L"Help"), { ButtonRow(T(L"A device is missing"), { { T(L"Request support for a device..."), Report(false) } }),
                              ButtonRow(T(L"Something is wrong"), { { T(L"Report a bug..."), Report(true) } }),
                              ButtonRow(T(L"BatteryHub is free"), { { T(L"Support the project..."), [] { OpenSupportPage(); } } }) }, L"" };
    (c.left.empty() ? c.left : c.right).push_back(std::move(help));
    return c;
}

settings_window::Content SettingsContent(int page, const std::wstring& view) {
    switch (page) {
        case settings_window::kDevices: return { view == settings_window::kGone ? GoneGroups() : view == settings_window::kUnread ? UnreadGroups() : DeviceGroups(view), {} };
        case settings_window::kLook: return LookPage();
        case settings_window::kPosition: return PositionPage();
        case settings_window::kAlerts: return AlertsPage();
        case settings_window::kOverlay: return OverlayPage();
        case settings_window::kSound: return SoundPage();
        case settings_window::kGeneral: return GeneralPage();
        default: return HelpPage();
    }
}

std::vector<settings_window::Device> SettingsDevices() {
    std::vector<settings_window::Device> out;
    for (TrayEntry* e : OrderedEntries(false)) {
        const kmenu::Decor d = DeviceDecor(*e);
        settings_window::Device v;
        v.key = e->st.key, v.name = d.text, v.icon = d.icon;
        v.level = !d.levelText.empty() ? d.levelText : Percent(d.level);
        if (!e->st.via.empty() && e->st.via != L"demo") v.about = T(e->st.via);
        if (const std::wstring state = SideText(*e); !state.empty()) v.about += (v.about.empty() ? L"" : L"  \u00B7  ") + state;
        v.low = d.st == gear::St::Low, v.charging = d.st == gear::St::Charging;
        v.faint = d.st == gear::St::Asleep || d.st == gear::St::Off || d.st == gear::St::Unknown;
        out.push_back(std::move(v));
    }
    return out;
}

void InitSettingsWindow() {
    settings_window::SetSource({ SettingsDevices, SettingsContent, [] { return std::make_pair((int)GoneDevices().size(), (int)g_unsupported.size()); },
                                 SetDeviceName, [] { SetEvent(g_refreshEvt); } });
}

// ---- the menu ---------------------------------------------------------------------------------------------------

// The devices, and what is used often; everything else is in the settings window.
void ShowMenu() {
    if (kmenu::Open()) { kmenu::Close(); return; }
    ApplyMenuTheme(g_lightTaskbar);
    MenuIcons icons(g_lightTaskbar);  // freed after the menu closes
    HMENU m = CreatePopupMenu();
    kmenu::Menu look;
    look.menu = m, look.style = g_style, look.dark = !g_lightTaskbar, look.rtl = i18n::Rtl();
    const auto deco = [&look](UINT_PTR item, const char* icon) -> kmenu::Decor& { look.decor[item].icon = icon; return look.decor[item]; };
    {
        gear::Cfg town;
        town.scene = gear::Scene::Town, town.x0 = 4, town.townX = 62;
        look.banner[m] = town;
    }
    std::vector<std::wstring> keys;  // device index -> device key; menu id ID_DEVICE_FIRST + index * DEV_STRIDE + command
    // "Headset settings": HeadsetControl's last battery poll, nothing is run to build the menu.
    const std::vector<hsc::Info> hscDevices = g_headsetControls ? hsc::Devices() : std::vector<hsc::Info>{};
    std::vector<const hsc::Info*> hscFor;  // device index -> its HeadsetControl headset (or null)
    // Opened on a taskbar while there are several: devices can be left out of that monitor's widget.
    POINT menuPt{};
    GetCursorPos(&menuPt);
    const std::wstring menuMonitor = widget::TaskbarCount() > 1 ? widget::MonitorIdAt(menuPt) : std::wstring();
    const std::vector<TrayEntry*> all = OrderedEntries(false);
    if (all.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, T(L"No devices with battery info found"));
    const auto add = [&](HMENU to, TrayEntry* e) {
        const std::wstring& k = e->st.key;
        const UINT base = ID_DEVICE_FIRST + (UINT)keys.size() * DEV_STRIDE;
        HMENU sub = CreatePopupMenu();
        const kmenu::Decor row = DeviceDecor(*e);
        look.decor[(UINT_PTR)sub] = row;
        look.decor[(UINT_PTR)sub].dim = IsHidden(k);
        look.banner[sub] = DeviceBanner(row, true);
        if (!e->st.via.empty()) {  // the connection, moved off the device line (PR #3292)
            AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, TF(L"Connection: {connection}", { { L"connection", T(e->st.via) } }).c_str());
            AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(sub, MF_STRING | (IsHidden(k) ? 0 : MF_CHECKED), base + DEV_TOGGLE, g_wantWidget ? T(L"Show on the taskbar") : T(L"Show in the tray"));
        if (g_wantWidget && !menuMonitor.empty())
            AppendMenuW(sub, MF_STRING | (HiddenOnMonitor(k, menuMonitor) ? 0 : MF_CHECKED), base + DEV_MONITOR, T(L"Show on this monitor's taskbar"));
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING, base + DEV_HISTORY, T(L"Battery history..."));
        icons.SetLast(sub, 0xE81C);  // History
        deco(base + DEV_HISTORY, "refresh");
        AppendMenuW(sub, MF_STRING, base + DEV_DASHBOARD, T(L"View in dashboard..."));
        deco(base + DEV_DASHBOARD, "chart");
        hscFor.push_back(keys.size() < HSC_MAX_DEVICES ? HeadsetControlFor(*e, hscDevices) : nullptr);
        if (hscFor.back()) deco((UINT_PTR)AppendHeadsetSettings(sub, k, *hscFor.back(), ID_HSC_FIRST + (UINT)keys.size() * headset_settings::kSlotCount), "headset");
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING, base + DEV_SETTINGS, T(L"Device settings..."));
        icons.SetLast(sub, 0xE713);  // Settings
        deco(base + DEV_SETTINGS, "sliders");
        // The tick is for the Windows menu a screen reader gets; the redesigned one draws a hidden device fainter.
        AppendMenuW(to, MF_POPUP | (IsHidden(k) ? 0 : MF_CHECKED), (UINT_PTR)sub, (DisplayName(*e) + L"  \u00B7  " + StatusText(*e)).c_str());
        icons.SetLast(to, widget::DeviceGlyph(e->st.kind, e->st.via == L"Bluetooth"));
        keys.push_back(k);
    };
    {
        std::vector<menu_devices::Item> items;
        for (TrayEntry* e : all) items.push_back({ DeviceDecor(*e).st == gear::St::Low && !IsHidden(e->st.key), !IsHidden(e->st.key) });
        const std::vector<size_t> first = menu_devices::Pick(items);
        for (size_t i : first) add(m, all[i]);
        if (first.size() < all.size()) {
            HMENU more = CreatePopupMenu();
            for (size_t i = 0; i < all.size(); ++i)
                if (std::find(first.begin(), first.end(), i) == first.end()) add(more, all[i]);
            AppendMenuW(m, MF_POPUP, (UINT_PTR)more, TF(L"{count} more devices", { { L"count", std::to_wstring(all.size() - first.size()) } }).c_str());
            deco((UINT_PTR)more, "dots");
        }
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    if (updates::Found() && !packaged::IsPackaged()) {
        AppendMenuW(m, MF_STRING | (updates::Busy() ? MF_GRAYED : 0), ID_UPDATE, updates::MenuLabel().c_str());
        deco(ID_UPDATE, "up").hot = true;
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING, ID_DASHBOARD, T(L"Device dashboard..."));
    AppendMenuW(m, MF_STRING, ID_REFRESH, T(L"Refresh now"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_DEVICE_HELP, T(L"Request support for a device..."));
    AppendMenuW(m, MF_STRING, ID_SUPPORT, T(L"Support the project..."));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_SETTINGS, T(L"Settings..."));
    AppendMenuW(m, MF_STRING, ID_EXIT, T(L"Exit"));
    icons.Set(m, ID_REFRESH, false, 0xE72C);   // Refresh
    icons.Set(m, ID_DEVICE_HELP, false, 0xE897);  // Help
    icons.Set(m, ID_SUPPORT, false, 0xEB51);   // Heart
    icons.Set(m, ID_SETTINGS, false, 0xE713);  // Settings
    icons.Set(m, ID_UPDATE, false, 0xE777);    // UpdateRestore
    icons.Set(m, ID_EXIT, false, 0xE711);      // Cancel
    deco(ID_DASHBOARD, "chart");
    deco(ID_REFRESH, "refresh");
    deco(ID_DEVICE_HELP, "help");
    deco(ID_SUPPORT, "heart");
    deco(ID_SETTINGS, "sliders");
    deco(ID_EXIT, "x");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    // Opened from the taskbar, the menu must not overlap it: Windows only keeps a menu inside the monitor,
    // so its last items (Exit) ended up under the taskbar. Excluding the taskbar's rectangle makes Windows
    // open the menu above it (below / beside it for a top or side taskbar).
    TPMPARAMS tpm{ sizeof(tpm) };
    HWND under = GetAncestor(WindowFromPoint(pt), GA_ROOT);
    wchar_t cls[32] = {};
    if (under) GetClassNameW(under, cls, ARRAYSIZE(cls));
    bool fromTaskbar = !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
    if (fromTaskbar) GetWindowRect(under, &tpm.rcExclude);
    bool sideBar = fromTaskbar && tpm.rcExclude.bottom - tpm.rcExclude.top > tpm.rcExclude.right - tpm.rcExclude.left;
#ifdef KRISPY_SHOTS
    if (g_menuShots) { kmenu::Render(look, g_menuShotScale, g_menuShots); DestroyMenu(m); return; }
#endif
    const UINT cmd = kmenu::Show(look, g_hwnd, pt, fromTaskbar ? &tpm.rcExclude : nullptr, sideBar);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    memory_trim::Soon();
    switch (cmd) {
        case 0: return;
        case ID_REFRESH: SetEvent(g_refreshEvt); return;
        case ID_DASHBOARD: OpenDashboard(); return;
        case ID_DEVICE_HELP: settings_window::Show(settings_window::kHelp); return;
        case ID_SUPPORT: OpenSupportPage(); return;
        case ID_SETTINGS: settings_window::Show(); return;
        case ID_UPDATE: updates::Activate(g_hwnd); return;
        case ID_EXIT: DestroyWindow(g_hwnd); return;
    }
    if (cmd >= ID_HSC_FIRST && cmd < ID_HSC_FIRST + HSC_MAX_DEVICES * headset_settings::kSlotCount) {
        const size_t index = (cmd - ID_HSC_FIRST) / headset_settings::kSlotCount;
        if (index < hscFor.size() && hscFor[index])
            ApplyHeadsetSetting(keys[index], *hscFor[index], (int)((cmd - ID_HSC_FIRST) % headset_settings::kSlotCount));
    } else if (cmd >= ID_DEVICE_FIRST && cmd < ID_DEVICE_FIRST + keys.size() * DEV_STRIDE) {
        const std::wstring key = keys[(cmd - ID_DEVICE_FIRST) / DEV_STRIDE];
        switch ((cmd - ID_DEVICE_FIRST) % DEV_STRIDE) {
            case DEV_TOGGLE: ToggleHidden(key); break;
            case DEV_MONITOR: ToggleOnMonitor(key, menuMonitor); break;
            case DEV_HISTORY: OpenHistory(key); break;
            case DEV_DASHBOARD: OpenDashboard(key); break;
            case DEV_SETTINGS: settings_window::Show(settings_window::kDevices, key); break;
        }
    }
    settings_window::Refresh();
}

// ---- worker thread ----------------------------------------------------------------------------

// `--demo`: one sample device of every brand instead of real ones, for screenshots and for checking the
// brand colors without owning the hardware. Keys, vendor ids and names are mixed on purpose, so every way
// of recognising a brand gets used.
std::vector<DeviceStatus> DemoDevices() {
    auto make = [](const wchar_t* key, const wchar_t* name, DeviceKind kind, int pct, unsigned short vid, bool charging) {
        DeviceStatus s;
        s.key = key;
        s.name = name;
        s.kind = kind;
        s.percent = pct;
        s.vid = vid;
        s.charging = charging;
        s.via = L"demo";
        return s;
    };
    std::vector<DeviceStatus> devices = {
        make(L"razer:demo", L"Razer DeathAdder V3 Pro", DeviceKind::Mouse, 78, 0x1532, false),
        make(L"demo:logi", L"Logitech G PRO X 2 LIGHTSPEED", DeviceKind::Headset, 64, 0x046D, false),
        make(L"steelseries:demo", L"SteelSeries Arctis Nova 7", DeviceKind::Headset, 55, 0, false),
        make(L"hsc:1b1c:0a6b", L"Corsair HS80 RGB Wireless", DeviceKind::Headset, 81, 0x1B1C, false),
        make(L"hyperx:demo", L"HyperX Cloud III Wireless", DeviceKind::Headset, 47, 0, false),
        make(L"rog:demo", L"ROG Harpe Ace", DeviceKind::Mouse, 90, 0, false),
        make(L"zowie:demo", L"ZOWIE EC2-CW", DeviceKind::Mouse, 66, 0x04A5, false),
        make(L"bt:demo-ps", L"Wireless Controller", DeviceKind::Gamepad, 38, 0x054C, false),
        make(L"xbox:demo", L"Xbox Wireless Controller", DeviceKind::Gamepad, 72, 0x045E, false),
        make(L"bt:demo-buds", L"Galaxy Buds3 Pro", DeviceKind::Headset, 59, 0, false),
        make(L"airpods:demo", L"AirPods Pro", DeviceKind::Headset, 85, 0, false),
        make(L"jabra:demo", L"Jabra Evolve2 65", DeviceKind::Headset, 23, 0x0B0E, false),
        make(L"jbl:demo", L"JBL Quantum 910", DeviceKind::Headset, 70, 0x0ECB, false),
        make(L"coolermaster:demo", L"Cooler Master MM712", DeviceKind::Mouse, 12, 0x2516, false),
        make(L"steam:demo", L"Steam Controller", DeviceKind::Gamepad, 50, 0x28DE, true),
        make(L"bt:demo-plain", L"Bluetooth Headphones", DeviceKind::Headset, 100, 0, true),  // charging at 100%: fully charged
    };
    for (auto& d : devices)
        if (d.key == L"airpods:demo") {  // earbuds with both sides and the case: shown as an L and an R item
            d.detail = L"L 85%, R 92%, case 60%";
            d.batteries = { { L"Left", 85, false, false }, { L"Right", 92, false, false }, { L"Case", 60, true, false } };
        }
    DeviceStatus offline = make(L"demo:offline-receiver", L"Offline wireless headset", DeviceKind::Headset, -1, 0, false);
    offline.via = L"2.4 GHz receiver";
    offline.connected = false;
    devices.push_back(offline);  // hidden by default, shown when the opt-in setting is enabled
    return devices;
}

// A closer check of the next polls (see refresh_policy.h), handed to the worker for its next poll.
SRWLOCK g_monitorLock = SRWLOCK_INIT;
refresh_policy::Mode g_monitorRequest = refresh_policy::Mode::Idle;
std::set<std::wstring> g_monitorKeys;
std::set<std::wstring> g_awakeBeforeSleep;
DWORD g_displayState = 1;  // GUID_CONSOLE_DISPLAY_STATE: 0 off, 1 on, 2 dimmed

// Bluetooth connections (GUID_BLUETOOTH_HCI_EVENT) are reported only to windows that registered a
// handle to the radio.
struct BluetoothRadioWatch {
    HANDLE radio = nullptr;
    HDEVNOTIFY notify = nullptr;
};
std::vector<BluetoothRadioWatch> g_btRadioWatches;

void ClearBluetoothRadioWatches() {
    for (auto& w : g_btRadioWatches) {
        if (w.notify) UnregisterDeviceNotification(w.notify);
        if (w.radio) CloseHandle(w.radio);
    }
    g_btRadioWatches.clear();
}

void DropBluetoothRadioWatch(HANDLE radio) {
    for (auto it = g_btRadioWatches.begin(); it != g_btRadioWatches.end(); ++it) {
        if (it->radio != radio) continue;
        if (it->notify) UnregisterDeviceNotification(it->notify);
        if (it->radio) CloseHandle(it->radio);
        g_btRadioWatches.erase(it);
        return;
    }
}

void RefreshBluetoothRadioWatches() {
    ClearBluetoothRadioWatches();
    if (!g_hwnd) return;
    BLUETOOTH_FIND_RADIO_PARAMS params{ sizeof(params) };
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
    if (!find) return;
    do {
        DEV_BROADCAST_HANDLE filter{ sizeof(filter) };
        filter.dbch_devicetype = DBT_DEVTYP_HANDLE;
        filter.dbch_handle = radio;
        HDEVNOTIFY notify = RegisterDeviceNotificationW(g_hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        if (notify) {
            g_btRadioWatches.push_back({ radio, notify });
        } else {
            CloseHandle(radio);
        }
        radio = nullptr;
    } while (BluetoothFindNextRadio(find, &radio));
    BluetoothFindRadioClose(find);
}

std::set<std::wstring> AwakeDevices() {
    std::set<std::wstring> keys;
    for (const auto& [k, e] : g_entries)
        if (e.st.connected && !e.st.asleep && (!e.st.rawReportPolicy || e.st.percent >= 0)) keys.insert(k);
    return keys;
}

std::set<std::wstring> DevicesWithLevel() {
    std::set<std::wstring> keys;
    for (const auto& [k, e] : g_entries)
        if (e.st.connected && e.st.percent >= 0) keys.insert(k);
    return keys;
}

void RequestMonitor(refresh_policy::Mode mode, std::set<std::wstring> keys) {
    AcquireSRWLockExclusive(&g_monitorLock);
    if (mode != refresh_policy::Mode::Arrival || g_monitorRequest != refresh_policy::Mode::Resume) {
        g_monitorRequest = mode;
        g_monitorKeys = std::move(keys);
    }
    ReleaseSRWLockExclusive(&g_monitorLock);
}

// A receiver busy with input reports can miss a single status query. One quick re-read is much cheaper
// than dimming the readout for a whole interval, so a poll with a device missing or without a level is
// repeated once and both results are merged, the fresher reading winning (PR #303).
DevicePollSnapshot PollWithRetry() {
    DevicePollSnapshot first = PollDevicesSnapshot();
    bool incomplete = first.devices.empty();
    // Bound drivers classify failures themselves and have their own bounded retry policy.
    for (const auto& s : first.devices)
        if (!s.rawReportPolicy && !s.retryAfterMs && s.connected && !s.asleep && s.percent < 0 &&
            s.levelText.empty() && !device_prefs::IsG435AcbDevice(s.key)) incomplete = true;
    long known = g_lastCount.load();
    if (known > 0 && (long)first.devices.size() < known) incomplete = true;
    if (!incomplete || (first.devices.empty() && known == 0)) {
        g_lastCount = (long)first.devices.size();
        return first;
    }
    if (WaitForSingleObject(g_stopEvt, 250) == WAIT_OBJECT_0) return first;
    DevicePollSnapshot second = PollDevicesSnapshot();
    battery_state::MergeRetry(second, first);
    g_lastCount = (long)second.devices.size();
    return second;
}

// --trace: one line per poll, so "the readout blinks" reports can be checked against what the
// receivers actually answered.
void TracePoll(const std::vector<DeviceStatus>& v) {
    if (!g_trace) return;
    wchar_t path[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, path)) return;
    wcscat_s(path, L"wirelessbattery-trace.log");
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"a, ccs=UTF-8") != 0 || !f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fwprintf(f, L"%02d:%02d:%02d.%03d  poll: %zu device(s)", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, v.size());
    for (const auto& s : v) fwprintf(f, L"  [%ls %d%%%ls]", s.key.c_str(), s.percent, s.asleep ? L" asleep" : L"");
    fwprintf(f, L"\n");
    fclose(f);
}

// Skip HID polling while idle: HID reads reset the display idle timer. Entering and leaving idle
// are checked in 1 s slices. Off by default; menu "Check battery every" > "Pause while the PC is idle".
constexpr DWORD IDLE_SKIP_MS = 30 * 1000;

// Gamepad activity does not update GetLastInputInfo(), so include XInput state changes.
DWORD SessionIdleMs() {
    LASTINPUTINFO lii = { sizeof(lii) };
    DWORD last = GetLastInputInfo(&lii) ? lii.dwTime : 0;
    const DWORD pad = LastGamepadActivityTick();
    if (pad && (!last || (LONG)(pad - last) > 0)) last = pad;
    return last ? GetTickCount() - last : 0;
}

// The event listener keeps a read pending on HID interrupt pipes, which Windows can count as input,
// so it only runs while idle-aware polling is off.
void UpdateEventSources() {
    static IEventSource* listener = nullptr;  // owned by g_sources; other sources are left alone
    const bool want = !g_demo && !g_idleAwarePolling;
    if (want && !listener) {
        auto l = std::make_unique<HidEventListener>(HidEventDecoders());
        listener = l.get();
        g_sources.push_back(std::move(l));
        listener->Start(g_refreshSink);
    } else if (!want && listener) {
        listener->Stop();
        for (auto it = g_sources.begin(); it != g_sources.end(); ++it)
            if (it->get() == listener) { g_sources.erase(it); break; }
        listener = nullptr;
    }
}

DWORD WINAPI Worker(LPVOID) {
    refresh_policy::Monitor monitor;
    monitor.BeginStartup();
    HANDLE events[2] = { g_stopEvt, g_refreshEvt };
    for (;;) {
        if (g_idleAwarePolling && !g_demo && SessionIdleMs() >= IDLE_SKIP_MS) {
            // Wait on stop/refresh with a 1 s cap: hover and explicit Refresh break out at once,
            // and plain user activity is noticed within a second.
            const DWORD idleWait = WaitForMultipleObjects(2, events, FALSE, 1000);
            if (idleWait == WAIT_OBJECT_0) return 0;
            continue;
        }
        AcquireSRWLockExclusive(&g_monitorLock);
        refresh_policy::Mode request = std::exchange(g_monitorRequest, refresh_policy::Mode::Idle);
        std::set<std::wstring> keys = std::move(g_monitorKeys);
        g_monitorKeys.clear();
        ReleaseSRWLockExclusive(&g_monitorLock);
        if (request == refresh_policy::Mode::Resume) monitor.BeginResume(std::move(keys));
        else if (request == refresh_policy::Mode::Arrival) monitor.BeginArrival(std::move(keys));

        auto* v = new DevicePollSnapshot;
        if (g_demo) v->devices = DemoDevices();
        else *v = PollWithRetry();
        TracePoll(v->devices);
        DWORD delay = monitor.DelayAfterPoll(v->devices, g_pollIntervalMs);
        delay = refresh_policy::DeferUnconfirmed(v->devices, delay);
        if (!PostMessageW(g_hwnd, WM_RESULTS, 0, (LPARAM)v)) delete v;
        // Idle-aware mode slices the active wait too: a user who stops right after a poll must
        // be noticed within 1 s, otherwise that scheduled poll could wake the display again.
        DWORD remaining = delay;
        for (;;) {
            const DWORD slice = (g_idleAwarePolling && !g_demo && remaining > 1000) ? 1000 : remaining;
            const DWORD wait = WaitForMultipleObjects(2, events, FALSE, slice);
            if (wait == WAIT_OBJECT_0) return 0;
            if (wait == WAIT_OBJECT_0 + 1) {
                monitor.OnWaitFinished(false);  // explicit refresh arrived early
                break;
            }
            if (g_idleAwarePolling && !g_demo) {
                remaining -= slice;
                if (remaining == 0) {
                    monitor.OnWaitFinished(true);
                    break;
                }
                if (SessionIdleMs() >= IDLE_SKIP_MS) break;  // go idle before the scheduled poll
            } else {
                monitor.OnWaitFinished(true);
                break;
            }
        }
    }
}

void RefreshSoon(UINT ms) { SetTimer(g_hwnd, TIMER_DEBOUNCE, ms, nullptr); }
void RefreshAfterWake(UINT ms) { SetTimer(g_hwnd, TIMER_RESUME, ms, nullptr); }

#ifdef KRISPY_SHOTS
}
namespace updates { void TestShow(HWND owner, int which); }
namespace {
#endif
LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreatedMsg && msg != 0) {  // Explorer restarted
        // Rebuild from message loop, repost only once
        if (InSendMessage() && wp != 1) {
            PostMessageW(h, msg, 1, lp);
            return 0;
        }
        widget::Destroy();
        g_useWidget = false;
        g_alertIconAdded = false;
        KillTimer(g_hwnd, TIMER_ALERT_ICON);
        ReAddAll();
        Reconcile();
        g_micIconAdded = false;
        UpdateMicIcon();
        g_mixerIconAdded = false;
        UpdateMixerIcon(true);
        return 0;
    }
#ifdef KRISPY_SHOTS
    if (msg == WM_APP + 91) {  // wParam: which window
        int px = 0;
        const std::wstring key = g_entries.empty() ? L"" : g_entries.begin()->first;
        switch (wp) {
            case 2: PromptTaskbarOffset(h, 9000, px); break;
            case 3: Confirm(T(L"Delete device"), L"Delete Drift Mini and its battery history? It comes back if it connects again.", "trash"); break;
            case 4: kwin::Say(h, T(L"Custom icon"), T(L"This picture cannot be read. Choose an ICO, PNG, BMP, GIF or JPEG file.")); break;
            case 5: updates::TestShow(h, 0); break;
            case 6: updates::TestShow(h, 1); break;
            case 7: { auto list = g_bindings; shortcuts_dialog::Show(h, list); break; }
            case 8: OpenDashboard(); break;
            case 9: battery_history::Show(h, key, DisplayName(g_entries.begin()->second), strip_view::DeviceIcon(g_entries.begin()->second.st)); break;
            case 10: SetStyle((int)lp); break;
            case 14: {  // lParam: 0 the Christmas pop-up, else its scene after so many tenths of a second
                wchar_t path[MAX_PATH] = {};
                GetEnvironmentVariableW(L"KRISPY_SHOTS", path, MAX_PATH - 32);
                greeting::TestShow((int)lp, (std::wstring(path) + L"\\greeting" + std::to_wstring(lp) + L".bmp").c_str());
                break;
            }
            case 13: settings_window::Show((int)lp & 255, lp >> 8 == 1 ? settings_window::kGone : lp >> 8 == 2 ? settings_window::kUnread : lp >> 8 == 3 ? L"bt:demo-ps" : L""); break;
            case 12: {  // lParam: style, + 16 for light
                wchar_t dir[MAX_PATH] = {};
                GetEnvironmentVariableW(L"KRISPY_SHOTS", dir, MAX_PATH);
                const int st = (int)(lp & 15);
                const bool light = lp & 16;
                kui::Canvas c(1000, 330, 1);
                c.Clear(kui::Tokens(st, !light).bar);
                float x = 10, y = 10;
                const auto put = [&](HICON i, int n) { DrawIconEx(c.dc, (int)x, (int)y, i, n, n, 0, nullptr, DI_NORMAL); GdiFlush(); DestroyIcon(i); x += n + 10; };
                for (int n : { 16, 20, 24, 32, 48 }) {
                    x = 10;
                    small_art::Tray list[9];
                    using gear::St;
                    list[0].text = L"72", list[0].level = 72;
                    list[1].text = L"41", list[1].level = 41, list[1].st = St::Charging;
                    list[2].text = L"100", list[2].level = 100;
                    list[3].text = L"9", list[3].level = 9, list[3].st = St::Low, list[3].bad = true;
                    list[4].text = L"35", list[4].level = 35, list[4].st = St::Asleep, list[4].dim = true;
                    list[5].text = L"?", list[5].st = St::Unknown, list[5].dim = true;
                    list[6].text = L"\u2013", list[6].st = St::Off, list[6].dim = true;
                    list[7].icon = "mouse", list[7].level = 72;
                    list[8].icon = "micoff", list[8].bad = true, list[8].st = St::Low;
                    for (auto& t : list) put(small_art::TrayIcon(t, n, st, !light), n);
                    y += n + 8;
                }
                x = 480, y = 10;
                using small_art::Tone;
                const std::pair<const char*, Tone> tones[] = { { "gamepad", Tone::Low }, { "phone", Tone::Full }, { "keyboard", Tone::Charging }, { "mouse", Tone::Warn }, { "gamepad", Tone::Off }, { "micoff", Tone::Mute } };
                for (int n : { 32, 48, 72 }) {
                    x = 480;
                    for (auto& [i, tone] : tones) put(small_art::Notice(i, tone, 20, n, st, !light), n);
                    y += n + 10;
                }
                c.Box(0, 190, 1000, 140, 0, kui::X(0x55659a));
                std::vector<game_overlay::Line> lines(4);
                const wchar_t* names[] = { L"Nimbus Air", L"Slate 75", L"Orbit Pad", L"Drift Mini" }, *v[] = { L"72%", L"41%", L"9%", L"35%" };
                const char* icons[] = { "mouse", "keyboard", "gamepad", "mouse" };
                for (int i = 0; i < 4; ++i) lines[i].text = names[i], lines[i].right = v[i], lines[i].icon = icons[i], lines[i].color = lines[i].glyphColor = i == 2 ? RGB(255, 138, 128) : i == 3 ? RGB(180, 180, 189) : RGB(255, 255, 255);
                lines[1].glyphColor = RGB(74, 222, 128);
                small_art::SetOverlayStyle(st);
                x = 10;
                for (const game_overlay::LookArgs a : { game_overlay::LookArgs{ 1, 1, 68, false }, { 1, 1, 0, false }, { 1, 1, 68, true }, { 1, 0, 68, false }, { 1, 2, 68, false } }) {
                    const auto p = small_art::Overlay(lines, a);
                    for (int yy = 0; yy < p.h && yy < 135; ++yy)
                        for (int xx = 0; xx < p.w && xx + x < 1000; ++xx) {
                            const unsigned q = p.px[(size_t)yy * p.w + xx], al = q >> 24;
                            unsigned& d = c.px[(size_t)(yy + 192) * 1000 + (size_t)x + xx];
                            unsigned o = 0xFF000000;
                            for (int s : { 0, 8, 16 }) o |= std::min(255u, ((q >> s) & 255) + ((d >> s) & 255) * (255 - al) / 255) << s;
                            d = o;
                        }
                    x += p.w + 12;
                }
                small_art::SetOverlayStyle(g_style);
                for (int i = 0; i < c.w * c.h; ++i) c.px[i] |= 0xFF000000;
                c.Save((std::wstring(dir) + L"\\art" + std::to_wstring(lp) + L".bmp").c_str());
                break;
            }
            case 11: if (!g_entries.empty()) { auto& e = g_entries.begin()->second; if (lp == 0) ShowBatteryAlert(e, alerts::LowAlert::Low); else if (lp == 1) ShowChargeLimitAlert(e); else ShowAppNotice(T(L"Microphone muted"), L"Press Ctrl+Alt+M to unmute"); } break;
        }
        return 0;
    }
    if (msg == WM_APP + 90) {  // wParam: style, + 16 for light; lParam: scale in %
        static wchar_t dir[MAX_PATH];
        GetEnvironmentVariableW(L"KRISPY_SHOTS", dir, MAX_PATH);
        const int was = g_style;
        const bool light = g_lightTaskbar;
        g_style = (int)(wp & 15), g_lightTaskbar = (wp & 16) != 0, g_menuShots = dir, g_menuShotScale = (float)lp / 100;
        ShowMenu();
        g_style = was, g_lightTaskbar = light, g_menuShots = nullptr;
        return 0;
    }
#endif
    switch (msg) {
        case WM_RESULTS: {
            auto* v = reinterpret_cast<DevicePollSnapshot*>(lp);
            OnResults(*v);
            delete v;
            UpdateIdleTargets();
            settings_window::Refresh();
            return 0;
        }
        case WM_IDLE_DISCONNECTED: {
            auto* n = reinterpret_cast<IdleNotice*>(lp);
            auto it = g_entries.find(n->key);
            if (it != g_entries.end())
                ShowNotification(it->second, T(L"Controller disconnected"),
                                 TF(L"Disconnected {name} after {minutes} min idle",
                                    { { L"name", n->name }, { L"minutes", std::to_wstring(n->minutes) } }), Tone::Off);
            delete n;
            return 0;
        }
        case WM_TRAY:
            if (HIWORD(lp) == MIC_ICON_ID && (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT)) {
                audio_mute::Toggle(audio_mute::Flow::Capture);
                RefreshMic();
                return 0;
            }
            if (HIWORD(lp) == MIXER_ICON_ID) {
                switch (LOWORD(lp)) {
                    case NIN_SELECT:
                    case NIN_KEYSELECT: volume_popup::ToggleMixerFromTray(g_inst); return 0;
                    case WM_MOUSEMOVE: WatchMixerWheel(true); return 0;
                    case WM_MBUTTONUP: {
                        app_volume::Snapshot s = app_volume::Get();
                        if (s.ready && s.masterPresent) app_volume::SetMasterMute(!s.masterMuted);
                        return 0;
                    }
                }
            }
            switch (LOWORD(lp)) {
                case WM_CONTEXTMENU:
                case NIN_KEYSELECT: ShowMenu(); break;
                case NIN_BALLOONUSERCLICK:
                    if (HIWORD(lp) == ALERT_ICON_ID && g_updateNotice) { g_updateNotice = false; updates::Activate(h); }
                    break;
                case NIN_SELECT: {  // left click: that device's history (HIWORD(lp) = low 16 bits of its uid)
                    std::vector<std::wstring> hits;
                    for (const auto& [key, e] : g_entries)
                        if (e.added && LOWORD(e.uid) == HIWORD(lp)) hits.push_back(key);
                    if (hits.size() == 1) OpenHistory(hits[0]);
                    else ShowMenu();
                    break;
                }
            }
            return 0;
        case WM_WIDGET_CLICK: {  // left click on a device: its history; on the microphone item: mute or unmute
            if (wp == kMicClickId) {
                audio_mute::Toggle(audio_mute::Flow::Capture);
                RefreshMic();
                return 0;
            }
            if (wp && wp <= g_stripKeys.size()) OpenHistory(g_stripKeys[wp - 1]);
            else ShowMenu();
            return 0;
        }
        case WM_WIDGET_HOVER: {
            // Pointer just entered the strip: refresh levels instead of waiting for the next poll.
            static DWORD lastHoverRefresh = 0;
            const DWORD now = GetTickCount();
            if (now - lastHoverRefresh >= 2000) {
                lastHoverRefresh = now;
                SetEvent(g_refreshEvt);
            }
            return 0;
        }
        case WM_ENDSESSION:  // sign-out / shutdown / installer restart manager
            if (wp) DestroyWindow(h);
            return 0;
        case WM_DEVICECHANGE: {
            auto* hdr = reinterpret_cast<const DEV_BROADCAST_HDR*>(lp);
            bool handle = hdr && hdr->dbch_devicetype == DBT_DEVTYP_HANDLE;
            if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) {
                if (hdr && hdr->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE) {
                    auto* iface = reinterpret_cast<const DEV_BROADCAST_DEVICEINTERFACE_W*>(lp);
                    if (iface->dbcc_classguid == GUID_BTHPORT_DEVICE_INTERFACE) RefreshBluetoothRadioWatches();
                    else if (wp == DBT_DEVICEARRIVAL) RequestMonitor(refresh_policy::Mode::Arrival, DevicesWithLevel());
                }
                if (handle && wp == DBT_DEVICEREMOVECOMPLETE)
                    DropBluetoothRadioWatch(reinterpret_cast<const DEV_BROADCAST_HANDLE*>(lp)->dbch_handle);
                RefreshSoon(2500);
                for (auto& src : g_sources) src->DevicesChanged();
            } else if (handle && (wp == DBT_DEVICEQUERYREMOVE || wp == DBT_DEVICEREMOVEPENDING)) {
                // Let the radio go: an open handle would block its removal.
                DropBluetoothRadioWatch(reinterpret_cast<const DEV_BROADCAST_HANDLE*>(lp)->dbch_handle);
            } else if (handle && wp == DBT_DEVICEQUERYREMOVEFAILED) {
                RefreshBluetoothRadioWatches();
            } else if (handle && wp == DBT_CUSTOMEVENT) {
                auto* bh = reinterpret_cast<const DEV_BROADCAST_HANDLE*>(lp);
                // HCI_CONNECTION_TYPE_*: 1 classic (ACL), 2 the voice link of a call (SCO), 3 Bluetooth LE.
                constexpr UCHAR kHciAcl = 1, kHciSco = 2;
                BTH_HCI_EVENT_INFO info{};
                if (bh->dbch_eventguid == GUID_BLUETOOTH_HCI_EVENT &&
                    bh->dbch_size >= offsetof(DEV_BROADCAST_HANDLE, dbch_data) + sizeof(info)) {
                    memcpy(&info, bh->dbch_data, sizeof(info));
                    if (info.connectionType != kHciSco) {
                        // A Bluetooth headset reports its level a few seconds after it connects.
                        if (info.connected && info.connectionType == kHciAcl)
                            RequestMonitor(refresh_policy::Mode::Arrival, DevicesWithLevel());
                        RefreshSoon(2500);
                    }
                }
            }
            return TRUE;
        }
        case WM_POWERBROADCAST:
            if (wp == PBT_APMSUSPEND) {
                g_awakeBeforeSleep = AwakeDevices();
            } else if (wp == PBT_APMRESUMEAUTOMATIC) {
                RefreshAfterWake(5000);
                for (auto& src : g_sources) src->DevicesChanged();  // handles go stale over sleep
            } else if (wp == PBT_POWERSETTINGCHANGE && lp) {
                // Modern Standby may not report a suspend / resume: the display turning off and on stands in.
                auto* ps = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
                if (ps->PowerSetting == kConsoleDisplayStateGuid && ps->DataLength >= sizeof(DWORD)) {
                    DWORD state = *reinterpret_cast<const DWORD*>(ps->Data);
                    if (g_displayState != 0 && state == 0) g_awakeBeforeSleep = AwakeDevices();
                    else if (g_displayState == 0 && state != 0) RefreshAfterWake(3000);
                    g_displayState = state;
                }
            }
            return TRUE;
        case WM_HSC_RESULT:
            OnHeadsetSettingResult((hsc::ApplyResult*)lp);
            settings_window::Refresh();
            return 0;
        case WM_MIC_STATE:
            if (wp) audio_mute::Rebind();
            RefreshMic();
            return 0;
        case WM_MIXER_STATE:
            UpdateMixerIcon();
            return 0;
        case WM_INPUT: {
            RAWINPUT ri;
            UINT size = sizeof(ri);
            if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
                ri.header.dwType == RIM_TYPEMOUSE && (ri.data.mouse.usButtonFlags & RI_MOUSE_WHEEL) && CursorOnMixerIcon())
                MixerWheel((short)ri.data.mouse.usButtonData);
            return DefWindowProcW(h, msg, wp, lp);
        }
        case WM_HOTKEY:
            OnHotkey((int)wp);
            return 0;
        case WM_DEVICE_EVENT:
            RefreshSoon((UINT)lp);
            return 0;
        case WM_TIMER:
            if (wp == TIMER_DEBOUNCE) { KillTimer(h, TIMER_DEBOUNCE); SetEvent(g_refreshEvt); }
            if (wp == TIMER_MIXER_HOVER && !CursorOnMixerIcon()) WatchMixerWheel(false);
            if (wp == TIMER_TRAY_PROMOTE) PromoteTick();
            if (wp == TIMER_RESUME) {
                KillTimer(h, TIMER_RESUME);
                RequestMonitor(refresh_policy::Mode::Resume, std::move(g_awakeBeforeSleep));
                g_awakeBeforeSleep.clear();
                SetEvent(g_refreshEvt);
            }
            if (wp == TIMER_WIDGET) {
                RefreshReadingAge();
                Reconcile();
                updates::Tick(h);
                if (const std::wstring version = updates::PendingNotice(); !version.empty()) ShowUpdateNotice(version);
                greeting::Tick();
            }
            if (wp == TIMER_ALERT_ICON) {
                KillTimer(h, TIMER_ALERT_ICON);
                if (g_alertIconAdded) { TrayDelete(ALERT_ICON_ID); g_alertIconAdded = false; }
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (lp && !lstrcmpW((LPCWSTR)lp, L"ImmersiveColorSet")) {
                bool light = ReadLightTaskbar();
                if (light != g_lightTaskbar) { g_lightTaskbar = light; ApplyMenuTheme(light); RedrawAll(); widget::SetLightTheme(light); now_playing::SetLightTheme(light); volume_popup::SetLightTheme(light); }
                else widget::RefreshAccent();  // accent on the taskbar turned on / off, or a new accent colour
            }
            return 0;
        case WM_DESTROY:
            game_overlay::Shutdown();
            DropHotkeys();
            audio_mute::Unwatch();
            if (g_micIconAdded) { TrayDelete(MIC_ICON_ID); g_micIconAdded = false; }
            WatchMixerWheel(false);
            app_volume::Unsubscribe(h);
            if (g_mixerIconAdded) { TrayDelete(MIXER_ICON_ID); g_mixerIconAdded = false; }
            updates::Shutdown();
            KillTimer(h, TIMER_DEBOUNCE);
            KillTimer(h, TIMER_RESUME);
            KillTimer(h, TIMER_WIDGET);
            KillTimer(h, TIMER_ALERT_ICON);
            if (g_alertIconAdded) { TrayDelete(ALERT_ICON_ID); g_alertIconAdded = false; }
            widget::Destroy();
            settings_window::Close();
            greeting::Close();
            dashboard::Close();
            battery_history::Close();
            now_playing::Disable();
            volume_popup::Close();
            app_volume::Shutdown();
            battery_intelligence::Shutdown();
            for (auto& src : g_sources) src->Stop();
            SetEvent(g_stopEvt);
            if (g_worker) WaitForSingleObject(g_worker, 5000);
            ShutdownDevices();
            for (auto& [k, e] : g_entries) {
                if (e.added) TrayDelete(e.uid);
                if (e.icon) DestroyIcon(e.icon);
            }
            if (g_placeholder) TrayDelete(PLACEHOLDER_ID);
            DeleteFileW(StatusSnapshotPath().c_str());  // so external tools see the app is gone right away
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// `BatteryHub.exe --list` prints what it finds, `--dump` every HID collection.
// What `--text` prints (PR #369): the taskbar widget's content as one line, for status bars such as YASB.
// Same order, hidden devices and low-battery rule as the widget (settings are read from the registry).
// A one-shot run has no memory of earlier values, so a device that is asleep right now shows "?".
std::wstring ListAsText(const std::vector<DeviceStatus>& list) {
    g_hideLastKnown = LoadHideLastKnown();
    LoadHidden();
    LoadOrder();
    g_entries.clear();
    for (const auto& s : list) {
        auto& e = g_entries[s.key];
        e.st = s;
        battery_state::Observe(e.reading, s, GetTickCount64());
    }
    std::vector<WidgetItem> items;
    for (const TrayEntry* e : OrderedEntries(true)) {
        WidgetItem it;
        it.kind = e->st.kind;
        it.percent = e->st.connected ? e->st.percent : -1;
        if (e->st.percent >= 0 || e->st.charging) it.text = e->st.levelText;
        it.charging = e->st.connected && !e->st.asleep && e->st.charging;
        it.full = e->st.connected && !e->st.asleep && e->st.FullyCharged();
        it.dim = ShouldDim(e->st);
        it.low = !it.charging && !it.full && !e->st.PowerPending() && it.percent >= 0 && it.percent <= LOW_BATTERY;
        it.bluetooth = e->st.via == L"Bluetooth";
        items.push_back(it);
    }
    return widget::ItemsToText(items);
}

int ListToConsole(bool dump, bool text = false) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    auto write = [&](const std::wstring& s) {
        int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, 0);
        WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), u.data(), n, nullptr, nullptr);
        DWORD w;
        WriteFile(out, u.data(), (DWORD)u.size(), &w, nullptr);
    };
    if (dump) {
        // Also saved to a file: PowerShell does not wait for this windowed exe, so console output can end up
        // after the prompt or get lost, and a double-click has no console at all.
        std::wstring text = DumpHidCollections();
        wchar_t path[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, path);
        wcscat_s(path, L"BatteryHub-dump.txt");
        HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            std::wstring crlf;
            for (wchar_t ch : text) crlf += ch == L'\n' ? std::wstring(L"\r\n") : std::wstring(1, ch);
            int n = WideCharToMultiByte(CP_UTF8, 0, crlf.c_str(), (int)crlf.size(), nullptr, 0, nullptr, nullptr);
            std::string u = "\xEF\xBB\xBF" + std::string(n, 0);  // UTF-8 byte order mark, so Notepad shows it right
            WideCharToMultiByte(CP_UTF8, 0, crlf.c_str(), (int)crlf.size(), u.data() + 3, n, nullptr, nullptr);
            DWORD w;
            WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr);
            CloseHandle(f);
        }
        if (out && out != INVALID_HANDLE_VALUE) {
            write(text);
            write(std::wstring(L"\nAlso saved to ") + path + L"\n");
        } else {
            ShellExecuteW(nullptr, L"open", path, nullptr, nullptr, SW_SHOWNORMAL);  // no console: show the file
        }
        return 0;
    }
    SetPlayStationBtFullReports(LoadBoolSetting(L"PlayStationBtFullReports", false));
    auto list = PollAllDevices();
    list.erase(std::remove_if(list.begin(), list.end(), [](const DeviceStatus& s) { return s.unsupported; }), list.end());  // menu-only entries
    if (text) {
        std::wstring line = ListAsText(list);
        if (!line.empty()) write(line + L"\n");
        return 0;
    }
    if (list.empty()) write(L"No devices with battery info found.\n");
    for (auto& s : list) {
        Accent accent = BrandOf(s);
        std::wstring line = s.name + L"  [" + s.via + L"]  " +
                            (accent != Accent::None ? L"{" + std::wstring(StyleOf(accent).name) + L"}  " : L"");
        if (!s.connected) line += L"off / not connected";
        else if (s.asleep) line += L"asleep";
        else if (!s.levelText.empty()) line += s.levelText;
        else if (s.percent >= 0) line += std::to_wstring(s.percent) + L"%";
        else line += L"unknown";
        if (!s.detail.empty()) line += L" (" + s.detail + L")";
        if (s.FullyCharged()) line += L", fully charged";
        else if (s.charging && s.levelText != L"charging") line += L", charging";
        else if (const auto* warning = s.BatteryWarning()) line += std::wstring(L", ") + warning;
        if (!s.note.empty() && s.percent < 0) line += L", " + s.note;
        if (s.millivolts) line += L", " + std::to_wstring(s.millivolts) + L" mV";
        write(line + L"   (" + s.key + L")\n");
    }
    ShutdownDevices();
    return 0;
}

// Machine-readable device list, shared with the Linux entry point (src/json_output.h).
int ListJson() {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS))
            out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    SetPlayStationBtFullReports(LoadBoolSetting(L"PlayStationBtFullReports", false));
    auto devices = PollAllDevices();
    devices.erase(std::remove_if(devices.begin(), devices.end(), [](const DeviceStatus& s) { return s.unsupported; }),
                  devices.end());  // menu-only entries
    std::string text = DevicesToJson(devices);  // UTF-8
    if (out && out != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(out, text.data(), (DWORD)text.size(), &written, nullptr);
    }
    ShutdownDevices();
    return 0;
}

}  // namespace

// `--events [seconds]` prints the push events the listeners see (default 60 s), so a contributor can
// check that a device sends them before relying on them (PR #535).
int EventsToConsole(const wchar_t* args) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    auto write = [out](const std::wstring& s) {
        std::wstring line = s + L"\n";
        int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, 0);
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), u.data(), n, nullptr, nullptr);
        DWORD w;
        WriteFile(out, u.data(), (DWORD)u.size(), &w, nullptr);
    };

    // Logitech receivers send connection events only while their "wireless" notification flag is set.
    // Read it (a register read, like the battery queries; never written) so the output says why nothing arrives.
    for (const HidColl& c : EnumHid()) {
        if (c.vid != 0x046D || c.page() != 0xFF00 || c.usage() != 0x0001 || c.outLen() != 7) continue;
        HidDev d;
        if (!d.Open(c)) continue;
        BYTE req[7];
        hidpp::NotificationFlagsRequest(req);
        d.Flush();
        std::wstring state = L"no answer (not a receiver?)";
        if (d.Write(std::vector<BYTE>(req, req + 7))) {
            std::vector<BYTE> r;
            for (ULONGLONG end = GetTickCount64() + 500; GetTickCount64() < end;) {
                std::uint32_t flags = 0;
                if (d.Read(r, 50) > 0 && hidpp::ParseNotificationFlags(r.data(), r.size(), flags)) {
                    state = (flags & hidpp::kWirelessNotifications)
                                ? L"on"
                                : L"OFF (connection events need G HUB, Options+ or Solaar to switch them on)";
                    break;
                }
            }
        }
        write(L"receiver " + Hex4(c.vid) + L":" + Hex4(c.pid) + L" wireless notifications: " + state);
    }

    // The same listener the app runs, with a sink that prints instead of polling.
    struct ConsoleSink final : IRefreshSink {
        std::function<void(const std::wstring&)> write;
        void RequestRefresh(std::uint32_t delayMs) override {
            write(L"  => refresh requested (in " + std::to_wstring(delayMs) + L" ms)");
        }
    } sink;
    sink.write = write;
    HidEventListener listener(HidEventDecoders(), write);
    if (!listener.Start(sink)) return 1;
    int seconds = (int)wcstol(wcsstr(args, L"--events") + 8, nullptr, 10);
    if (seconds <= 0) seconds = 60;
    write(L"listening for " + std::to_wstring(seconds) + L" s: switch a wireless device off and on...");
    Sleep((DWORD)seconds * 1000);
    listener.Stop();
    return 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int) {
    if (cmdLine && wcsstr(cmdLine, L"--events")) return EventsToConsole(cmdLine);
    if (cmdLine && wcsstr(cmdLine, L"--json")) return ListJson();
    if (cmdLine && wcsstr(cmdLine, L"--help")) {
        MessageBoxW(nullptr,
                    L"BatteryHub options:\n\n"
                    L"--list   Print devices and battery levels\n"
                    L"--json   Print a JSON array of devices and battery levels\n"
                    L"--dump   Print every HID collection and device\n"
                    L"--events Print push events from wireless receivers (60 s)\n"
                    L"--report Open the \"Request support for a device\" window\n"
                    L"--report-bug Open the \"Report a bug\" window\n"
                    L"--demo   Show sample devices\n"
                    L"--trace  Log every poll to %TEMP%\\wirelessbattery-trace.log\n"
                    L"--quit   Quit a running instance",
                    L"BatteryHub", MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int applyResult = argv ? updates::RunApplyMode(argc, argv) : -1;
    if (argv) LocalFree(argv);
    if (applyResult >= 0) return applyResult;
    if (cmdLine && wcsstr(cmdLine, L"--list")) return ListToConsole(false);
    if (cmdLine && wcsstr(cmdLine, L"--text")) return ListToConsole(false, true);
    if (cmdLine && wcsstr(cmdLine, L"--dump")) return ListToConsole(true);
    if (cmdLine && wcsstr(cmdLine, L"--report")) {  // the "Request support for a device" / "Report a bug" window on its own
        i18n::Init();
        if (wcsstr(cmdLine, L"--report-bug")) report::ShowBug(inst, nullptr, PollAllDevices(), {});
        else report::Show(inst, nullptr);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (report::PreTranslate(&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return 0;
    }
    if (cmdLine && wcsstr(cmdLine, L"--quit")) {  // used by the installer before upgrading/uninstalling
        if (HWND w = FindWindowW(L"WirelessBatteryWnd", nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            HANDLE running = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
            if (!running) return 1;
            PostMessageW(w, WM_CLOSE, 0, 0);
            DWORD exited = WaitForSingleObject(running, 30000);
            CloseHandle(running);
            if (exited != WAIT_OBJECT_0) return 1;
        }
        return 0;
    }
    g_inst = inst;
    g_demo = cmdLine && wcsstr(cmdLine, L"--demo");
    g_trace = cmdLine && wcsstr(cmdLine, L"--trace");

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\WirelessBatteryTray");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    updates::Initialize();
    if (!g_demo && !packaged::IsPackaged()) startup::Repair(ExePath());

    g_lightTaskbar = ReadLightTaskbar();
    ApplyMenuTheme(g_lightTaskbar);
    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"WirelessBatteryWnd";
    RegisterClassExW(&wc);
    // A hidden top-level window (not message-only) so it receives the TaskbarCreated broadcast.
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, kAppName, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    if (!g_hwnd) return 1;

    DEV_BROADCAST_DEVICEINTERFACE_W filter{ sizeof(filter) };
    filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    filter.dbcc_classguid = GUID_DEVINTERFACE_HID;
    HDEVNOTIFY notify = RegisterDeviceNotificationW(g_hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    // Bluetooth radios coming and going, and the connections on each one.
    filter.dbcc_classguid = GUID_BTHPORT_DEVICE_INTERFACE;
    HDEVNOTIFY radioNotify = RegisterDeviceNotificationW(g_hwnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
    RefreshBluetoothRadioWatches();
    HPOWERNOTIFY displayNotify =
        RegisterPowerSettingNotification(g_hwnd, &kConsoleDisplayStateGuid, DEVICE_NOTIFY_WINDOW_HANDLE);

    g_refreshEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_stopEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wantWidget = LoadWidgetMode();
    g_idleAwarePolling = LoadBoolSetting(L"IdleAwarePolling", false);
    g_myFinder = LoadBoolSetting(L"MyFinderWidget", false);
    widget::SetMyFinder(g_myFinder);
    g_hideLastKnown = LoadHideLastKnown();
    g_keepMouseLastKnown = LoadBoolSetting(L"KeepMouseLastKnown", false);
    g_autoDetect = LoadBoolSetting(L"AutoDetect", false);
    SetAutoDetectEnabled(g_autoDetect);
    g_psBtFullReports = LoadBoolSetting(L"PlayStationBtFullReports", false);
    SetPlayStationBtFullReports(g_psBtFullReports);
    g_trayWhenEmpty = LoadTrayWhenEmpty();
    g_showDisconnectedDevices = LoadShowDisconnectedDevices();
    g_dimSleeping = LoadDimSleeping();
    g_recordHistory = LoadRecordHistory();
    g_chargeLimit = LoadChargeLimit();
    g_defaultThreshold = LoadDefaultThreshold();
    g_shortRuntimeAlert = LoadBoolSetting(L"ShortRuntimeAlert", true);
    g_chargedAlert = LoadBoolSetting(L"ChargedAlert", true);
    g_tieredAlerts = LoadBoolSetting(L"TieredAlerts", true);
    g_hoverChart = LoadBoolSetting(L"HoverCardChart", true);
    widget::SetCardChart(g_hoverChart);
    g_style = kui::LoadStyle(L"BatteryHubStyle");
    g_windowsIcons = LoadBoolSetting(L"WindowsDeviceIcons", true);
    kui::WindowsIcons(g_windowsIcons && g_style == kui::kClassic);
    widget::SetLook(g_style);
    kwin::SetStyle(g_style);
    g_trackSince = LoadTrackSince();
    g_trackAwake = LoadTrackAwake();
    g_trackEmpty = LoadTrackEmpty();
    g_runtimeWidget = LoadRuntimeWidget();
    g_trayDeviceIcons = LoadBoolSetting(L"TrayDeviceIcons", false);
    g_animateCharging = LoadBoolSetting(L"AnimateCharging", false);
    widget::SetAnimateCharging(g_animateCharging);
    g_widgetBackground = LoadWidgetBackground();
    g_brandColors = LoadBrandColors();
    g_widgetStyle = LoadWidgetStyle();
    widget::SetStyle(g_widgetStyle);
    g_makeRoom = LoadMakeRoom();
    widget::SetMakeRoom(g_makeRoom);
    g_farLeft = LoadFarLeft();
    g_pollIntervalMs = LoadPollSeconds() * 1000;
    g_showPercentSign = LoadShowPercentSign();
    widget::SetShowPercentSign(g_showPercentSign);
    g_showLevelBar = LoadShowLevelBar();
    g_smallStrip = LoadBoolSetting(L"SmallTaskbarIcons", false);
    widget::SetSmall(g_smallStrip);
    g_splitEarbuds = LoadBoolSetting(L"SplitEarbuds", true);
    widget::SetShowLevelBar(g_showLevelBar);
    g_connectionIcons = LoadConnectionIcons();
    widget::SetConnectionIcons(g_connectionIcons);
    g_verticalPlace = LoadVerticalPlace();
    widget::SetVerticalPlace(g_verticalPlace);
    widget::SetFarLeft(g_farLeft);
    g_beforeApps = LoadBeforeApps() && !g_farLeft;
    widget::SetBeforeApps(g_beforeApps);
    g_afterApps = LoadAfterApps() && !g_farLeft && !g_beforeApps;
    widget::SetAfterApps(g_afterApps);
    g_ringWhenCrowded = LoadRingWhenCrowded();
    widget::SetRingWhenCrowded(g_ringWhenCrowded);
    g_heightOffset = LoadHeightOffset();
    widget::SetHeightOffset(g_heightOffset);
    widget::SetBackground(g_widgetBackground);  // remembered by the widget across re-creation
    i18n::Init();
    g_widgetMonitor = LoadWidgetMonitor();
    g_displayFusionBars = LoadBoolSetting(L"DisplayFusionTaskbars", false);
    widget::SetDisplayFusionTaskbars(g_displayFusionBars);
    widget::SetMonitorChoice(g_widgetMonitor);
    LoadHidden();
    LoadOrder();
    LoadAliases();
    LoadAlertThresholds();
    g_idleMinutes = LoadIdleMinutes();
    device_prefs::Load();  // per-device icon, colour, warning level, joined connections, battery only
    battery_history::Initialize(g_demo);
    battery_history::SetDashboardOpener([](const std::wstring& key) { OpenDashboard(key); });
    battery_intelligence::Initialize(g_demo);
    Reconcile();
    UpdatePlaceholder();  // something to click on until the first poll finishes
    LoadBindings();
    ApplyHotkeys(true);
    g_micIcon = LoadBoolSetting(L"MicTrayIcon", false);
    g_headsetControls = LoadBoolSetting(L"HeadsetControls", false);
    g_micInStrip = LoadBoolSetting(L"MicInWidget", false);
    UpdateMicWatch();
    RefreshMic();
    if (LoadBoolSetting(L"NowPlayingPanel", false)) now_playing::Enable(inst, g_lightTaskbar, false);
    volume_popup::SetLightTheme(g_lightTaskbar);
    app_volume::Init();
    g_mixerIcon = LoadBoolSetting(L"MixerTrayIcon", false);
    if (g_mixerIcon) app_volume::Subscribe(g_hwnd, WM_MIXER_STATE);
    UpdateMixerIcon(true);
    SetTimer(g_hwnd, TIMER_WIDGET, 1000, nullptr);
    LoadOverlayContent();
    small_art::SetOverlayStyle(g_style);
    game_overlay::SetLook(small_art::Overlay);
    game_overlay::Init(inst, 1, L"BatteryHubOverlay");
    InitSettingsWindow();
    xmas_tree::Start();
    g_worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (!g_demo) {
        auto idle = std::make_unique<controller_idle::Disconnector>(
            [](const std::wstring& key, const std::wstring& name, int minutes) {
                auto* n = new IdleNotice{ key, name, minutes };
                if (!PostMessageW(g_hwnd, WM_IDLE_DISCONNECTED, 0, (LPARAM)n)) delete n;
            },
            [](const std::wstring& line) { TraceText(line); });
        g_idle = idle.get();
        g_sources.push_back(std::move(idle));
        for (auto& src : g_sources) src->Start(g_refreshSink);
    }
    UpdateEventSources();  // the HID event listener, unless idle-aware polling is on

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (report::PreTranslate(&m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    // drain results posted after shutdown started
    while (PeekMessageW(&m, nullptr, WM_RESULTS, WM_RESULTS, PM_REMOVE)) delete reinterpret_cast<DevicePollSnapshot*>(m.lParam);
    while (PeekMessageW(&m, nullptr, WM_IDLE_DISCONNECTED, WM_IDLE_DISCONNECTED, PM_REMOVE)) delete reinterpret_cast<IdleNotice*>(m.lParam);
    if (notify) UnregisterDeviceNotification(notify);
    if (radioNotify) UnregisterDeviceNotification(radioNotify);
    ClearBluetoothRadioWatches();
    if (displayNotify) UnregisterPowerSettingNotification(displayNotify);
    if (g_worker) CloseHandle(g_worker);
    ReleaseMutex(mutex);
    return 0;
}
