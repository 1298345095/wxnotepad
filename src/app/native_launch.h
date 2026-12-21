#pragma once

#include <wx/string.h>
#include <wx/modalhook.h>
#include <vector>

namespace NativeLaunch {
#ifdef __WXMSW__
wxString QuoteWindowsArgument(const wxString& value);
#endif
bool SpawnArguments(const std::vector<wxString>& arguments, const wxString& workingDirectory, wxString& error,
                    int startupClipboardDescriptor = -1);

// Multi-file Wayland children load independently, then share an anonymous
// native record lock only while presenting/capturing their own clipboard offer.
class StartupClipboardCapture final : private wxModalDialogHook {
public:
    StartupClipboardCapture();
    ~StartupClipboardCapture();
    StartupClipboardCapture(const StartupClipboardCapture&) = delete;
    StartupClipboardCapture& operator=(const StartupClipboardCapture&) = delete;
    bool CreateGroup();
    bool Acquire();
    void Complete();
    int Descriptor() const { return descriptor_; }
    const wxString& Error() const { return error_; }
    bool DeferredForDialog() const { return deferredForDialog_; }

private:
    int Enter(wxDialog* dialog) override;
    void Release();
    int descriptor_ = -1;
    unsigned long modalActivationHook_ = 0;
    bool deferredForDialog_ = false;
    bool locked_ = false;
    wxString error_;
};
} // namespace NativeLaunch
