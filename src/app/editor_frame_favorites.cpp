#include "app/editor_frame.h"
#include "app/dialogs/document_dialogs.h"
#include "app/dialogs/file_favorites_dialog.h"
#include "app/file_favorites.h"
#include "app/desktop_launch.h"
#include "settings/settings_store.h"
#include <wx/filefn.h>
#include <wx/menu.h>
#include <memory>
#include <wx/msgdlg.h>
#include <wx/translation.h>

void EditorFrame::AppendFileFavorites(wxMenu* file) {
    auto favorites = std::make_unique<wxMenu>();
    const int open = wxWindow::NewControlId();
    const int add = wxWindow::NewControlId();
    const int manage = wxWindow::NewControlId();
    favorites->Append(open, _("&Open Favorites...\tAlt+I"));
    favorites->Append(add, _("&Add Current File...\tAlt+K"));
    favorites->Append(manage, _("&Manage...\tAlt+F9"));
    file->AppendSubMenu(favorites.get(), _("&Favorites"));
    favorites.release();
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { event.Enable(!document_.Path().empty()); }, add);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OpenFileFavorites(); }, open);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { AddFileFavorite(); }, add);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { ManageFileFavorites(); }, manage);
}

void EditorFrame::ManageFileFavorites() {
    const auto directory = FileFavorites::Directory(Preferences().favoritesDirectory);
    wxString error;
    if (!LaunchDesktopTarget(*this, directory, directory, error))
        wxMessageBox(_("Could not open the favorites directory."), _("Favorites"), wxOK | wxICON_ERROR, this);
}

void EditorFrame::AddFileFavorite() {
    const auto path = document_.Path();
    if (path.empty()) return;
    const auto name = NameFileFavorite(this, FileFavorites::DefaultName(path));
    if (!name || path != document_.Path()) return;
    const auto directory = FileFavorites::Directory(Preferences().favoritesDirectory);
    const auto error = FileFavorites::Add(directory, *name, path);
    if (!error.empty())
        wxMessageBox(error, _("Add to Favorites"), wxOK | wxICON_ERROR, this);
    else
        wxMessageBox(_("The favorite was added successfully."), _("Add to Favorites"), wxOK | wxICON_INFORMATION, this);
}

void EditorFrame::OpenFileFavorites() {
    const auto target = document_.CapturePromptTarget();
    auto& preferences = Preferences();
    auto selected = ChooseFileFavorite(this, preferences.favoritesDirectory, preferences.windowLayoutRTL);
    if (!selected || target != document_.CapturePromptTarget()) return;
    if (wxDirExists(*selected)) {
        OpenFileDialog dialog(this, document_.Language(), document_.Path(), preferences.favoriteSchemes,
                              preferences.schemeExtensions);
        dialog.SetDirectory(*selected);
        selected = dialog.Choose();
        if (!selected || target != document_.CapturePromptTarget()) return;
    }
    OpenResult result;
    if (wxFileExists(*selected)) {
        result = Open(selected);
    } else {
        // A missing target cannot use Open's read-before-confirm path. A cancelled
        // save must not create the file, and Save As may itself create it.
        const auto sourceGuard = document_.ProtectLoadSource(*selected);
        if (!ConfirmDiscardChanges(_("Save changes to %s before opening another file?"))) return;
        const auto approved = document_.CapturePromptTarget();
        if (!wxFileExists(*selected) && ConfirmCreateMissingFile(this, *selected) != MissingFileResult::Created) return;
        if (approved != document_.CapturePromptTarget()) return;
        result = LoadFile(DocumentLoad::Open{selected});
    }
    if (result.status == OpenStatus::Failed)
        wxMessageBox(result.error, _("Could not open file"), wxOK | wxICON_ERROR, this);
}
