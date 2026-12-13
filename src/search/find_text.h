#pragma once

#include <wx/string.h>

struct EscapedFindText {
    wxString text;
    bool controls = false;
};

struct FindEscapeOptions {
    bool preserveEscapes = false;
    bool regexPattern = false;
};

// Adapted from pinned Notepad4 89b8b36 Helpers.cpp::AddBackslashW.
// See licenses/Notepad4.txt. Plain backslashes are doubled only if a control
// character also needs escaping; regex punctuation is deliberately unchanged.
inline EscapedFindText EscapeFindText(const wxString& input, FindEscapeOptions options) {
    const auto text = input.BeforeFirst(wxUniChar(0));
    EscapedFindText result;
    bool unpairedSlash = false;
    for (const auto value : text) {
        const auto ch = value.GetValue();
        // Submitted expressions already contain escapes. Only an
        // odd trailing slash would swallow the escape for a following control.
        if (unpairedSlash && (ch < ' ' || ch == 0x7f)) result.text += '\\';
        unpairedSlash = options.preserveEscapes && ch == '\\' && !unpairedSlash;
        // In Boost patterns \b is a word boundary and \v matches vertical whitespace.
        const bool useHex = options.regexPattern && (ch == '\b' || ch == '\v');
        if (!useHex && ch >= '\a' && ch <= '\r') {
            result.text += '\\';
            result.text += "abtnvfr"[ch - '\a'];
            result.controls = true;
        } else if (ch == 0x1b) {
            result.text += "\\e";
            result.controls = true;
        } else if (ch < ' ' || ch == 0x7f) {
            result.text += wxString::Format("\\x%02X", ch);
            result.controls = true;
        } else {
            result.text += value;
            if (!options.preserveEscapes && ch == '\\') result.text += value;
        }
    }
    if (!result.controls) result.text = text;
    return result;
}
