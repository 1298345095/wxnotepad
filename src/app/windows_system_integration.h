#pragma once
#include <wx/string.h>
class wxWindow;
namespace WindowsSystemIntegration {
// Windows-only system integration; callers initialize before presenting a window.
void Initialize(const wxString& configuration);
void RecordRecentFile(const wxString& path);
void ShowDialog(wxWindow* parent, const wxString& configuration);
} // namespace WindowsSystemIntegration
