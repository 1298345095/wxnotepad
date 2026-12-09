#pragma once

#include <wx/string.h>
class wxWindow;

// Open a local file or URI through its native desktop association.
bool LaunchDesktopTarget(const wxWindow& parent, const wxString& target, const wxString& workingDirectory,
                         wxString& error);
#ifdef __WXGTK__
enum class FileManagerAction { ShowItems, ShowItemProperties };
bool RequestFileManager(FileManagerAction action, const wxString& path, wxString& error);
struct _GAppInfo;
bool LaunchDesktopApplication(_GAppInfo* application, const wxString& target, const wxString& workingDirectory,
                              wxString& error);
#endif
