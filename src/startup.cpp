// See startup.h.
#include "startup.h"

#include <windows.h>

namespace startup {
namespace {

constexpr wchar_t kValue[] = L"WirelessBattery";  // kept from before the rename, also used by the installer

std::wstring RunKey(const std::wstring& base) { return base + L"\\Run"; }
std::wstring ApprovedKey(const std::wstring& base) { return base + L"\\Explorer\\StartupApproved\\Run"; }

std::wstring Command(const std::wstring& base) {
    wchar_t buf[2048];
    DWORD size = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, RunKey(base).c_str(), kValue, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS ? buf : L"";
}

// Windows keeps 12 bytes per entry; an odd first byte (03) means switched off. No value: on.
bool SwitchedOff(const std::wstring& base) {
    BYTE data[64] = {};
    DWORD size = sizeof(data);
    return RegGetValueW(HKEY_CURRENT_USER, ApprovedKey(base).c_str(), kValue, RRF_RT_REG_BINARY, nullptr, data, &size) == ERROR_SUCCESS &&
           size > 0 && (data[0] & 1);
}

std::wstring Quoted(const std::wstring& exe) { return L"\"" + exe + L"\""; }

bool Write(const std::wstring& exe, const std::wstring& base) {
    const std::wstring v = Quoted(exe);
    return RegSetKeyValueW(HKEY_CURRENT_USER, RunKey(base).c_str(), kValue, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

}  // namespace

bool Enabled(const std::wstring& exe, const std::wstring& base) {
    return _wcsicmp(Command(base).c_str(), Quoted(exe).c_str()) == 0 && !SwitchedOff(base);
}

bool Set(bool on, const std::wstring& exe, const std::wstring& base) {
    if (!on) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey(base).c_str(), kValue);
        return !Enabled(exe, base);
    }
    if (SwitchedOff(base)) RegDeleteKeyValueW(HKEY_CURRENT_USER, ApprovedKey(base).c_str(), kValue);
    return Write(exe, base) && Enabled(exe, base);
}

void Repair(const std::wstring& exe, const std::wstring& base) {
    const std::wstring cmd = Command(base);
    if (cmd.size() < 3 || cmd.front() != L'"' || cmd.back() != L'"') return;
    const std::wstring file = cmd.substr(1, cmd.size() - 2);
    if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    // Only a file that is really gone: a drive that is not there yet at sign-in proves nothing.
    const std::wstring drive = file.substr(0, 3);
    if (GetFileAttributesW(drive.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    Write(exe, base);
}

}  // namespace startup
