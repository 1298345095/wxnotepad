#pragma once

#include <wx/string.h>

// Match ASCII identifiers independently of the user's LC_CTYPE (notably Turkish I).
inline wxString LowerAscii(wxString text) {
    for (size_t index = 0; index < text.length(); ++index) {
        const auto ch = text[index].GetValue();
        if (ch >= 'A' && ch <= 'Z') text[index] = ch + ('a' - 'A');
    }
    return text;
}
