#include "app/windows_system_integration.h"
#include "app/windows_elevation.h"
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
#include <memory>
#include <vector>

namespace {
constexpr wchar_t ContextKey[] = L"*\\shell\\wxnotepad";
constexpr wchar_t ApplicationKey[] = L"Applications\\wxnotepad.exe";
constexpr wchar_t ReplacementKey[] =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\notepad.exe";
constexpr wchar_t DefaultAppId[] = L"wxnotepad Text Editor";
wxString appId = DefaultAppId;
bool systemMru = true;
bool initialized = false;
HRESULT identityResult = S_OK;
wxString IdentityError() {
    if (!FAILED(identityResult)) return {};
    return wxString::Format(
        // TRANSLATORS: New IDD_SYSTEM_INTEGRATION identity failure; %08lX is the Windows HRESULT in hexadecimal.
        _("Could not set application identity (0x%08lX)."), static_cast<unsigned long>(identityResult));
}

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
LSTATUS String(HKEY key, const wchar_t* name, const wxString& value) {
    const std::wstring text = value.ToStdWstring();
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()),
                          static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
}
LSTATUS Number(HKEY key, const wchar_t* name, DWORD value) {
    return RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
}
LSTATUS DeleteValue(HKEY key, const wchar_t* name) {
    const auto status = RegDeleteValueW(key, name);
    return Missing(status) ? ERROR_SUCCESS : status;
}
LSTATUS SetRegistration(const wchar_t* path, bool enabled, const wxString& label, bool application) {
    if (!enabled) {
        const auto status = RegDeleteTreeW(HKEY_CLASSES_ROOT, path);
        return Missing(status) ? ERROR_SUCCESS : status;
    }
    Key key;
    auto status = RegCreateKeyExW(HKEY_CLASSES_ROOT, path, 0, nullptr, 0, KEY_WRITE, nullptr, &key.value, nullptr);
    if (status != ERROR_SUCCESS) return status;
    // Check command-key access before changing existing registration names.
    Key command;
    status = RegCreateKeyExW(key.value, application ? L"shell\\open\\command" : L"command", 0, nullptr, 0, KEY_WRITE,
                             nullptr, &command.value, nullptr);
    if (status != ERROR_SUCCESS) return status;
    if (application) {
        status = String(key.value, L"FriendlyAppName", label);
        if (status == ERROR_SUCCESS) status = String(key.value, L"AppUserModelID", appId);
    } else {
        status = String(key.value, nullptr, label);
        if (status == ERROR_SUCCESS) status = String(key.value, L"icon", Executable());
    }
    if (status != ERROR_SUCCESS) return status;
    return String(command.value, nullptr, FileCommand());
}
LSTATUS ReplaceNotepad(bool enabled) {
    Key key;
    auto status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, ReplacementKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                                  nullptr, &key.value, nullptr);
    if (status != ERROR_SUCCESS) return status;
    if (enabled) {
        status = String(key.value, nullptr, Executable());
        if (status == ERROR_SUCCESS) status = String(key.value, L"Debugger", DebuggerCommand());
        if (status == ERROR_SUCCESS) status = Number(key.value, L"UseFilter", 0);
        if (status == ERROR_SUCCESS) status = DeleteValue(key.value, L"AppExecutionAliasRedirectPackages");
        if (status == ERROR_SUCCESS) status = DeleteValue(key.value, L"AppExecutionAliasRedirect");
    } else {
        // Pinned original preserves the OS-created filters on Windows 11.
        status = DeleteValue(key.value, nullptr);
        if (status == ERROR_SUCCESS) status = DeleteValue(key.value, L"Debugger");
        if (status == ERROR_SUCCESS) status = Number(key.value, L"UseFilter", 1);
        if (status == ERROR_SUCCESS) status = Number(key.value, L"AppExecutionAliasRedirect", 1);
        if (status == ERROR_SUCCESS) status = String(key.value, L"AppExecutionAliasRedirectPackages", "*");
    }
    return status;
}

class IntegrationDialog final : public wxDialog {
public:
    IntegrationDialog(wxWindow* parent, const wxString& configuration)
        : wxDialog(parent, wxID_ANY,
                   // TRANSLATORS: IDD_SYSTEM_INTEGRATION dialog title; no parameters.
                   _("System Integration")),
          configuration_(configuration), state_(ReadState()) {
        auto layout = std::make_unique<wxBoxSizer>(wxVERTICAL);
        auto group = std::make_unique<wxStaticBoxSizer>(
            wxVERTICAL, this,
            // TRANSLATORS: IDC_GROUP_SYSTEM_INTEGRATION group caption; no parameters.
            _("System Integration (requires Administrator privileges)"));
        // TRANSLATORS: IDC_ENABLE_CONTEXT_MENU Explorer context-menu checkbox; no parameters.
        context_ = Check(group.get(), _("Add wxnotepad to Windows Explorer's context menu."), "Explorer context menu");
        // TRANSLATORS: IDD_SYSTEM_INTEGRATION IDC_STATIC label for IDC_CONTEXT_MENU_TEXT; no parameters.
        caption_ = Field(group.get(), _("Context menu text:"), "Context menu text");
        // TRANSLATORS: IDC_ENABLE_JUMP_LIST Taskbar Jump List checkbox; no parameters.
        application_ = Check(group.get(), _("Enable Taskbar Jump List."), "Taskbar Jump List");
        // TRANSLATORS: IDD_SYSTEM_INTEGRATION IDC_STATIC label for IDC_APPLICATION_NAME; no parameters.
        name_ = Field(group.get(), _("Application name:"), "Application name");
        // TRANSLATORS: IDC_REPLACE_WINDOWS_NOTEPAD replacement checkbox; no parameters.
        replacement_ = Check(group.get(), _("Replace Windows Notepad via registry."), "Replace Windows Notepad");
        layout->Add(group.release(), 0, wxEXPAND | wxALL, 10);
        status_ = new wxStaticText(this, wxID_ANY, {});
        status_->SetName("System integration status");
        layout->Add(status_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
        layout->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL | wxAPPLY), 0, wxEXPAND | wxALL, 10);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Apply(false); }, wxID_APPLY);
        Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Apply(true); }, wxID_OK);
        Load();
        SetSizerAndFit(layout.release());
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
        auto row = std::make_unique<wxBoxSizer>(wxHORIZONTAL);
        row->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        auto* control = new wxTextCtrl(this, wxID_ANY);
        control->SetName(name);
        control->SetMinSize(FromDIP(wxSize(260, -1)));
        row->Add(control, 1);
        group->Add(row.release(), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 20);
        return control;
    }
    wxString Describe(const Registration& entry) {
        if (!entry.error.empty())
            return wxString::Format(
                // TRANSLATORS: New IDD_SYSTEM_INTEGRATION readback error; %s is the Windows error detail.
                _("Could not read system registration: %s"), entry.error);
        if (!entry.command.empty() && !entry.enabled) {
            const auto registration =
                entry.command + (entry.identity.empty() ? wxString{} : " [" + entry.identity + "]");
            return wxString::Format(
                // TRANSLATORS: New IDD_SYSTEM_INTEGRATION stale-registration warning; %s is its command and optional
                // app identity.
                _("Existing registration uses another executable or application identity: %s"), registration);
        }
        return {};
    }
    void Load() {
        context_->SetValue(state_.context.enabled);
        caption_->ChangeValue(state_.context.label.empty()
                                  // TRANSLATORS: IDD_SYSTEM_INTEGRATION default IDC_CONTEXT_MENU_TEXT; no parameters.
                                  ? _("Edit with wxnotepad")
                                  : state_.context.label);
        application_->SetValue(state_.application.enabled);
        name_->ChangeValue(state_.application.label.empty() ? appId : state_.application.label);
        replacement_->SetValue(state_.replacement.enabled);
        initialCaption_ = caption_->GetValue();
        initialName_ = name_->GetValue();
        wxString message = IdentityError();
        for (const auto* entry : {&state_.context, &state_.application, &state_.replacement}) {
            const auto description = Describe(*entry);
            if (!description.empty()) message += description + "\n";
        }
        const bool elevated = WindowsElevation::IsElevated();
        const std::array<wxWindow*, 3> controls{context_, application_, replacement_};
        for (auto* control : controls)
            control->Enable(elevated);
        caption_->SetEditable(elevated);
        name_->SetEditable(elevated);
        FindWindow(wxID_APPLY)->Enable(elevated);
        if (!elevated)
            // TRANSLATORS: New IDD_SYSTEM_INTEGRATION read-only guidance referencing the Tools command; no parameters.
            message += _("Use Tools > Run as Administrator to change these settings.");
        status_->SetLabel(message);
        status_->Wrap(FromDIP(560));
    }
    void Apply(bool close) {
        const wxLogNull noGuiLog;
        if (!WindowsElevation::IsElevated()) {
            if (close) EndModal(wxID_OK);
            return;
        }
        const bool context = context_->GetValue(), application = application_->GetValue(),
                   replacement = replacement_->GetValue();
        const wxString caption = wxString(caption_->GetValue()).Trim().Trim(false);
        const wxString name = wxString(name_->GetValue()).Trim().Trim(false);
        wxString errors = application ? IdentityError() : wxString{};
        const auto report = [&errors](const wxString& label, LSTATUS status) {
            if (status != ERROR_SUCCESS) errors += label + ": " + Error(status) + "\n";
        };
        const bool contextChanged =
            context != state_.context.enabled || (context && caption_->GetValue() != initialCaption_);
        const bool applicationChanged =
            application != state_.application.enabled || (application && name_->GetValue() != initialName_);
        if (contextChanged) report(context_->GetLabel(), SetRegistration(ContextKey, context, caption, false));
        if (applicationChanged)
            report(application_->GetLabel(), SetRegistration(ApplicationKey, application, name, true));
        if (replacement != state_.replacement.enabled) {
            // Do not erase a replacement changed by another application while this dialog was open.
            const auto current = ReadState();
            if (!replacement && !current.replacement.enabled)
                // TRANSLATORS: New IDD_SYSTEM_INTEGRATION concurrent-replacement warning; no parameters.
                errors += _("The Notepad replacement changed while this dialog was open. It was left unchanged.");
            else
                report(replacement_->GetLabel(), ReplaceNotepad(replacement));
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        state_ = ReadState();
        // A successful registration can outlive a failed configuration save.
        if (application && state_.application.enabled && !systemMru) {
            IniDocument document(configuration_);
            bool saved = false;
            if (document.Load()) {
                document.WriteBool("ShellUseSystemMRU", true, false, "Flags");
                saved = document.Save();
            }
            if (saved)
                systemMru = true;
            else
                // TRANSLATORS: New IDD_SYSTEM_INTEGRATION Apply configuration failure; no parameters.
                errors += _("Could not save the system recent-files preference.") + "\n";
        }
        if (state_.context.enabled != context || state_.application.enabled != application ||
            state_.replacement.enabled != replacement ||
            (contextChanged && context && state_.context.label != caption) ||
            (applicationChanged && application && state_.application.label != name))
            // TRANSLATORS: New IDD_SYSTEM_INTEGRATION Apply readback failure; no parameters.
            errors += _("The requested settings could not be confirmed. The dialog now shows the actual system state.");
        for (const auto* entry : {&state_.context, &state_.application, &state_.replacement})
            if (!entry->error.empty()) errors += entry->error + "\n";
        Load();
        if (errors.empty()) {
            // TRANSLATORS: New IDD_SYSTEM_INTEGRATION successful Apply feedback; no parameters.
            status_->SetLabel(_("System integration settings applied and read back successfully.") + "\n" +
                              status_->GetLabel());
            if (close) EndModal(wxID_OK);
        } else
            status_->SetLabel(wxString::Format(
                // TRANSLATORS: New IDD_SYSTEM_INTEGRATION Apply failure; %s contains the detailed errors.
                _("Could not apply system integration settings: %s"), errors));
        status_->Wrap(FromDIP(560));
        GetSizer()->Fit(this);
    }
    wxString configuration_;
    wxString initialCaption_, initialName_;
    State state_;
    wxCheckBox *context_ = nullptr, *application_ = nullptr, *replacement_ = nullptr;
    wxTextCtrl *caption_ = nullptr, *name_ = nullptr;
    wxStaticText* status_ = nullptr;
};
} // namespace
void WindowsSystemIntegration::Initialize(const wxString& configuration) {
    const wxLogNull suppressGuiLog;
    IniDocument document(configuration);
    if (document.Load()) {
        appId = document.ReadString("ShellAppUserModelID", DefaultAppId, "Flags");
        if (appId.empty()) appId = DefaultAppId;
        systemMru = document.ReadBool("ShellUseSystemMRU", true, "Flags");
    }
    identityResult = SetCurrentProcessExplicitAppUserModelID(appId.wc_str());
    initialized = true;
}
void WindowsSystemIntegration::RecordRecentFile(const wxString& path) {
    if (initialized && systemMru && !path.empty()) SHAddToRecentDocs(SHARD_PATHW, path.wc_str());
}
void WindowsSystemIntegration::ShowDialog(wxWindow* parent, const wxString& configuration) {
    IntegrationDialog dialog(parent, configuration);
    dialog.ShowModal();
}
