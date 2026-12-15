#include "native_fixture.h"
#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "encoded_file_helpers.h"
#include "settings/settings_store.h"
#include "file_command_driver.h"
#include "app/localization.h"
#include "app/window_request.h"
#include <wx/modalhook.h>
#include <print>

namespace {
using enum Scintilla::Message;
using enum OpenStatus;
void Require(bool value, const char* message) {
    if (!value) throw NativeFixture::Failure(message);
}
void Type(EditorFrame* frame) {
#ifdef __WXMSW__
    const auto window = static_cast<HWND>(frame->Editor()->GetHandle());
    SendMessageW(window, WM_KEYDOWN, 'X', 0);
    SendMessageW(window, WM_CHAR, 'x', 0);
    SendMessageW(window, WM_KEYUP, 'X', 0);
#else
    NativeKeys::Shortcut(frame, 'X', false);
#endif
    wxYield();
}
void SettingsLifecycle(EditorFrame* frame, bool expected, bool explicitSave) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Require(!editor->Send(GetReadOnly), "configured default leaves New writable in every UI language");
    const auto source = TestFiles::TemporaryDirectory() / "settings-中文.txt";
    TestFiles::WriteBytes(source, "alpha\r\n");
    Require(frame->Open(TestFiles::Filename(source)).status == Opened, "configured source opens");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    const int mode = frame->GetMenuBar()->FindMenuItem(_("&File"), _("&Read Only Mode\tF10"));
    Require(mode != wxNOT_FOUND && frame->GetMenuBar()->IsChecked(mode) == expected &&
                frame->GetTitle().EndsWith(_(" (Read Only Mode)") + " - wxnotepad") == expected,
            "localized native mode menu and title reflect the imported original boolean");
    Type(frame);
    Require(TestEditor::Text(editor) == (expected ? "alpha\r\n" : "xalpha\r\n"),
            "native typing observes imported protection with a writable positive control");
    NativeKeys::Shortcut(frame, WXK_F10, false);
    Type(frame);
    Require(TestEditor::Text(editor) == "xalpha\r\n", "F10 reverses current editing policy in every UI language");
    Require(TestFiles::Bytes(source) == "alpha\r\n", "loading preference and F10 do not rewrite disk bytes");
    editor->Send(SetSavePoint);
    Require(frame->NewDocument() && TestEditor::Text(editor).empty() && !editor->Send(GetReadOnly),
            "New clears live protection without changing the configured default");
    Require(frame->Open(TestFiles::Filename(source)).status == Opened &&
                static_cast<bool>(editor->Send(GetReadOnly)) == expected,
            "a later successful file load reapplies the persistent default");
    NativeKeys::Shortcut(frame, WXK_F10, false);
    if (explicitSave) {
        const int save = frame->GetMenuBar()->FindMenuItem(_("Sett&ings"), _("Save Settings &Now") + "\tF7");
        Require(save != wxNOT_FOUND, "localized settings save command exists");
        NativeSearch::Command(frame, save);
    }
}
class EditDuringCreate final : public wxModalDialogHook {
public:
    explicit EditDuringCreate(EditorFrame* frame) : frame_(frame) { Register(); }
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != "Create file?") return wxID_NONE;
        TestEditor::Append(frame_, "late edit");
        return wxID_YES;
    }

private:
    EditorFrame* frame_;
};
void FailedIncomingRequest(EditorFrame* frame, const std::filesystem::path& directory,
                           const std::filesystem::path& source, std::string& expectedText) {
    auto* editor = frame->Editor();
    WindowRequest request;
    request.startup = TestFiles::Filename(directory / "failed-request-missing.txt");
    request.readOnly = true;
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
        Require(frame->ReceiveWindowRequest(request) == Failed && driver.errors == 1,
                "failed incoming /ro request reports its native load error");
    }
    Require(frame->DocumentPath() == TestFiles::Filename(source) && TestEditor::Text(editor) == expectedText,
            "failed incoming request preserves the current document");
    const auto missing = directory / "create-during-request.txt";
    request.startup = TestFiles::Filename(missing);
    request.ordinaryFile = true;
    {
        EditDuringCreate prompt(frame);
        const auto status = frame->ReceiveWindowRequest(request);
        Require(std::filesystem::exists(missing), "the confirmed create request creates its file");
        Require(status == Cancelled && frame->DocumentPath() == TestFiles::Filename(source) &&
                    TestEditor::Text(editor) == expectedText + "late edit" && frame->DocumentIsModified() &&
                    editor->Send(CanUndo) && !editor->Send(GetReadOnly),
                "a forwarded open must preserve edits made while confirming file creation");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == expectedText && !frame->DocumentIsModified(),
                "undo returns the original document to its save point");
    }
    const auto other = directory / "after-failed-request.txt";
    TestFiles::WriteBytes(other, "second\n");
    Require(frame->Open(TestFiles::Filename(other)).status == Opened,
            "another file loads after the failed incoming request");
    expectedText = "second\n";
}
void FailedProtectedReload(EditorFrame* frame, const std::filesystem::path& directory,
                           const std::filesystem::path& source, std::string& expectedText) {
    auto* editor = frame->Editor();
    Type(frame);
    editor->Send(Undo);
    NativeKeys::Shortcut(frame, WXK_F10, false);
    const auto history = editor->Send(GetUndoActions);
    const auto encoding = frame->DocumentEncoding();
    const auto eol = editor->Send(GetEOLMode);
    std::filesystem::remove(source);
    Require(frame->ReloadCurrentFile().status == Failed && TestEditor::Text(editor) == expectedText &&
                frame->DocumentPath() == TestFiles::Filename(source) && frame->DocumentEncoding() == encoding &&
                editor->Send(GetEOLMode) == eol && editor->Send(GetUndoActions) == history && editor->Send(GetReadOnly),
            "failed protected reload retains document, format and history");
    NativeKeys::Shortcut(frame, WXK_F10, false);
    Require(editor->Send(CanRedo), "F10 after failure restores retained Redo");
    const auto other = directory / "after-failed-reload.txt";
    TestFiles::WriteBytes(other, "second\n");
    Require(frame->Open(TestFiles::Filename(other)).status == Opened,
            "different file loads after failed protected reload");
    expectedText = "second\n";
}
void DefaultSaveLifecycle(EditorFrame* frame, const std::filesystem::path& directory,
                          const std::filesystem::path& source) {
    auto* editor = frame->Editor();
    using enum Scintilla::Message;
    NativeKeys::Shortcut(frame, WXK_F10, false);
    Type(frame);
    const auto history = editor->Send(GetUndoActions);
    const auto cursor = editor->Send(GetUndoCurrent);
    const auto eol = editor->Send(GetEOLMode);
    const auto encoding = frame->DocumentEncoding();
    const auto other = directory / "cancelled-default.txt";
    TestFiles::WriteBytes(other, "other\n");
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
        Require(frame->Open(TestFiles::Filename(other)).status == Cancelled && driver.prompts == 1 &&
                    driver.choosers == 0,
                "native Cancel rejects replacement of the edited default-protected document");
    }
    Require(TestEditor::Text(editor) == "xalpha\r\n" && !editor->Send(GetReadOnly) &&
                frame->DocumentPath() == TestFiles::Filename(source) && frame->DocumentEncoding() == encoding &&
                editor->Send(GetEOLMode) == eol && editor->Send(GetUndoActions) == history &&
                editor->Send(GetUndoCurrent) == cursor,
            "cancel retains bytes, identity, format, released F10 and complete history");
    NativeKeys::Shortcut(frame, WXK_F10, false);
    NativeKeys::Shortcut(frame, 'Z', true);
    Require(TestEditor::Text(editor) == "xalpha\r\n" && !editor->Send(CanUndo),
            "default mode blocks Undo without discarding the edit history");
    NativeSearch::Command(frame, wxID_SAVE);
    Require(TestFiles::Bytes(source) == "xalpha\r\n" && !editor->Send(GetModify) && editor->Send(GetReadOnly),
            "protected dirty Save writes independently observed bytes and retains mode");
    const auto saved = directory / "default-saved.txt";
    {
        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Save, wxID_CANCEL,
                                                TestFiles::Filename(saved));
        Require(frame->SaveAs().status == SaveStatus::Saved && driver.choosers == 1 &&
                    TestFiles::Bytes(saved) == "xalpha\r\n" && editor->Send(GetReadOnly),
                "native Save As preserves protected text and changes destination");
    }
    NativeKeys::Shortcut(frame, WXK_F10, false);
    NativeKeys::Shortcut(frame, 'Z', true);
    Require(TestEditor::Text(editor) == "alpha\r\n", "F10 release restores pre-save Undo");
    NativeKeys::Shortcut(frame, 'Y', true);
    Require(TestEditor::Text(editor) == "xalpha\r\n" && !editor->Send(GetModify),
            "Redo restores the saved text after protected Save As");
    Require(frame->NewDocument() && !editor->Send(GetReadOnly) &&
                frame->Open(TestFiles::Filename(other)).status == Opened && editor->Send(GetReadOnly),
            "New remains writable and the next successful file reapplies the default");
}
struct ScenarioOptions {
    bool settingsProcess;
    bool filelessReadOnly;
    bool failedReload;
    bool failedRequest;
    bool chooser;
    bool chooserEncoding;
};
class ReadOnlyDefaultFixture {
public:
    bool Start() {
        const bool settingsProcess = wxTheApp->argc == 4 && wxString(wxTheApp->argv[1]) == "--settings";
        const bool filelessReadOnly = wxTheApp->argc == 2 && wxString(wxTheApp->argv[1]) == "--fileless-ro";
        const bool failedReload = wxTheApp->argc == 2 && wxString(wxTheApp->argv[1]) == "--failed-reload";
        const bool failedRequest = wxTheApp->argc == 2 && wxString(wxTheApp->argv[1]) == "--failed-request";
        const bool chooser = wxTheApp->argc == 2 && wxString(wxTheApp->argv[1]).StartsWith("--chooser-");
        const bool chooserEncoding = chooser && wxString(wxTheApp->argv[1]) == "--chooser-encoding";
        const auto directory = TestFiles::TemporaryDirectory();
        const auto config = directory / "readonly-default.ini";
        TestFiles::WriteBytes(config,
                              std::string("[Settings]\nWarnLineEndings=0\n[Settings2]\nReadOnlyMode=") +
                                  (filelessReadOnly || failedReload || failedRequest || chooser ? "0\n" : "1\n"));
        settings_ = settingsProcess ? std::make_unique<SettingsStore>()
                                    : std::make_unique<SettingsStore>(TestFiles::Filename(config));
        if (settingsProcess) AppLocalization::Initialize(settings_->values.uiLanguage);
        auto* frame = std::make_unique<EditorFrame>(settings_.get()).release();
        frame->Show();
        const ScenarioOptions options{settingsProcess, filelessReadOnly, failedReload,
                                      failedRequest,   chooser,          chooserEncoding};
        NativeKeys::AfterPresentation(frame, [this, frame, directory, options](bool presented) {
            Execute(frame, directory, options, presented);
        });
        return true;
    }
    int Run() const {
        wxTheApp->OnRun();
        return result_;
    }

private:
    void Execute(EditorFrame* frame, const std::filesystem::path& directory, const ScenarioOptions& options,
                 bool presented) noexcept {
        const auto& [settingsProcess, filelessReadOnly, failedReload, failedRequest, chooser, chooserEncoding] =
            options;
        try {
            Require(presented, "owned default-readonly editor is presented");
            if (settingsProcess) {
                if (settings_->values.uiLanguage != 1033)
                    Require(frame->GetMenuBar()->GetMenuLabelText(0) != "File",
                            "Chinese cases render an actual translated File menu");
                SettingsLifecycle(frame, wxString(wxTheApp->argv[2]) == "1", wxString(wxTheApp->argv[3]) == "explicit");
                result_ = 0;
                frame->Close();
                return;
            }
            auto* editor = frame->Editor();
            Require(!editor->Send(GetReadOnly), "default applies to file loads, not New");
            if (filelessReadOnly) {
                Require(frame->OpenRestartDocument({}, std::nullopt, std::nullopt, true, 0, 0).status == Opened,
                        "fileless /ro startup succeeds");
                Type(frame);
                Require(TestEditor::Text(editor) == "x", "fileless /ro keeps the untitled document editable");
                editor->Send(Undo);
                Require(frame->NewDocument(), "New remains available before the one-shot file load");
                Require(frame->Open(std::nullopt).status == Cancelled &&
                            frame->Open(TestFiles::Filename(directory / "missing")).status == Failed,
                        "unsuccessful loads preserve pending one-shot /ro");
            }
            const auto source = directory / "default-中文.txt";
            TestFiles::WriteBytes(source, "alpha\r\n");
            Require(frame->Open(TestFiles::Filename(source)).status == Opened, "default fixture loads successfully");
            std::string expectedText = "alpha\r\n";
            if (failedRequest) {
                FailedIncomingRequest(frame, directory, source, expectedText);
            }
            if (chooser) {
                NativeKeys::Shortcut(frame, WXK_F10, false);
                NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL,
                                                        TestFiles::Filename(source));
                const auto result = chooserEncoding ? frame->OpenAs(FileEncoding::Utf8) : frame->Open();
                Require(result.status == Opened && driver.choosers == 1, "native chooser reopens the current path");
            }
            if (failedReload) {
                FailedProtectedReload(frame, directory, source, expectedText);
            }
            const bool expectedProtection = !chooser && !failedRequest;
            Require(frame->GetTitle().Contains("Read Only Mode") == expectedProtection,
                    "file load reports the original route-specific protection title");
            Type(frame);
            Require(TestEditor::Text(editor) == (expectedProtection ? expectedText : "x" + expectedText),
                    "native typing follows the original default or chooser protection result");
            if (filelessReadOnly) {
                const auto other = directory / "second.txt";
                TestFiles::WriteBytes(other, "second\n");
                Require(frame->Open(TestFiles::Filename(other)).status == Opened,
                        "next different file loads successfully");
                Type(frame);
                Require(TestEditor::Text(editor) == "xsecond\n", "one-shot /ro is consumed by the first file load");
            }
            if (!filelessReadOnly && !failedReload && !failedRequest && !chooser) {
                DefaultSaveLifecycle(frame, directory, source);
            }
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        frame->Editor()->Send(SetReadOnly, 0);
        frame->Editor()->Send(SetSavePoint);
        frame->Destroy();
        wxTheApp->ExitMainLoop();
    }
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(ReadOnlyDefaultFixture);
