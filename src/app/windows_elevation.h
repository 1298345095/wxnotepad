#pragma once

#include <wx/defs.h>
#ifdef __WXMSW__
#include <wx/string.h>
#include <vector>
class wxWindow;

namespace WindowsElevation {
bool IsElevated();
enum class Result { Ready, Cancelled, Failed };
// The UAC prompt precedes the child-startup budget. Ready means the actual
// elevated child has loaded and presented its document, not just been spawned.
Result Launch(wxWindow& owner, std::vector<wxString> arguments, const wxString& directory, wxString& error);
bool AcknowledgeReady(const wxString& eventName);
} // namespace WindowsElevation
#endif
