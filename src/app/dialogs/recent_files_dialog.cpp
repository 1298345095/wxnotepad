#include "app/dialogs/recent_files_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include "app/localization.h"
#include <wx/translation.h>
#include "settings/recent_files.h"
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/valtext.h>
#include <wx/filefn.h>
#include <wx/msgdlg.h>
#include <algorithm>
#include <cwchar>

namespace {
constexpr int DialogPaddingDip = 10;
} // namespace

RecentFilesDialog::RecentFilesDialog(wxWindow* parent, OriginalSettings& preferences,
                                     std::function<void()> clearHistory, std::function<void(size_t)> removeHistory)
    : wxDialog(parent, wxID_ANY, _("Recent Files"), wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      preferences_(preferences), removeHistory_(std::move(removeHistory)) {
    auto* layout = new wxBoxSizer(wxVERTICAL);
    files_ = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(620, 280)),
                            wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_NO_HEADER);
    files_->SetLayoutDirection(preferences.windowLayoutRTL ? wxLayout_RightToLeft : wxLayout_LeftToRight);
#ifdef __WXGTK__
    // wxGTK's generic list creates its drawing/input children before the
    // direction changes. They must share the list's native coordinates.
    for (auto* child : files_->GetChildren())
        child->SetLayoutDirection(files_->GetLayoutDirection());
#endif
    files_->SetName("Recent files");
    AppLocalization::SetAccessibleName(*files_, _("Recent files"));
    files_->InsertColumn(0, _("File"));
    layout->Add(files_, 1, wxEXPAND | wxALL, FromDIP(DialogPaddingDip));
    remember_ = new wxCheckBox(this, wxID_ANY, _("&Remember recent files on exit"));
    remember_->SetName("Remember recent files");
    remember_->SetValue(preferences_.saveRecentFiles);
    auto history = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
    history->Add(remember_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(DialogPaddingDip));
    history->AddStretchSpacer();
    auto* clear = new wxButton(this, wxID_CLEAR, _("Clear History"));
    history->Add(clear);
    layout->Add(history.release(), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(DialogPaddingDip));
    clear->Bind(wxEVT_BUTTON, [this, clearHistory = std::move(clearHistory)](wxCommandEvent&) {
        clearHistory();
        RefreshFiles();
    });
    auto* count = new wxBoxSizer(wxHORIZONTAL);
    count->Add(new wxStaticText(this, wxID_ANY, _("Maximum recent &files:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
               FromDIP(8));
    capacity_ = new wxTextCtrl(this, wxID_ANY, wxString::Format("%d", preferences_.maxRecentFiles), wxDefaultPosition,
                               FromDIP(wxSize(90, -1)), 0, wxTextValidator(wxFILTER_DIGITS));
    capacity_->SetName("Recent file capacity");
    AppLocalization::SetAccessibleName(*capacity_, _("Maximum recent files"));
    count->Add(capacity_);
    count->AddStretchSpacer(1);
    count->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxLEFT, FromDIP(DialogPaddingDip));
    layout->Add(count, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(DialogPaddingDip));
    DialogLayout::Fit(*this, layout, DialogLayout::Resize::Both);
    RefreshFiles();
    files_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { FindWindow(wxID_OK)->Enable(true); });
    files_->Bind(wxEVT_LIST_ITEM_DESELECTED,
                 [this](wxListEvent&) { FindWindow(wxID_OK)->Enable(files_->GetSelectedItemCount() != 0); });
    files_->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent&) { Accept(); });
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Accept(); }, wxID_OK);
    CentreOnParent();
}

void RecentFilesDialog::RefreshFiles() {
    files_->DeleteAllItems();
    // Keep the full paths behind these rows. wxMSW can truncate long item
    // text and the live history can change independently of this view.
    displayedFiles_ = preferences_.recentFiles;
    for (size_t index = 0; index < displayedFiles_.size(); ++index)
        files_->InsertItem(static_cast<long>(index), displayedFiles_[index]);
    files_->SetColumnWidth(0, wxLIST_AUTOSIZE);
    if (files_->GetItemCount()) files_->SetItemState(0, wxLIST_STATE_FOCUSED, wxLIST_STATE_FOCUSED);
    FindWindow(wxID_OK)->Enable(false);
}

void RecentFilesDialog::Accept() {
    const long selected = files_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (selected < 0) return;
    const auto index = static_cast<size_t>(selected);
    if (index >= displayedFiles_.size()) return;
    const auto path = displayedFiles_[index];
    if (wxFileExists(path)) {
        selectedPath_ = path;
        EndModal(wxID_OK);
        return;
    }
    wxMessageDialog question(this, _("No access to the selected file!\nWould you like to remove it from the list?"),
                             _("Remove recent file?"), wxYES_NO | wxICON_WARNING);
    if (question.ShowModal() == wxID_YES) {
        // Another file may have moved to the front while the question was open.
        const auto& files = preferences_.recentFiles;
        const auto item = std::ranges::find_if(files, [&](const auto& file) { return RecentFiles::Equal(file, path); });
        if (item != files.end()) removeHistory_(static_cast<size_t>(item - files.begin()));
        RefreshFiles();
    }
}

std::optional<wxString> RecentFilesDialog::Choose() {
    selectedPath_.reset();
    const int choice = ShowModal();
    // Pinned FileMRUDlgProc applies options on destruction, even after Cancel.
    preferences_.saveRecentFiles = remember_->GetValue();
    const auto capacity = std::wcstoll(capacity_->GetValue().wc_str(), nullptr, 10);
    preferences_.maxRecentFiles = RecentFiles::ClampCapacity(capacity);
    return choice == wxID_OK ? selectedPath_ : std::nullopt;
}
