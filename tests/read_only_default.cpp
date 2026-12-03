#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "encoded_file_helpers.h"
#include "settings/settings_store.h"
#include "file_command_driver.h"
#include "app/localization.h"
#include "app/window_routing.h"
#include <print>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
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
    Require(frame->Open(TestFiles::Filename(source)).status == OpenStatus::Opened, "configured source opens");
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
    Require(frame->Open(TestFiles::Filename(source)).status == OpenStatus::Opened &&
                static_cast<bool>(editor->Send(GetReadOnly)) == expected,
            "a later successful file load reapplies the persistent default");
    NativeKeys::Shortcut(frame, WXK_F10, false);
    if (explicitSave) {
        const int save = frame->GetMenuBar()->FindMenuItem(_("Sett&ings"), _("Save Settings &Now") + "\tF7");
        Require(save != wxNOT_FOUND, "localized settings save command exists");
        NativeSearch::Command(frame, save);
    }
}
class ReadOnlyDefaultApp final : public wxApp {
public:
    bool OnInit() override {
        const bool settingsProcess = argc == 4 && wxString(argv[1]) == "--settings";
        const bool filelessReadOnly = argc == 2 && wxString(argv[1]) == "--fileless-ro";
        const bool failedReload = argc == 2 && wxString(argv[1]) == "--failed-reload";
        const bool failedRequest = argc == 2 && wxString(argv[1]) == "--failed-request";
        const bool chooser = argc == 2 && wxString(argv[1]).StartsWith("--chooser-");
        const bool chooserEncoding = chooser && wxString(argv[1]) == "--chooser-encoding";
        const auto directory = TestFiles::TemporaryDirectory();
        const auto config = directory / "readonly-default.ini";
        TestFiles::WriteBytes(config,
                              std::string("[Settings]\nWarnLineEndings=0\n[Settings2]\nReadOnlyMode=") +
                                  (filelessReadOnly || failedReload || failedRequest || chooser ? "0\n" : "1\n"));
        settings_ = settingsProcess ? std::make_unique<SettingsStore>()
                                    : std::make_unique<SettingsStore>(TestFiles::Filename(config));
        if (settingsProcess) AppLocalization::Initialize(settings_->values.uiLanguage);
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, directory, filelessReadOnly, failedReload, chooser,
                                              chooserEncoding, settingsProcess, failedRequest](bool presented) {
            try {
                Require(presented, "owned default-readonly editor is presented");
                if (settingsProcess) {
                    if (settings_->values.uiLanguage != 1033)
                        Require(frame->GetMenuBar()->GetMenuLabelText(0) != "File",
                                "Chinese cases render an actual translated File menu");
                    SettingsLifecycle(frame, wxString(argv[2]) == "1", wxString(argv[3]) == "explicit");
                    result_ = 0;
                    frame->Close();
                    return;
                }
                auto* editor = frame->Editor();
                Require(!editor->Send(Scintilla::Message::GetReadOnly), "default applies to file loads, not New");
                if (filelessReadOnly) {
                    Require(frame->OpenRestartDocument({}, std::nullopt, std::nullopt, true, 0, 0).status ==
                                OpenStatus::Opened,
                            "fileless /ro startup succeeds");
                    Type(frame);
                    Require(TestEditor::Text(editor) == "x", "fileless /ro keeps the untitled document editable");
                    editor->Send(Scintilla::Message::Undo);
                    Require(frame->NewDocument(), "New remains available before the one-shot file load");
                    Require(frame->Open(std::nullopt).status == OpenStatus::Cancelled &&
                                frame->Open(TestFiles::Filename(directory / "missing")).status == OpenStatus::Failed,
                            "unsuccessful loads preserve pending one-shot /ro");
                }
                const auto source = directory / "default-中文.txt";
                TestFiles::WriteBytes(source, "alpha\r\n");
                Require(frame->Open(TestFiles::Filename(source)).status == OpenStatus::Opened,
                        "default fixture loads successfully");
                std::string expectedText = "alpha\r\n";
                if (failedRequest) {
                    WindowRequest request;
                    request.startup = TestFiles::Filename(directory / "failed-request-missing.txt");
                    request.readOnly = true;
                    {
                        NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL);
                        Require(frame->ReceiveWindowRequest(request) == OpenStatus::Failed && driver.errors == 1,
                                "failed incoming /ro request reports its native load error");
                    }
                    Require(frame->DocumentPath() == TestFiles::Filename(source) &&
                                TestEditor::Text(editor) == expectedText,
                            "failed incoming request preserves the current document");
                    const auto other = directory / "after-failed-request.txt";
                    TestFiles::WriteBytes(other, "second\n");
                    Require(frame->Open(TestFiles::Filename(other)).status == OpenStatus::Opened,
                            "another file loads after the failed incoming request");
                    expectedText = "second\n";
                }
                if (chooser) {
                    NativeKeys::Shortcut(frame, WXK_F10, false);
                    NativeDialogs::FileCommandDriver driver(NativeDialogs::FileDialogProfile::Open, wxID_CANCEL,
                                                            TestFiles::Filename(source));
                    const auto result = chooserEncoding ? frame->OpenAs(FileEncoding::Utf8) : frame->Open();
                    Require(result.status == OpenStatus::Opened && driver.choosers == 1,
                            "native chooser reopens the current path");
                }
                if (failedReload) {
                    Type(frame);
                    editor->Send(Scintilla::Message::Undo);
                    NativeKeys::Shortcut(frame, WXK_F10, false);
                    const auto history = editor->Send(Scintilla::Message::GetUndoActions);
                    const auto encoding = frame->DocumentEncoding();
                    const auto eol = editor->Send(Scintilla::Message::GetEOLMode);
                    std::filesystem::remove(source);
                    Require(frame->ReloadCurrentFile().status == OpenStatus::Failed &&
                                TestEditor::Text(editor) == expectedText &&
                                frame->DocumentPath() == TestFiles::Filename(source) &&
                                frame->DocumentEncoding() == encoding &&
                                editor->Send(Scintilla::Message::GetEOLMode) == eol &&
                                editor->Send(Scintilla::Message::GetUndoActions) == history &&
                                editor->Send(Scintilla::Message::GetReadOnly),
                            "failed protected reload retains document, format and history");
                    NativeKeys::Shortcut(frame, WXK_F10, false);
                    Require(editor->Send(Scintilla::Message::CanRedo), "F10 after failure restores retained Redo");
                    const auto other = directory / "after-failed-reload.txt";
                    TestFiles::WriteBytes(other, "second\n");
                    Require(frame->Open(TestFiles::Filename(other)).status == OpenStatus::Opened,
                            "different file loads after failed protected reload");
                    expectedText = "second\n";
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
                    Require(frame->Open(TestFiles::Filename(other)).status == OpenStatus::Opened,
                            "next different file loads successfully");
                    Type(frame);
                    Require(TestEditor::Text(editor) == "xsecond\n", "one-shot /ro is consumed by the first file load");
                }
                if (!filelessReadOnly && !failedReload && !failedRequest && !chooser) {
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
                        Require(frame->Open(TestFiles::Filename(other)).status == OpenStatus::Cancelled &&
                                    driver.prompts == 1 && driver.choosers == 0,
                                "native Cancel rejects replacement of the edited default-protected document");
                    }
                    Require(TestEditor::Text(editor) == "xalpha\r\n" && !editor->Send(GetReadOnly) &&
                                frame->DocumentPath() == TestFiles::Filename(source) &&
                                frame->DocumentEncoding() == encoding && editor->Send(GetEOLMode) == eol &&
                                editor->Send(GetUndoActions) == history && editor->Send(GetUndoCurrent) == cursor,
                            "cancel retains bytes, identity, format, released F10 and complete history");
                    NativeKeys::Shortcut(frame, WXK_F10, false);
                    NativeKeys::Shortcut(frame, 'Z', true);
                    Require(TestEditor::Text(editor) == "xalpha\r\n" && !editor->Send(CanUndo),
                            "default mode blocks Undo without discarding the edit history");
                    NativeSearch::Command(frame, wxID_SAVE);
                    Require(TestFiles::Bytes(source) == "xalpha\r\n" && !editor->Send(GetModify) &&
                                editor->Send(GetReadOnly),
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
                                frame->Open(TestFiles::Filename(other)).status == OpenStatus::Opened &&
                                editor->Send(GetReadOnly),
                            "New remains writable and the next successful file reapplies the default");
                }
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Editor()->Send(Scintilla::Message::SetReadOnly, 0);
            frame->Editor()->Send(Scintilla::Message::SetSavePoint);
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ReadOnlyDefaultApp);
