#pragma once
#ifdef __WXMSW__
#include <optional>
#include <string>
#include <string_view>
#include <windows.h>

// Raw successful first-range data (including empty/NUL), or nullopt for service/API failure.
std::optional<std::string> MapWindowsEls(std::string_view text, const GUID& service);
bool IsElsTransliteration(int command);
std::optional<std::string> MapElsTransliteration(std::string_view text, int command);
#endif
