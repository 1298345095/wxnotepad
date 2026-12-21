#include "settings/environment_expansion.h"
#include <wx/config.h>
#include <wx/utils.h>

#ifdef __WXMSW__
#include <windows.h>
#include <vector>

wxString ExpandWindowsEnvironment(const wxString& value) {
    const auto length = ExpandEnvironmentStringsW(value.wc_str(), nullptr, 0);
    if (!length) return value;
    std::vector<wchar_t> expanded(length);
    const auto written = ExpandEnvironmentStringsW(value.wc_str(), expanded.data(), length);
    return written && written <= length ? wxString(expanded.data()) : value;
}
#endif

namespace {
wxString ExpandPercentVariables(const wxString& value, bool expandDollars) {
    const auto literal = [expandDollars](wxString part) {
        if (!expandDollars || !part.Contains('$')) return part;
#ifdef __WXMSW__
        // wxExpandEnvVars treats a backslash before '$' as an escape.
        // Use the other Windows path separator until wxFileName normalizes it.
        part.Replace("\\$", "/$");
#endif
        return wxExpandEnvVars(part);
    };
    wxString expanded;
    size_t start = 0;
    while (start < value.length()) {
        const auto opening = value.find('%', start);
        if (opening == wxString::npos) break;
        const auto closing = value.find('%', opening + 1);
        if (closing == wxString::npos) break;
        expanded += literal(value.Mid(start, opening - start));
        wxString environment;
        if (wxGetEnv(value.Mid(opening + 1, closing - opening - 1), &environment)) {
            expanded += environment;
            start = closing + 1;
        } else {
            // ExpandEnvironmentStrings reconsiders an unknown pair's closing
            // percent. URI %xx bytes must not hide a later known %NAME% field.
            expanded += '%';
            start = opening + 1;
        }
    }
    return expanded + literal(value.Mid(start));
}
} // namespace

#ifndef __WXMSW__
wxString ExpandWindowsEnvironment(const wxString& value) {
    return ExpandPercentVariables(value, false);
}
#endif

wxString ExpandDirectoryEnvironment(const wxString& value) {
    if (!value.Contains('$')) return ExpandWindowsEnvironment(value);
    return ExpandPercentVariables(value, true);
}
