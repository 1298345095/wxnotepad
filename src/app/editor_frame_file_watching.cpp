#include "app/editor_frame.h"
#include "app/dialogs/document_dialogs.h"
#include "editor/editor_control.h"
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/translation.h>

void EditorFrame::SetFileWatchingOptions(const FileWatchingOptions& options) {
    fileWatchingOptions_ = options;
    fileChangeMonitor_.Reconfigure(document_.Path(), fileWatchingOptions_);
}

void EditorFrame::RefreshFileWatching() {
    fileChangeMonitor_.Refresh(document_.Path(), fileWatchingOptions_);
}

void EditorFrame::ShowFileChangeNotificationOptions() {
    if (const auto options = ChooseFileWatchingOptions(this, fileWatchingOptions_)) SetFileWatchingOptions(*options);
}

FileChangeMonitor::Decision EditorFrame::HandleFileChange() {
    using enum FileChangeMonitor::Decision;
    const auto target = document_.CapturePromptTarget();
    if (wxFileName::FileExists(document_.Path())) {
        const bool automatic = fileWatchingOptions_.mode == FileWatchingMode::AutoReload;
        if ((automatic && !document_.IsModified()) ||
            wxMessageBox(_("The current file has been modified by an external program. Reload?"),
                         _("File Change Notification"), wxYES_NO | wxICON_WARNING, this) == wxYES) {
            if (target != document_.CapturePromptTarget()) return Continue;
            const bool followEnd = automatic && ((fileWatchingOptions_.flags & FileWatchingOption_KeepAtEnd) ||
                                                 editor_->Send(Scintilla::Message::LineFromPosition,
                                                               editor_->Send(Scintilla::Message::GetCurrentPos)) +
                                                         1 ==
                                                     editor_->Send(Scintilla::Message::GetLineCount));
            const auto result = ReloadCurrentFile(followEnd);
            if (result.status == OpenStatus::Opened) return Reloaded;
            if (result.status == OpenStatus::Failed)
                wxMessageBox(result.error, _("Could not open file"), wxOK | wxICON_ERROR, this);
        }
    } else {
        const int choice = wxMessageBox(_("The current file has been deleted. Save now?"),
                                        _("File Change Notification"), wxYES_NO | wxCANCEL | wxICON_WARNING, this);
        if (target.path != document_.Path()) return Continue;
        if (choice == wxCANCEL) return Stop;
        if (choice == wxYES) {
            if (target != document_.CapturePromptTarget()) return Continue;
            // A restored file needs a separate reload decision. The final commit
            // also enforces creation only, including across a loss confirmation.
            if (wxFileName::FileExists(document_.Path())) return Continue;
            const auto result =
                FinishSave(document_.Save([this] { return ConfirmEncodingLoss(); }, SaveTimeMode::Current,
                                          DocumentFiles::SaveDisposition::CreateNew),
                           SaveAction::Current);
            if (result.status == SaveStatus::Failed)
                wxMessageBox(result.error, _("Could not save file"), wxOK | wxICON_ERROR, this);
        }
    }
    return Continue;
}
