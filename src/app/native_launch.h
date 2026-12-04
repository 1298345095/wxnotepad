#pragma once

#include <wx/string.h>
#include <wx/modalhook.h>
#include <vector>

namespace NativeLaunch {
bool SpawnArguments(const std::vector<wxString>& arguments, const wxString& workingDirectory, wxString& error,
                    bool waitForStartupClipboard = false);

// A multi-file Wayland importer releases its dispatcher after its own native
// clipboard read. No clipboard payload crosses this process handoff.
class StartupClipboardCapture final : private wxModalDialogHook {
public:
    StartupClipboardCapture();
    ~StartupClipboardCapture();
    StartupClipboardCapture(const StartupClipboardCapture&) = delete;
    StartupClipboardCapture& operator=(const StartupClipboardCapture&) = delete;
    void Complete();
    bool DeferredForDialog() const { return deferredForDialog_; }

private:
    int Enter(wxDialog* dialog) override;
    int descriptor_ = -1;
    unsigned long modalActivationHook_ = 0;
    bool deferredForDialog_ = false;
};
} // namespace NativeLaunch
