#pragma once
#include <windows.h>
#include <string>

// The flag shown next to a language in the Language menu ("de", "pt-BR", "en", ...), or nullptr when there is
// none (a language file the user added). The bitmap is cached and owned here: do not delete it.
HBITMAP LanguageFlag(const std::wstring& code);
