#pragma once

#include <wx/string.h>
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <optional>

namespace StyleNumbers {
// Original CRTStrToInt and HexStrToInt read a signed prefix with Windows' 32-bit long.
inline std::optional<int> Integer(const wxString& text, int radix = 10) {
    const auto bytes = text.utf8_string();
    char* end = nullptr;
    const long value = std::strtol(bytes.c_str(), &end, radix);
    if (end == bytes.c_str()) return std::nullopt;
    return static_cast<int>(std::clamp(value, static_cast<long>(std::numeric_limits<int>::min()),
                                       static_cast<long>(std::numeric_limits<int>::max())));
}

// The INI palette stores RGB. Only the editor's style messages need BGR.
inline std::optional<unsigned> RGBValue(const wxString& text) {
    if (!text.StartsWith('#')) return std::nullopt;
    const auto value = Integer(text.Mid(1), 16);
    if (!value) return std::nullopt;
    return static_cast<unsigned>(*value) & 0xffffffU;
}
} // namespace StyleNumbers
