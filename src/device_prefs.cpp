#include "device_prefs.h"
#include "drivers/logitech_g435_0acb.h"

#include <windows.h>

#include <atomic>
#include <cwchar>

namespace device_prefs {
namespace {

const wchar_t* kSettingsKey = L"Software\\WirelessBattery";
const wchar_t* kValue = L"DevicePrefs";
constexpr wchar_t kG435ReadDuringAudioPref[] = L"g435ReadDuringAudio";
std::map<std::wstring, Prefs> g_prefs;
std::atomic<G435Monitoring> g_g435Monitoring{ G435Monitoring::Unset };

std::vector<std::wstring> Split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t start = 0;
    for (;;) {
        size_t end = s.find(sep, start);
        out.push_back(s.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start));
        if (end == std::wstring::npos) return out;
        start = end + 1;
    }
}

bool ToLong(const std::wstring& v, long long& out, int base = 10) {
    if (v.empty()) return false;
    wchar_t* tail = nullptr;
    long long n = std::wcstoll(v.c_str(), &tail, base);
    if (!tail || *tail) return false;
    out = n;
    return true;
}

}  // namespace

std::vector<std::wstring> Encode(const std::map<std::wstring, Prefs>& all) {
    std::vector<std::wstring> out;
    for (const auto& [key, p] : all) {
        if (p.Empty() || key.empty()) continue;
        std::wstring e = key;
        // Tabs and line ends cannot appear in device keys or file paths, so they need no escaping.
        if (!p.icon.empty()) e += L"\ticon=" + p.icon;
        if (p.color >= 0) {
            wchar_t hex[8];
            swprintf(hex, 8, L"%06X", p.color & 0xFFFFFF);
            e += L"\tcolor=" + std::wstring(hex);
        }
        if (p.glow) e += L"\tglow=1";
        if (p.warn > 0) e += L"\twarn=" + std::to_wstring(p.warn);
        if (p.batteryOnly) e += L"\tonly=1";
        if (!p.joinTo.empty()) e += L"\tjoin=" + p.joinTo;
        if (p.lastSeen > 0) e += L"\tseen=" + std::to_wstring(p.lastSeen);
        for (const auto& [k, v] : p.extra) e += L"\t" + k + L"=" + v;
        out.push_back(e);
    }
    return out;
}

std::map<std::wstring, Prefs> Decode(const std::vector<std::wstring>& entries) {
    std::map<std::wstring, Prefs> out;
    for (const auto& entry : entries) {
        auto parts = Split(entry, L'\t');
        if (parts.empty() || parts[0].empty()) continue;
        Prefs p;
        for (size_t i = 1; i < parts.size(); i++) {
            size_t eq = parts[i].find(L'=');
            if (eq == std::wstring::npos || eq == 0) continue;
            std::wstring k = parts[i].substr(0, eq), v = parts[i].substr(eq + 1);
            long long n = 0;
            if (k == L"icon") p.icon = v;
            else if (k == L"color") { if (v.size() == 6 && ToLong(v, n, 16)) p.color = (int)n; }
            else if (k == L"glow") p.glow = v == L"1";
            else if (k == L"warn") { if (ToLong(v, n) && n >= 1 && n <= 100) p.warn = (int)n; }
            else if (k == L"only") p.batteryOnly = v == L"1";
            else if (k == L"join") p.joinTo = v;
            else if (k == L"seen") { if (ToLong(v, n) && n > 0) p.lastSeen = n; }
            else p.extra[k] = v;
        }
        if (!p.Empty()) out[parts[0]] = std::move(p);
    }
    return out;
}

void Load() {
    g_prefs.clear();
    g_g435Monitoring.store(G435Monitoring::Unset);
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kValue, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size < 2 * sizeof(wchar_t) || size > 1024 * 1024)
        return;
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 2, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kValue, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS) return;
    std::vector<std::wstring> entries;
    for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) entries.push_back(p);
    g_prefs = Decode(entries);
    if (const Prefs* prefs = Find(G435Acb::kDeviceKey)) {
        const auto it = prefs->extra.find(kG435ReadDuringAudioPref);
        if (it != prefs->extra.end()) {
            if (it->second == L"1") g_g435Monitoring.store(G435Monitoring::Continuous);
            else if (it->second == L"0") g_g435Monitoring.store(G435Monitoring::Quiet);
        }
    }
}

void Save() {
    std::wstring multi;
    for (const auto& e : Encode(g_prefs)) {
        multi += e;
        multi.push_back(L'\0');
    }
    multi.push_back(L'\0');
    if (multi.size() == 1) multi.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kValue, REG_MULTI_SZ, multi.data(), (DWORD)(multi.size() * sizeof(wchar_t)));
}

Prefs& Get(const std::wstring& key) { return g_prefs[key]; }

const Prefs* Find(const std::wstring& key) {
    auto it = g_prefs.find(key);
    return it == g_prefs.end() ? nullptr : &it->second;
}

void Forget(const std::wstring& key) {
    g_prefs.erase(key);
    if (key == G435Acb::kDeviceKey) g_g435Monitoring.store(G435Monitoring::Unset);
    for (auto& [k, p] : g_prefs)
        if (p.joinTo == key) p.joinTo.clear();  // a connection joined to it stands alone again
}

const std::map<std::wstring, Prefs>& All() { return g_prefs; }

bool SeparateMismatched(const std::map<std::wstring, DeviceKind>& kinds) {
    bool changed = false;
    for (auto& [key, p] : g_prefs) {
        if (p.joinTo.empty()) continue;
        const auto own = kinds.find(key), target = kinds.find(p.joinTo);
        if (own == kinds.end() || target == kinds.end() || CanJoin(own->second, target->second)) continue;
        p.joinTo.clear();
        changed = true;
    }
    return changed;
}

int WarnLevel(const std::wstring& key) {
    const Prefs* p = Find(key);
    return p && p->warn > 0 ? p->warn : 15;
}

bool IsG435AcbDevice(const std::wstring& key) { return _wcsicmp(key.c_str(), G435Acb::kDeviceKey) == 0; }

G435Monitoring GetG435Monitoring() { return g_g435Monitoring.load(); }

bool G435ReadDuringAudio() { return GetG435Monitoring() == G435Monitoring::Continuous; }

void SetG435ReadDuringAudio(bool enabled) {
    Get(G435Acb::kDeviceKey).extra[kG435ReadDuringAudioPref] = enabled ? L"1" : L"0";
    g_g435Monitoring.store(enabled ? G435Monitoring::Continuous : G435Monitoring::Quiet);
}


}  // namespace device_prefs
