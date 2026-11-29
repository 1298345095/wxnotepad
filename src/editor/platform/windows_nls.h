// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <windows.h>

namespace WindowsNls {
inline std::optional<std::wstring> Map(std::wstring_view text, DWORD flags) {
    const int length = static_cast<int>(text.size());
    const int count =
        LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, text.data(), length, nullptr, 0, nullptr, nullptr, 0);
    if (!count) return std::nullopt;
    std::wstring output(count, L'\0');
    if (!LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, text.data(), length, output.data(), count, nullptr, nullptr, 0))
        return std::nullopt;
    return output;
}
} // namespace WindowsNls
