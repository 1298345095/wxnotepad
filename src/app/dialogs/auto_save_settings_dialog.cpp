#include "app/dialogs/auto_save_settings_dialog.h"
#include "app/dialogs/dialog_layout.h"
#include "app/localization.h"
#include "document/backup_file.h"
#include "settings/auto_save_options.h"
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <clocale>
#include <cmath>
#include <cwchar>
#include <limits>

bool ShowAutoSaveSettingsDialog(wxWindow* parent, AutoSaveOptions& options) {
    // TRANSLATORS: IDD_AUTOSAVE title; this dialog configures periodic backup copies.
    wxDialog dialog(parent, wxID_ANY, _("AutoSave Settings"));
    auto* layout = new wxBoxSizer(wxVERTICAL);
    // TRANSLATORS: IDD_AUTOSAVE IDC_AUTOSAVE_ENABLE checkbox; enable timed backup copies.
    auto* enabled = new wxCheckBox(&dialog, wxID_ANY, _("Enable &periodic backup."));
    enabled->SetName("Periodic backup");
    enabled->SetValue(options.flags & AutoSaveOption::Periodic);
    layout->Add(enabled, 0, wxALL, dialog.FromDIP(10));
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    // TRANSLATORS: IDD_AUTOSAVE IDC_AUTOSAVE_PERIOD label; the numeric interval is measured in seconds.
    row->Add(new wxStaticText(&dialog, wxID_ANY, _("Backup period (in &seconds):")), 0,
             wxALIGN_CENTER_VERTICAL | wxRIGHT, dialog.FromDIP(10));
    const auto period = options.periodMilliseconds;
    const auto text = period % 1000 ? wxString::Format("%u.%03u", period / 1000, period % 1000)
                                    : wxString::Format("%u.0", period / 1000);
    auto* input = new wxTextCtrl(&dialog, wxID_ANY, text);
    input->SetName("AutoSave period");
    // TRANSLATORS: IDD_AUTOSAVE IDC_AUTOSAVE_PERIOD accessible input name; units are seconds.
    AppLocalization::SetAccessibleName(*input, _("Backup period in seconds"));
    input->SetMaxLength(31);
    row->Add(input, 1);
    layout->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dialog.FromDIP(10));
    // TRANSLATORS: IDD_AUTOSAVE IDC_AUTOSAVE_MANUALLYDELETE checkbox; retain old backups for manual deletion.
    auto* retain = new wxCheckBox(&dialog, wxID_ANY, _("&Manually delete backups."));
    retain->SetName("Manually delete backups");
    retain->SetValue(options.flags & AutoSaveOption::ManuallyDelete);
    layout->Add(retain, 0, wxLEFT | wxRIGHT | wxBOTTOM, dialog.FromDIP(10));
    // TRANSLATORS: IDD_AUTOSAVE IDC_AUTOSAVE_OPENFOLDER button; open the backup directory in the file manager.
    auto* folder = new wxButton(&dialog, wxID_ANY, _("Open &Folder"));
    folder->SetName("Open backup folder");
    folder->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
        const auto path = DocumentBackups::EnsureDirectory();
        if (!path.empty()) wxLaunchDefaultApplication(path);
    });
    auto footer = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
    footer->Add(folder, 0, wxRIGHT, dialog.FromDIP(10));
    footer->AddStretchSpacer();
    footer->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL));
    layout->Add(footer.release(), 0, wxEXPAND | wxALL, dialog.FromDIP(10));
    DialogLayout::Fit(dialog, layout);
    dialog.CentreOnParent();
    dialog.Bind(
        wxEVT_BUTTON,
        [&dialog, enabled, retain, input, text, &options](wxCommandEvent&) {
            // Re-parsing displayed milliseconds can round down or reject a
            // stored signed INI value when only a checkbox changed.
            if (auto value = input->GetValue(); value != text) {
                // The field displays a dot. Accept it alongside the decimal
                // separator that wcstof expects from the current numeric locale.
                const wxString decimal(std::localeconv()->decimal_point, wxConvLibc);
                if (!decimal.empty() && decimal != ".") value.Replace(".", decimal);
                // Original StrToFloat/wcstof accepts a numeric prefix and converts using
                // float precision before truncating milliseconds to a signed int.
                const float seconds = std::wcstof(value.wc_str(), nullptr);
                const float milliseconds = seconds * 1000;
                if (!std::isfinite(milliseconds) ||
                    static_cast<double>(milliseconds) < std::numeric_limits<int32_t>::min() ||
                    static_cast<double>(milliseconds) > std::numeric_limits<int32_t>::max()) {
                    input->SetFocus();
                    input->SelectAll();
                    return;
                }
                options.periodMilliseconds = static_cast<uint32_t>(static_cast<int32_t>(milliseconds));
            }
            options.flags &= ~(AutoSaveOption::Periodic | AutoSaveOption::ManuallyDelete);
            if (enabled->GetValue()) options.flags |= AutoSaveOption::Periodic;
            if (retain->GetValue()) options.flags |= AutoSaveOption::ManuallyDelete;
            dialog.EndModal(wxID_OK);
        },
        wxID_OK);
    return dialog.ShowModal() == wxID_OK;
}
