#pragma once

#include "settings/original_settings_constants.h"
#include <wx/string.h>
#include <optional>
#include <vector>

namespace RecentFiles {
enum class PathKind { File, Directory };
inline constexpr int MinimumCapacity = OriginalSettingLimits::MinRecentFiles;
int ClampCapacity(long long capacity);
int Compare(const wxString& left, const wxString& right);
inline bool Equal(const wxString& left, const wxString& right) {
    return Compare(left, right) == 0;
}
// Return the old index, or the old list size for a new entry.
std::optional<size_t> Add(std::vector<wxString>& history, const wxString& path, int capacity);
void ClearKeepingCurrent(std::vector<wxString>& history, const wxString& currentPath);
std::optional<wxString> RemoveAt(std::vector<wxString>& history, size_t index);
wxString ExpandPath(wxString path, PathKind kind = PathKind::File);
wxString PortablePath(const wxString& path, bool relative, bool portableDocuments, PathKind kind = PathKind::File);
} // namespace RecentFiles
