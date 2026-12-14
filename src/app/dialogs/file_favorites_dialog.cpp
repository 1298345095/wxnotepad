#include "app/dialogs/file_favorites_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include <utility>
#include "app/file_favorites.h"
#include "app/localization.h"
#include <wx/dir.h>
#include <wx/dirdlg.h>
#include <wx/filename.h>
#include <wx/listctrl.h>
#include <wx/msgdlg.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/translation.h>
#include <algorithm>
#include <vector>

std::optional<wxString> NameFileFavorite(wxWindow* parent, const wxString& initialName) {
    wxDialog dialog(parent, wxID_ANY, _("Add to Favorites"), wxDefaultPosition, wxDefaultSize,
                    DialogLayout::Style(DialogLayout::Resize::Horizontal));
    auto layout = std::make_unique<wxBoxSizer>(wxVERTICAL);
    layout->Add(new wxStaticText(&dialog, wxID_ANY, _("Enter the name for the new favorites item:")), 0,
                wxEXPAND | wxALL, dialog.FromDIP(DialogLayout::MarginDip));
    auto* name = new wxTextCtrl(&dialog, wxID_ANY, initialName, wxDefaultPosition, dialog.FromDIP(wxSize(420, -1)));
    name->SetName("Favorite name");
    AppLocalization::SetAccessibleName(*name, _("Favorite name"));
    layout->Add(name, 0, wxEXPAND | wxLEFT | wxRIGHT, dialog.FromDIP(DialogLayout::MarginDip));
    layout->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALIGN_RIGHT | wxALL,
                dialog.FromDIP(DialogLayout::MarginDip));
    name->Bind(wxEVT_TEXT, [&dialog, name](wxCommandEvent&) { dialog.FindWindow(wxID_OK)->Enable(!name->IsEmpty()); });
    dialog.FindWindow(wxID_OK)->Enable(!initialName.empty());
    DialogLayout::Fit(dialog, std::move(layout), DialogLayout::Resize::Horizontal);
    name->SetSelection(-1, -1);
    name->SetFocus();
    dialog.CentreOnParent();
    if (dialog.ShowModal() != wxID_OK) return {};
    return name->GetValue();
}

std::optional<wxString> ChooseFileFavorite(wxWindow* parent, wxString& directory, bool windowLayoutRTL) {
    wxDialog dialog(parent, wxID_ANY, _("Favorites"), wxDefaultPosition, wxDefaultSize,
                    DialogLayout::Style(DialogLayout::Resize::Both));
    auto layout = std::make_unique<wxBoxSizer>(wxVERTICAL);
    auto* files = new wxListCtrl(&dialog, wxID_ANY, wxDefaultPosition, dialog.FromDIP(wxSize(520, 260)),
                                 wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_NO_HEADER);
    files->SetLayoutDirection(windowLayoutRTL ? wxLayout_RightToLeft : wxLayout_LeftToRight);
#ifdef __WXGTK__
    // Keep the generic list's existing drawing/input children in its coordinates.
    for (auto* child : files->GetChildren())
        child->SetLayoutDirection(files->GetLayoutDirection());
#endif
    files->SetName("File favorites");
    AppLocalization::SetAccessibleName(*files, _("File favorites"));
    files->InsertColumn(0, _("Name"));
    struct Entry {
        wxString path;
        wxString label;
    };
    std::vector<Entry> entries;
    const auto refresh = [&dialog, &directory, &entries, files] {
        files->DeleteAllItems();
        entries.clear();
        const auto root = FileFavorites::Directory(directory);
        wxDir folder(root);
        if (folder.IsOpened()) {
            wxString name;
            for (bool found = folder.GetFirst(&name); found; found = folder.GetNext(&name)) {
                const auto path = wxFileName(root, name).GetFullPath();
                // Display names can require a filesystem lookup. Keep them stable while sorting.
                entries.push_back({path, FileFavorites::DisplayName(path)});
            }
        } else {
            wxMessageBox(_("Could not read the favorites directory."), _("Favorites"), wxOK | wxICON_ERROR, &dialog);
        }
        std::sort(entries.begin(), entries.end(),
                  [](const auto& left, const auto& right) { return left.label.CmpNoCase(right.label) < 0; });
        for (const auto& entry : entries)
            files->InsertItem(files->GetItemCount(), entry.label);
        files->SetColumnWidth(0, wxLIST_AUTOSIZE);
        if (files->GetItemCount()) files->SetItemState(0, wxLIST_STATE_FOCUSED, wxLIST_STATE_FOCUSED);
        dialog.FindWindow(wxID_OK)->Enable(false);
    };
    layout->Add(files, 1, wxEXPAND | wxALL, dialog.FromDIP(DialogLayout::MarginDip));
    auto* directoryButton = new wxButton(&dialog, wxID_ANY, _("Choose favorites &directory..."));
    directoryButton->SetName("Favorites directory");
    layout->Add(directoryButton, 0, wxLEFT | wxRIGHT | wxBOTTOM, dialog.FromDIP(DialogLayout::MarginDip));
    directoryButton->Bind(wxEVT_BUTTON, [&dialog, &directory, &refresh](wxCommandEvent&) {
        wxDirDialog choose(&dialog, _("Choose favorites directory"), FileFavorites::Directory(directory),
                           wxDD_DIR_MUST_EXIST);
        if (choose.ShowModal() == wxID_OK) {
            directory = choose.GetPath();
            refresh();
        }
    });
    layout->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALIGN_RIGHT | wxALL,
                dialog.FromDIP(DialogLayout::MarginDip));
    std::optional<wxString> selected;
    const auto accept = [&dialog, &entries, &selected, files] {
        const auto index = files->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
        if (index < 0) return;
        selected = FileFavorites::Resolve(entries[static_cast<size_t>(index)].path);
        if (!selected) {
            wxMessageBox(_("Could not resolve the favorite. The link may be damaged or unsupported."), _("Favorites"),
                         wxOK | wxICON_ERROR, &dialog);
            return;
        }
        dialog.EndModal(wxID_OK);
    };
    files->Bind(wxEVT_LIST_ITEM_SELECTED, [&dialog](wxListEvent&) { dialog.FindWindow(wxID_OK)->Enable(true); });
    files->Bind(wxEVT_LIST_ITEM_DESELECTED, [&dialog, files](wxListEvent&) {
        dialog.FindWindow(wxID_OK)->Enable(files->GetSelectedItemCount() != 0);
    });
    files->Bind(wxEVT_LIST_ITEM_ACTIVATED, [&accept](wxListEvent&) { accept(); });
    dialog.Bind(wxEVT_BUTTON, [&accept](wxCommandEvent&) { accept(); }, wxID_OK);
    DialogLayout::Fit(dialog, std::move(layout), DialogLayout::Resize::Both);
    refresh();
    files->SetFocus();
    dialog.CentreOnParent();
    if (dialog.ShowModal() != wxID_OK) return {};
    return selected;
}
