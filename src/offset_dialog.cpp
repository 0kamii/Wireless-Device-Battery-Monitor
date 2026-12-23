#include "offset_dialog.h"
#include "i18n.h"
#include "krispy_win.h"

#include <cwchar>
#include <string>

namespace {
// Whole number in range, optional leading minus; anything else is rejected.
bool ParseOffset(const wchar_t* text, int& out) {
    while (*text == L' ') text++;
    if (!*text) return false;
    wchar_t* end = nullptr;
    long v = wcstol(text, &end, 10);
    while (end && *end == L' ') end++;
    if (!end || *end || v < kMinTaskbarOffset || v > kMaxTaskbarOffset) return false;
    out = (int)v;
    return true;
}
}  // namespace

bool PromptTaskbarOffset(HWND owner, int current, int& result) {
    std::wstring text;
    if (!kwin::Prompt(owner, T(L"Position on the taskbar"), T(L"Pixels from the notification area (negative moves it closer):"),
                      std::to_wstring(current), 6, [](const std::wstring& value) -> std::wstring {
                          int px = 0;
                          if (ParseOffset(value.c_str(), px)) return L"";
                          return TF(L"Enter a whole number from {min} to {max}.",
                                    { { L"min", std::to_wstring(kMinTaskbarOffset) }, { L"max", std::to_wstring(kMaxTaskbarOffset) } });
                      }, text))
        return false;
    return ParseOffset(text.c_str(), result);
}
