#include "app/windows_system_integration.h"
#include "settings/ini_document.h"
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/intl.h>
#include <wx/log.h>
#include <wx/msw/wrapwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <array>
#include <vector>

namespace {
constexpr wchar_t ContextKey[] = L"*\\shell\\wxnotepad";
constexpr wchar_t ApplicationKey[] = L"Applications\\wxnotepad.exe";
constexpr wchar_t ReplacementKey[] =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\notepad.exe";
constexpr wchar_t DefaultAppId[] = L"wxnotepad Text Editor";
wxString appId = DefaultAppId;
bool systemMru = true;

class Key final {
public:
    HKEY value = nullptr;
    ~Key() {
        if (value) RegCloseKey(value);
    }
};
bool Missing(LSTATUS status) {
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}
wxString Error(LSTATUS status) {
    return wxString::Format("%lu: %s", static_cast<unsigned long>(status), wxSysErrorMsg(status));
}
struct Registration {
    bool enabled = false;
    wxString label;
    wxString command;
    wxString identity;
    wxString error;
};
struct State {
    Registration context, application, replacement;
};

wxString Read(HKEY key, const wchar_t* name, wxString& error) {
    DWORD bytes = 0;
    auto status = RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes);
    if (Missing(status)) return {};
    if (status != ERROR_SUCCESS) {
        error = Error(status);
        return {};
    }
    std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 1);
    status = RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, buffer.data(), &bytes);
    if (status != ERROR_SUCCESS) {
        error = Error(status);
        return {};
    }
    return wxString(buffer.data());
}
wxString ReadPath(HKEY root, const wxString& path, const wchar_t* name, wxString& error) {
    Key key;
    const auto status = RegOpenKeyExW(root, path.wc_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key.value);
    if (Missing(status)) return {};
    if (status != ERROR_SUCCESS) {
        error = Error(status);
        return {};
    }
    return Read(key.value, name, error);
}
wxString Executable() {
    return wxStandardPaths::Get().GetExecutablePath();
}
wxString FileCommand() {
    return "\"" + Executable() + "\" \"%1\"";
}
wxString DebuggerCommand() {
    return "\"" + Executable() + "\" /z";
}
State ReadState() {
    State state;
    auto& context = state.context;
    context.label = ReadPath(HKEY_CLASSES_ROOT, ContextKey, nullptr, context.error);
    context.command = ReadPath(HKEY_CLASSES_ROOT, wxString(ContextKey) + "\\command", nullptr, context.error);
    context.enabled = context.command.CmpNoCase(FileCommand()) == 0;
    auto& application = state.application;
    application.label = ReadPath(HKEY_CLASSES_ROOT, ApplicationKey, L"FriendlyAppName", application.error);
    application.identity = ReadPath(HKEY_CLASSES_ROOT, ApplicationKey, L"AppUserModelID", application.error);
    application.command =
        ReadPath(HKEY_CLASSES_ROOT, wxString(ApplicationKey) + "\\shell\\open\\command", nullptr, application.error);
    application.enabled = application.command.CmpNoCase(FileCommand()) == 0 && application.identity == appId;
    auto& replacement = state.replacement;
    replacement.command = ReadPath(HKEY_LOCAL_MACHINE, ReplacementKey, L"Debugger", replacement.error);
    replacement.enabled = replacement.command.CmpNoCase(DebuggerCommand()) == 0;
    return state;
}
class IntegrationDialog final : public wxDialog {
public:
    IntegrationDialog(wxWindow* parent, const wxString& configuration)
        : wxDialog(parent, wxID_ANY, _("System Integration")), configuration_(configuration), state_(ReadState()) {
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* group =
            new wxStaticBoxSizer(wxVERTICAL, this, _("System Integration (requires Administrator privileges)"));
        context_ = Check(group, _("Add wxnotepad to Windows Explorer's context menu."), "Explorer context menu");
        caption_ = Field(group, _("Context menu text:"), "Context menu text");
        application_ = Check(group, _("Enable Taskbar Jump List."), "Taskbar Jump List");
        name_ = Field(group, _("Application name:"), "Application name");
        replacement_ = Check(group, _("Replace Windows Notepad via registry."), "Replace Windows Notepad");
        layout->Add(group, 0, wxEXPAND | wxALL, 10);
        status_ = new wxStaticText(this, wxID_ANY, {});
        status_->SetName("System integration status");
        layout->Add(status_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        layout->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL | wxAPPLY), 0, wxEXPAND | wxALL, 10);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Apply(false); }, wxID_APPLY);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Apply(true); }, wxID_OK);
        Load();
        SetSizerAndFit(layout);
        CentreOnParent();
    }

private:
    wxCheckBox* Check(wxSizer* group, const wxString& label, const wxString& name) {
        auto* control = new wxCheckBox(this, wxID_ANY, label);
        control->SetName(name);
        group->Add(control, 0, wxALL, 6);
        return control;
    }
    wxTextCtrl* Field(wxSizer* group, const wxString& label, const wxString& name) {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        auto* control = new wxTextCtrl(this, wxID_ANY);
        control->SetName(name);
        control->SetMinSize(FromDIP(wxSize(260, -1)));
        row->Add(control, 1);
        group->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 20);
        return control;
    }
    wxString Describe(const Registration& entry) {
        if (!entry.error.empty()) return _("Could not read system registration: ") + entry.error;
        if (!entry.command.empty() && !entry.enabled)
            return _("Existing registration uses another executable or application identity: ") + entry.command +
                   (entry.identity.empty() ? wxString{} : " [" + entry.identity + "]");
        return {};
    }
    void Load() {
        context_->SetValue(state_.context.enabled);
        caption_->ChangeValue(state_.context.label.empty() ? _("Edit with wxnotepad") : state_.context.label);
        application_->SetValue(state_.application.enabled);
        name_->ChangeValue(state_.application.label.empty() ? wxString(DefaultAppId) : state_.application.label);
        replacement_->SetValue(state_.replacement.enabled);
        wxString message;
        for (const auto* entry : {&state_.context, &state_.application, &state_.replacement}) {
            const auto description = Describe(*entry);
            if (!description.empty()) message += description + "\n";
        }
        const bool elevated = false;
        const std::array<wxWindow*, 5> controls{context_, caption_, application_, name_, replacement_};
        for (auto* control : controls)
            control->Enable(elevated);
        FindWindow(wxID_APPLY)->Enable(elevated);
        if (!elevated) message += _("Use Tools > Run as Administrator to change these settings.");
        status_->SetLabel(message);
        status_->Wrap(FromDIP(560));
    }
    void Apply(bool close) {
        if (close) EndModal(wxID_OK);
    }
    wxString configuration_;
    State state_;
    wxCheckBox *context_ = nullptr, *application_ = nullptr, *replacement_ = nullptr;
    wxTextCtrl *caption_ = nullptr, *name_ = nullptr;
    wxStaticText* status_ = nullptr;
};
} // namespace
void WindowsSystemIntegration::ShowDialog(wxWindow* parent, const wxString& configuration) {
    IntegrationDialog dialog(parent, configuration);
    dialog.ShowModal();
}
