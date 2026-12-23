#pragma once
// "Start with Windows" for the installed and portable app: the Run key, and the list where Windows (Task Manager,
// Settings > Apps > Startup) switches entries off. An entry that is off there never starts, whatever Run says.
#include <string>

namespace startup {

// Where both keys live, under HKEY_CURRENT_USER. Tests use their own.
constexpr wchar_t kBase[] = L"Software\\Microsoft\\Windows\\CurrentVersion";

// True when Windows will start `exe` at sign-in.
bool Enabled(const std::wstring& exe, const std::wstring& base = kBase);
// Turning it on also undoes a switch-off in Windows' own list. False when Windows did not take the change.
bool Set(bool on, const std::wstring& exe, const std::wstring& base = kBase);
// An entry whose file is gone (a portable copy that was moved) starts `exe` from now on. An entry that starts
// another existing copy, and a switch-off in Windows, stay as they are.
void Repair(const std::wstring& exe, const std::wstring& base = kBase);

}  // namespace startup
