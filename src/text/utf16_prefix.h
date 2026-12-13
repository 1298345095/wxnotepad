#pragma once

#include <wx/string.h>
#include <cstddef>

namespace Utf16 {
// Match an original WCHAR buffer truncated before conversion to Unicode text.
// A supplementary character split by the limit leaves one replacement character.
inline wxString Prefix(const wxString& text, size_t maxUnits) {
    wxString prefix;
    size_t units = 0;
    for (const wxUniChar character : text) {
        if (units == maxUnits) return prefix;
        const auto value = character.GetValue();
        const size_t count = character.IsSupplementary() ? 2 : 1;
        // wxString iterates UTF-16 units on Windows. A native profile read
        // may already have stopped after the high surrogate.
        const bool highSurrogate = value >= 0xd800 && value <= 0xdbff;
        if (count > maxUnits - units || (highSurrogate && maxUnits - units == 1)) {
            prefix += wxUniChar(0xfffd);
            break;
        }
        prefix += character;
        units += count;
    }
    return prefix;
}
} // namespace Utf16
