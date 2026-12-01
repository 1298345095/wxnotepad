#pragma once
#ifdef __WXMSW__
#include <optional>
#include <string>
#include <string_view>
#include <windows.h>

// Local Windows ELS service; no alternate engine is selected on failure.
std::optional<std::string> MapWindowsEls(std::string_view text, const GUID& service);
#endif
