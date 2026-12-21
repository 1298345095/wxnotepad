#include "app/editor_frame.h"
#include "app/dialogs/dialog_layout.h"
#include "editor/editor_control.h"
#include "app/localization.h"
#include "app/native_launch.h"
#include "app/desktop_launch.h"
#include "settings/settings_store.h"
#include "settings/environment_expansion.h"
#include <wx/button.h>
#include <wx/dialog.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/translation.h>
#include <wx/filename.h>
#include <wx/filedlg.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <wx/log.h>
#include <wx/display.h>
#include <wx/cmdline.h>
#include <wx/uri.h>
#ifdef __WXMSW__
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
struct CommandParts {
    wxString program;
    wxString arguments;
};
wxString TrimSpaces(const wxString& text) {
    const auto first = text.find_first_not_of(' ');
    return first == wxString::npos ? wxString{} : text.Mid(first, text.find_last_not_of(' ') - first + 1);
}
CommandParts SplitProgram(wxString command) {
    // Notepad4 89b8b36 Helpers.cpp::ExtractFirstArgument; see licenses/Notepad4.txt.
    // Original trimming and unquoted separation use ASCII spaces, not tabs.
    command = TrimSpaces(command);
    if (command.empty()) return {};
    bool quoted = command[0] == '"';
    size_t start = quoted ? 1 : 0;
    if (!quoted && (command[0] == '-' || command[0] == '/')) {
        for (size_t index = 1; index < command.length() && command[index] != ' '; ++index) {
            if (command[index] == '=' && index + 1 < command.length() && command[index + 1] == '"') {
                start = index + 2;
                quoted = true;
                break;
            }
        }
    }
    const auto end = command.find(quoted ? '"' : ' ', start);
    const auto programStart = command[0] == '"' ? 1 : 0;
    if (end == wxString::npos) return {TrimSpaces(command.Mid(programStart)), {}};
    return {TrimSpaces(command.Mid(programStart, end - programStart)), TrimSpaces(command.Mid(end + 1))};
}
#ifndef __WXMSW__
struct NativeCommand {
    std::vector<wxString> arguments;
    wxString error;
    size_t programEnd = wxString::npos;
};
void FinishArgument(NativeCommand& result, wxString& argument, size_t end) {
    if (result.arguments.empty()) result.programEnd = end;
    result.arguments.push_back(std::exchange(argument, {}));
}
bool ConsumeEscape(const wxString& command, wxUniChar quote, size_t& index, NativeCommand& result, wxString& argument) {
    if (command[index] != '\\' || quote == '\'') return false;
    if (index + 1 == command.length()) {
        // TRANSLATORS: Linux IDD_RUN parser error; a trailing backslash has no following character.
        result.error = _("The command ends with an unfinished escape.");
        return true;
    }
    const auto next = command[index + 1];
    if (next == '\r' || next == '\n') {
        ++index;
        if (next == '\r' && index + 1 < command.length() && command[index + 1] == '\n') ++index;
        return true;
    }
    if (quote && next != '"' && next != '\\' && next != '$') return false;
    ++index;
    argument += next;
    return true;
}
bool ExpandVariable(const wxString& command, wxUniChar quote, size_t& index, wxString& argument) {
    if (command[index] != '$' || quote == '\'' || index + 1 == command.length()) return false;
    size_t end = index + 1;
    const bool braced = command[end] == '{';
    if (braced) ++end;
    const size_t start = end;
    const auto variableCharacter = [](wxUniChar ch) {
        return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    };
    while (end < command.length() && variableCharacter(command[end]))
        ++end;
    if (end == start || (braced && (end == command.length() || command[end] != '}'))) return false;
    wxString value;
    wxGetEnv(command.Mid(start, end - start), &value);
    argument += value;
    index = braced ? end : end - 1;
    return true;
}
NativeCommand ParseNativeCommand(const wxString& command) {
    // Native argv mapping: quoting groups bytes; expansion never performs word
    // splitting, globbing, redirection, pipelines or command substitution.
    NativeCommand result;
    wxString argument;
    wxUniChar quote = 0;
    bool started = false;
    for (size_t index = 0; index < command.length(); ++index) {
        const auto ch = command[index];
        if (!quote && (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')) {
            if (started) FinishArgument(result, argument, index);
            started = false;
            continue;
        }
        if (ConsumeEscape(command, quote, index, result, argument)) {
            if (!result.error.empty()) return result;
            // Removing a continued newline cannot start a new argument.
            // Preserve a word or an explicit empty quote already in progress.
            if (!argument.empty()) started = true;
            continue;
        }
        started = true;
        if (ch == quote) {
            quote = 0;
            continue;
        }
        if (!quote && (ch == '\'' || ch == '"')) {
            quote = ch;
            continue;
        }
        if (ExpandVariable(command, quote, index, argument)) continue;
        argument += ch;
    }
    if (quote)
        // TRANSLATORS: Linux IDD_RUN parser error; a single or double quote was not closed.
        result.error = _("The command contains an unfinished quote.");
    else if (started)
        result.arguments.push_back(argument);
    return result;
}
#endif
wxString QuoteProgram(wxString program) {
#ifdef __WXMSW__
    return program.Contains(' ') ? "\"" + program + "\"" : program;
#else
    program.Replace("'", "'\\''");
    return "'" + program + "'";
#endif
}
void BrowseCommand(wxDialog& parent, wxTextCtrl& input) {
    wxString program;
    wxString suffix;
#ifdef __WXMSW__
    const auto parts = SplitProgram(input.GetValue());
    program = ExpandWindowsEnvironment(parts.program);
    const auto arguments = ExpandWindowsEnvironment(parts.arguments);
    if (!arguments.empty()) suffix = " " + arguments;
    // TRANSLATORS: IDD_RUN program browser filter; preserve wildcard patterns and vertical-bar separators.
    const wxString filter = _("Programs (*.exe;*.com;*.bat;*.cmd)|*.exe;*.com;*.bat;*.cmd|All files (*.*)|*.*");
#else
    const auto command = input.GetValue();
    const auto parsed = ParseNativeCommand(command);
    if (!parsed.arguments.empty()) program = parsed.arguments.front();
    // Keep the delimiter and everything after it. Other whitespace such as
    // form feed can be part of the next argument.
    if (parsed.programEnd != wxString::npos) suffix = command.Mid(parsed.programEnd);
    // TRANSLATORS: Linux IDD_RUN program browser filter; preserve the wildcard and vertical-bar separator.
    const wxString filter = _("All files (*)|*");
#endif
    const wxFileName initial(program);
    // TRANSLATORS: IDD_RUN Browse action; title of the native executable chooser.
    wxFileDialog browser(&parent, _("Choose program"), initial.GetPath(), initial.GetFullName(), filter,
                         wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (browser.ShowModal() == wxID_OK) input.SetValue(QuoteProgram(browser.GetPath()) + suffix);
    input.SetFocus();
}
bool CanSubmitCommand(const wxString& command) {
#ifdef __WXMSW__
    return !SplitProgram(command).program.empty();
#else
    const auto parsed = ParseNativeCommand(command);
    // An unfinished first token still needs the same error feedback as
    // later arguments. LaunchCommand reports it before accessing argv.
    if (parsed.arguments.empty()) return !parsed.error.empty();
    return !parsed.arguments.front().empty();
#endif
}
bool IsSelfAlias(const wxString& program) {
    return program.CmpNoCase("Notepad4") == 0 || program.CmpNoCase("Notepad4.exe") == 0 ||
           program.CmpNoCase("wxnotepad") == 0 || program.CmpNoCase("wxnotepad.exe") == 0;
}
#ifdef __WXMSW__
bool LaunchProgram(wxWindow& parent, CommandParts parts, const wxString& directory, wxString& error,
                   wxDialog* runDialog = nullptr) {
    parts.arguments = ExpandWindowsEnvironment(parts.arguments);
    const bool self = runDialog && IsSelfAlias(parts.program);
    if (self) parts.program = wxStandardPaths::Get().GetExecutablePath();
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_DOENVSUBST | SEE_MASK_FLAG_NO_UI;
    launch.hwnd = static_cast<HWND>(parent.GetHandle());
    launch.lpFile = parts.program.wc_str();
    launch.lpParameters = parts.arguments.wc_str();
    launch.lpDirectory = directory.wc_str();
    launch.nShow = SW_SHOWNORMAL;
    if (!runDialog || self) launch.fMask |= SEE_MASK_NOZONECHECKS;
    if (self) {
        // Original quick-exit branch closes before launching the current binary.
        runDialog->EndModal(wxID_OK);
    }
    const bool launched = ShellExecuteExW(&launch) != FALSE;
    if (!launched) error = wxSysErrorMsg();
    return launched || self;
}
#endif
bool LaunchCommand(wxDialog& dialog, const wxString& command, const wxString& directory, wxString& error) {
#ifdef __WXMSW__
    return LaunchProgram(dialog, SplitProgram(command), directory, error, &dialog);
#else
    auto parsed = ParseNativeCommand(command);
    if (!parsed.error.empty()) {
        error = parsed.error;
        return false;
    }
    const bool self = IsSelfAlias(parsed.arguments.front());
    if (self) {
        parsed.arguments.front() = wxStandardPaths::Get().GetExecutablePath();
        dialog.EndModal(wxID_OK);
    }
    const bool launched = NativeLaunch::SpawnArguments(parsed.arguments, directory, error);
    return launched || self;
#endif
}
} // namespace

bool EditorFrame::LaunchSelectionCommand(const wxString& command, const wxString& directory, wxString& error) {
    auto parts = SplitProgram(command);
#ifdef __WXMSW__
    // ShellExecute uses the existing executable/association dispatch for both
    // configured programs and URI targets, retaining the original raw parameters.
    return LaunchProgram(*this, std::move(parts), directory, error);
#else
    parts.program = ExpandWindowsEnvironment(parts.program);
    parts.arguments = ExpandWindowsEnvironment(parts.arguments);
    if (!wxURI(parts.program).GetScheme().empty()) return LaunchDesktopTarget(*this, parts.program, directory, error);
    // These are original Notepad4 templates: apostrophes/$HOME are literal.
    // The toolkit supplies Windows argument splitting; Run keeps its native grammar.
    const auto parameters = wxCmdLineParser::ConvertStringToArgs(parts.arguments, wxCMD_LINE_SPLIT_DOS);
    std::vector<wxString> arguments{parts.program};
    arguments.insert(arguments.end(), parameters.begin(), parameters.end());
    return NativeLaunch::SpawnArguments(arguments, directory, error);
#endif
}

void EditorFrame::AppendRunCommand(wxMenu* tools) {
    const int id = wxWindow::NewControlId();
    // TRANSLATORS: IDD_RUN menu command; retain the tab-separated keyboard shortcut.
    tools->Append(id, _("&Run Command...\tCtrl+R"));
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { ShowRunCommand(); }, id);
}

void EditorFrame::ShowRunCommand() {
    auto& preferences = Preferences();
    // TRANSLATORS: SaveBeforeRunningTools confirmation shared with IDM_FILE_LAUNCH/OPENWITH; %s is the document name.
    if (preferences.saveBeforeRunningTools && !ConfirmDiscardChanges(_("Save changes to %s before running tools?")))
        return;
    // TRANSLATORS: IDD_RUN dialog title.
    wxDialog dialog(this, wxID_ANY, _("Run Command"), wxDefaultPosition, wxDefaultSize,
                    wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* contents = new wxBoxSizer(wxVERTICAL);
    // TRANSLATORS: IDD_RUN command input label; the field accepts a program and its arguments.
    contents->Add(new wxStaticText(&dialog, wxID_ANY, _("&Command:")), 0, wxALL, dialog.FromDIP(10));
    const wxString initial = document_.Path().empty() ? wxString{} : QuoteProgram(document_.Path());
    auto* input = new wxTextCtrl(&dialog, wxID_ANY, initial, wxDefaultPosition, dialog.FromDIP(wxSize(430, -1)));
    input->SetName("Command");
    // TRANSLATORS: IDD_RUN command input accessible name, matching its visible label.
    AppLocalization::SetAccessibleName(*input, wxControl::GetLabelText(_("&Command:")));
    auto* commandRow = new wxBoxSizer(wxHORIZONTAL);
    commandRow->Add(input, 1, wxEXPAND);
    // TRANSLATORS: IDD_RUN button opening the native program chooser.
    auto* browse = new wxButton(&dialog, wxID_ANY, _("&Browse..."));
    browse->SetName("Browse programs");
    commandRow->Add(browse, 0, wxLEFT, dialog.FromDIP(8));
    browse->Bind(wxEVT_BUTTON, [&dialog, input](wxCommandEvent&) { BrowseCommand(dialog, *input); });
    contents->Add(commandRow, 0, wxEXPAND | wxLEFT | wxRIGHT, dialog.FromDIP(10));
    contents->Add(dialog.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, dialog.FromDIP(10));
    auto* run = wxDynamicCast(dialog.FindWindow(wxID_OK), wxButton);
    // TRANSLATORS: IDD_RUN affirmative button that launches the entered command.
    run->SetLabel(_("&Run"));
    auto* feedback = new wxStaticText(&dialog, wxID_ANY, "");
    feedback->SetName("Run command feedback");
    contents->Insert(2, feedback, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dialog.FromDIP(10));
    const auto update = [input, run] { run->Enable(CanSubmitCommand(input->GetValue())); };
    input->Bind(wxEVT_TEXT, [update, feedback, &dialog](wxCommandEvent&) {
        if (!feedback->GetLabel().empty()) {
            feedback->SetLabel("");
            DialogLayout::Fit(dialog, dialog.GetSizer(), DialogLayout::Resize::Horizontal, true);
        }
        update();
    });
    update();
    DialogLayout::Fit(dialog, contents, DialogLayout::Resize::Horizontal);
    const auto minimum = dialog.GetSize();
    const wxDisplay display(this);
    const int maximum = std::max(minimum.x, display.GetClientArea().width);
    if (preferences.runCommandWidthDIP) {
        const int width = std::min(*preferences.runCommandWidthDIP, dialog.ToDIP(maximum));
        dialog.SetSize(wxSize(std::clamp(dialog.FromDIP(width), minimum.x, maximum), minimum.y));
    } else if (settings_) {
        const auto screen = display.GetGeometry().GetSize();
        const int original = settings_->OriginalRunCommandWidth(screen.x, screen.y);
        if (original > 0) {
            // ResizeDlg_InitEx/WM_DESTROY stores client width in dialog units.
            // Bound the input before native font/DPI conversion, then allow for the frame.
            const int units = std::min(original, dialog.ConvertPixelsToDialog(wxSize(maximum, 0)).x);
            const int nativeClient = dialog.ConvertDialogToPixels(wxSize(units, 0)).x;
            const int decoration = minimum.x - dialog.GetClientSize().x;
            dialog.SetSize(wxSize(std::clamp(nativeClient + decoration, minimum.x, maximum), minimum.y));
        }
    }
    input->SetSelection(-1, -1);
    input->SetFocus();
    dialog.CentreOnParent();
    const auto directory = document_.Path().empty() ? launchWorkingDirectory_ : wxFileName(document_.Path()).GetPath();
    dialog.Bind(
        wxEVT_BUTTON,
        [&dialog, input, feedback, directory](wxCommandEvent&) {
            if (!CanSubmitCommand(input->GetValue())) return;
            wxString error;
            if (LaunchCommand(dialog, input->GetValue(), directory, error)) {
                if (dialog.IsShown()) dialog.EndModal(wxID_OK);
            } else {
                // TRANSLATORS: IDD_RUN launch failure; %s is the native or command-parser error.
                feedback->SetLabel(wxString::Format(_("Could not run command: %s"), error));
                DialogLayout::Fit(dialog, dialog.GetSizer(), DialogLayout::Resize::Horizontal, true);
                input->SetFocus();
            }
        },
        wxID_OK);
    const int initialWidth = dialog.GetSize().x;
    dialog.ShowModal();
    if (dialog.GetSize().x > minimum.x)
        preferences.runCommandWidthDIP = dialog.ToDIP(dialog.GetSize().x);
    else if (initialWidth > minimum.x)
        preferences.runCommandWidthDIP = 0;
    editor_->SetFocus();
}
