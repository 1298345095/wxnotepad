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
        const size_t count = character.GetValue() >= 0x10000 ? 2 : 1;
        if (units + count > maxUnits) {
            prefix += wxUniChar(0xfffd);
            break;
        }
        prefix += character;
        units += count;
    }
    return prefix;
}
} // namespace Utf16
