// "Start with Windows": an entry that Windows has switched off, and one whose file is gone.
#undef NDEBUG
#include <windows.h>

#include <cassert>
#include <cstdio>
#include <string>

#include "../src/startup.h"

int main() {
    const std::wstring base = L"Software\\BatteryHubStartupTest" + std::to_wstring(GetCurrentProcessId());
    const std::wstring run = base + L"\\Run", approved = base + L"\\Explorer\\StartupApproved\\Run";
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const std::wstring exe = self, gone = exe + L".moved.exe";
    const auto mark = [&](BYTE first) {
        const BYTE b[12] = { first, 0, 0, 0, 100, 2, 217, 169, 173, 129, 221, 1 };
        assert(RegSetKeyValueW(HKEY_CURRENT_USER, approved.c_str(), L"WirelessBattery", REG_BINARY, b, sizeof(b)) == ERROR_SUCCESS);
    };

    assert(!startup::Enabled(exe, base));
    assert(startup::Set(true, exe, base) && startup::Enabled(exe, base));
    mark(2);  // on in Windows' list
    assert(startup::Enabled(exe, base));
    mark(3);  // switched off in Task Manager or Settings: it would not start, so it is not shown as on
    assert(!startup::Enabled(exe, base));
    startup::Repair(exe, base);
    assert(!startup::Enabled(exe, base));  // that choice stays
    assert(startup::Set(true, exe, base) && startup::Enabled(exe, base));  // until it is turned on again in the app
    assert(startup::Set(false, exe, base) && !startup::Enabled(exe, base));
    startup::Repair(exe, base);
    assert(!startup::Enabled(exe, base));  // off stays off

    assert(startup::Set(true, gone, base) && !startup::Enabled(exe, base));
    startup::Repair(exe, base);  // the app was moved
    assert(startup::Enabled(exe, base));
    wchar_t other[MAX_PATH] = {};
    GetSystemDirectoryW(other, MAX_PATH);
    const std::wstring copy = std::wstring(other) + L"\\notepad.exe";
    assert(startup::Set(true, copy, base));
    startup::Repair(exe, base);  // another copy that is still there keeps its entry
    assert(startup::Enabled(copy, base));

    RegDeleteTreeW(HKEY_CURRENT_USER, base.c_str());
    std::puts("startup_test: ok");
}
