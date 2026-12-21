#pragma once

#include <string_view>

// INI fields must survive both NUL-terminated profile APIs and conversion
// between UTF-16 and Unicode. On Windows the converter can copy lone surrogates.
inline bool IsValidIniText(std::wstring_view text) {
    bool needsLowSurrogate = false;
    for (const auto ch : text) {
        const auto value = static_cast<unsigned>(ch);
        if (!value || value > 0x10ffff) return false;
        const bool lowSurrogate = value >= 0xdc00 && value <= 0xdfff;
        if (lowSurrogate != needsLowSurrogate) return false;
        const bool highSurrogate = value >= 0xd800 && value <= 0xdbff;
        if (highSurrogate && sizeof(wchar_t) != 2) return false;
        needsLowSurrogate = highSurrogate;
    }
    return !needsLowSurrogate;
}
