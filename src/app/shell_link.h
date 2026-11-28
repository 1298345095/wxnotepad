#pragma once

#include <wx/string.h>
#include <optional>

namespace ShellLinks {
// Windows IShellLink GetPath flags remain a choice of the calling command.
std::optional<wxString> ReadTarget(const wxString& path, unsigned flags);
bool Save(const wxString& path, const wxString& target);
} // namespace ShellLinks
