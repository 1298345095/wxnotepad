#include "app/editor_frame.h"
#include "app/localization.h"
#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "file_command_driver.h"
#include "native_key_helpers.h"
#include "syntax_menu_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <memory>
#include <format>
#include <cstdio>
#include <tuple>
#include <wx/timer.h>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
class ReloadResponse final : public wxTimer {
public:
    int saveChoice = wxID_YES;
    int lossChoice = wxID_CANCEL;
    int prompts = 0;
    int losses = 0;
    int choosers = 0;
    int errors = 0;
    ReloadResponse() { Start(30); }
    int Response(const wxString& title) {
        if (title == wxGetTranslation("Save changes?")) {
            ++prompts;
            return saveChoice;
        }
        if (title == wxGetTranslation("Encoding character loss")) {
            ++losses;
            return lossChoice;
        }
        if (title == wxGetTranslation("Save As") || title == wxGetTranslation("Save file")) {
            ++choosers;
            return wxID_CANCEL;
        }
        if (title == wxGetTranslation("Could not reload file")) {
            ++errors;
            return wxID_OK;
        }
        return wxID_NONE;
    }
    void Notify() override {
        // Encoding warnings use the application's real wx dialog and buttons;
        // native message boxes below belong to the platform toolkit instead.
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsModal() || (!dialog->FindWindow(wxID_OK) && !dialog->FindWindow(wxID_CANCEL)))
                continue;
            const int answer = Response(dialog->GetTitle());
            if (answer == wxID_NONE) continue;
            Stop();
            NativeSearch::Click(dialog, answer);
            Start(30);
            return;
        }
#ifdef __WXMSW__
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                if (!IsWindowVisible(window)) return TRUE;
                auto& driver = *reinterpret_cast<ReloadResponse*>(data);
                wchar_t title[256]{};
                GetWindowTextW(window, title, static_cast<int>(std::size(title)));
                const int answer = driver.Response(title);
                if (answer == wxID_NONE) return TRUE;
                if (driver.choosers)
                    PostMessageW(window, WM_COMMAND, IDCANCEL, 0);
                else
                    SendMessageW(window, TDM_CLICK_BUTTON,
                                 answer == wxID_YES  ? IDYES
                                 : answer == wxID_NO ? IDNO
                                 : answer == wxID_OK ? IDOK
                                                     : IDCANCEL,
                                 0);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(this));
#elif defined(__WXGTK__)
        GList* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (!gtk_widget_get_visible(widget) || !GTK_IS_DIALOG(widget)) continue;
            const auto title = wxString::FromUTF8(gtk_window_get_title(GTK_WINDOW(widget)));
            const int answer = Response(title);
            if (answer != wxID_NONE)
                NativeDialogs::Respond(widget, answer == wxID_YES  ? GTK_RESPONSE_YES
                                               : answer == wxID_NO ? GTK_RESPONSE_NO
                                               : answer == wxID_OK ? GTK_RESPONSE_OK
                                                                   : GTK_RESPONSE_CANCEL);
        }
        g_list_free(windows);
#endif
    }
};
int ReloadCommand(EditorFrame* frame) {
    return frame->GetMenuBar()->FindMenuItem(wxGetTranslation("&File"),
                                             wxGetTranslation("With File &Variables\tAlt+F8").BeforeFirst('\t'));
}
std::string Sample(int tab, int indent, std::string_view body) {
    const auto header = std::format("# -*- mode: python; coding: windows-1251; tab-width: {}; "
                                    "c-basic-indent: {}; indent-tabs-mode: nil -*-\r\n",
                                    tab, indent);
    std::string bytes = header + std::string(body) + "\r\n";
    constexpr int BodyLines = 100;
    constexpr int LongLineCharacters = 180;
    for (int line = 0; line < BodyLines; ++line)
        bytes += std::string(LongLineCharacters, 'a') + "\r\n";
    return bytes;
}
void ReloadConfiguredFile(EditorFrame* frame, SettingsStore& settings) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("file-variables.txt");
    const auto initial = Sample(7, 3, "\xc0\xff");
    const auto changed = Sample(9, 5, "\xc1\xfe");
    TestFiles::WriteBytes(path, initial);
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "independent original sample opens");
    const auto preferences = settings.values.encoding;
    const auto initialEncoding = preferences.noEncodingTags ? FileEncoding::Windows1252 : FileEncoding::Windows1251;
    Require(frame->DocumentEncoding() == initialEncoding &&
                frame->Editor()->Send(GetTabWidth) == (preferences.noFileVariables ? 4 : 7) &&
                frame->Editor()->Send(GetIndent) == (preferences.noFileVariables ? 4 : 3) &&
                frame->Editor()->Send(GetUseTabs) == preferences.noFileVariables &&
                TestEditor::Text(frame) == Sample(7, 3, preferences.noEncodingTags ? "Àÿ" : "Ая"),
            "each original flag combination selects its own initial codec and indentation");
    TestSyntax::SelectScheme(frame, "C/C++");
    auto* editor = frame->Editor();
    editor->Send(SetSel, 280, 160);
    editor->Send(LineScroll, 0, 35);
    editor->Send(SetXOffset, 24);
    const auto top = editor->Send(GetFirstVisibleLine);
    const auto horizontal = editor->Send(GetXOffset);
    TestFiles::WriteBytes(path, changed);
    NativeKeys::Shortcut(frame, WXK_F8, false, true);
    Require(frame->DocumentEncoding() == FileEncoding::Windows1251 && editor->Send(GetTabWidth) == 9 &&
                editor->Send(GetIndent) == 5 && !editor->Send(GetUseTabs) &&
                TestEditor::Text(frame) == Sample(9, 5, "Бю"),
            "Alt+F8 temporarily applies the declared source encoding and file indentation");
    Require(editor->Send(GetAnchor) == 280 && editor->Send(GetCurrentPos) == 160 &&
                editor->Send(GetFirstVisibleLine) == top && editor->Send(GetXOffset) == horizontal &&
                !frame->DocumentIsModified() && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                TestFiles::Bytes(path) == changed && TestSyntax::SchemeSelected(frame, "C/C++"),
            "successful reload retains manual scheme/view, establishes its savepoint and never rewrites bytes");
    Require(settings.values.encoding == preferences, "temporary metadata application never changes settings");
    const auto copy = TestFiles::TemporaryDirectory("file-variables-copy.txt");
    Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved && TestFiles::Bytes(copy) == changed,
            "actual Save Copy uses the reloaded CP1251 current format");
    const auto followup = TestFiles::TemporaryDirectory("file-variables-followup.txt");
    TestFiles::WriteBytes(followup, Sample(11, 6, "\xc2\xfd"));
    Require(frame->Open(TestFiles::Filename(followup)).status == OpenStatus::Opened &&
                frame->DocumentEncoding() == initialEncoding &&
                editor->Send(GetTabWidth) == (preferences.noFileVariables ? 4 : 11) &&
                editor->Send(GetIndent) == (preferences.noFileVariables ? 4 : 6) &&
                editor->Send(GetUseTabs) == preferences.noFileVariables &&
                TestEditor::Text(frame) == Sample(11, 6, preferences.noEncodingTags ? "Âý" : "Вэ"),
            "subsequent ordinary Open restores its original flag combination");
    std::puts("PASS: Alt+F8 source/current encoding, indentation, view, Save Copy and restored flags");
}
auto DocumentState(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    return std::tuple(TestEditor::Text(frame), frame->DocumentPath(), frame->DocumentEncoding(),
                      frame->DocumentHasBom(), frame->DocumentIsModified(), editor->Send(CanUndo),
                      editor->Send(CanRedo), editor->Send(GetAnchor), editor->Send(GetCurrentPos),
                      editor->Send(GetFirstVisibleLine), editor->Send(GetXOffset), editor->Send(GetReadOnly),
                      editor->Send(GetTabWidth), editor->Send(GetIndent), editor->Send(GetUseTabs));
}
void CancelReload(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("cancel-file-variables.txt");
    const auto original = Sample(7, 3, "\xc0\xff");
    TestFiles::WriteBytes(path, original);
    Require(frame->Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "cancel source opens");
    auto* editor = frame->Editor();
    editor->Send(BeginUndoAction);
    editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("first"));
    editor->Send(EndUndoAction);
    editor->Send(BeginUndoAction);
    editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("second"));
    editor->Send(EndUndoAction);
    editor->Send(Undo);
    editor->Send(SetSel, 280, 160);
    editor->Send(SetFirstVisibleLine, 35);
    editor->Send(SetXOffset, 24);
    const auto before = DocumentState(frame);
    Require(frame->DocumentIsModified() && editor->Send(CanUndo) && editor->Send(CanRedo),
            "cancel sample owns both Undo and Redo history");
    TestFiles::WriteBytes(path, Sample(9, 5, "\xc1\xfe"));
    const auto disk = TestFiles::Bytes(path);
    ReloadResponse driver;
    driver.saveChoice = wxID_CANCEL;
    NativeSearch::Command(frame, ReloadCommand(frame));
    driver.Stop();
    Require(driver.prompts == 1 && driver.choosers == 0 && DocumentState(frame) == before &&
                TestFiles::Bytes(path) == disk,
            "Alt+F8 Save Cancel retains document, actual history, view and disk without a chooser");
    editor->Send(Undo);
    const auto text = Sample(7, 3, frame->DocumentEncoding() == FileEncoding::Windows1252 ? "Àÿ" : "Ая");
    Require(TestEditor::Text(frame) == text, "cancel retained the real Undo result");
    editor->Send(Redo);
    Require(TestEditor::Text(frame) == "first" + text, "cancel retained the real Redo result");
    editor->Send(SetSavePoint);
    std::puts("PASS: Alt+F8 Save Cancel retains actual Undo/Redo and complete public state");
}
void CancelEncodingLoss(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("loss-cancel-file-variables.txt");
    TestFiles::WriteBytes(path, Sample(7, 3, "\xc0\xff"));
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Windows1251).status == OpenStatus::Opened,
            "loss-cancel original CP1251 source opens");
    auto* editor = frame->Editor();
    const std::string extra = "🙂";
    editor->Send(BeginUndoAction);
    editor->Send(AppendText, extra.size(), reinterpret_cast<intptr_t>(extra.data()));
    editor->Send(EndUndoAction);
    editor->Send(BeginUndoAction);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(EndUndoAction);
    editor->Send(Undo);
    editor->Send(SetSel, 280, 160);
    editor->Send(SetFirstVisibleLine, 35);
    editor->Send(SetXOffset, 24);
    const auto before = DocumentState(frame);
    const auto rich = TestEditor::Text(frame);
    const auto disk = Sample(9, 5, "\xc1\xfe");
    TestFiles::WriteBytes(path, disk);
    ReloadResponse driver;
    NativeSearch::Command(frame, ReloadCommand(frame));
    driver.Stop();
    Require(driver.prompts == 1 && driver.losses == 1 && driver.choosers == 0 && DocumentState(frame) == before &&
                TestFiles::Bytes(path) == disk,
            "loss Cancel terminates Alt+F8 immediately with no Save As and preserves all document state");
    editor->Send(Undo);
    Require(TestEditor::Text(frame) == Sample(7, 3, "Ая"), "loss Cancel retains actual Undo text");
    editor->Send(Redo);
    Require(TestEditor::Text(frame) == rich, "loss Cancel retains actual Redo rich text");
    editor->Send(SetSavePoint);
    std::puts("PASS: approved loss Cancel stops reload without extra Save As and retains actual history");
}
void SaveDecisions(EditorFrame* frame) {
    using enum Scintilla::Message;
    for (const int choice : {wxID_NO, wxID_YES}) {
        const auto path =
            TestFiles::TemporaryDirectory(choice == wxID_NO ? "discard-metadata.txt" : "save-metadata.txt");
        const auto initial = Sample(7, 3, "\xc0\xff");
        const auto external = Sample(9, 5, "\xc1\xfe");
        TestFiles::WriteBytes(path, initial);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Windows1252).status == OpenStatus::Opened,
                "save decision starts with independent CP1252 source bytes");
        auto* editor = frame->Editor();
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(SetSel, 280, 160);
        editor->Send(SetFirstVisibleLine, 35);
        editor->Send(SetXOffset, 24);
        const auto top = editor->Send(GetFirstVisibleLine);
        const auto horizontal = editor->Send(GetXOffset);
        TestFiles::WriteBytes(path, external);
        ReloadResponse driver;
        driver.saveChoice = choice;
        NativeSearch::Command(frame, ReloadCommand(frame));
        driver.Stop();
        const auto expectedBytes = choice == wxID_YES ? initial + "!" : external;
        const auto expectedText = choice == wxID_YES ? Sample(7, 3, "Ая") + "!" : Sample(9, 5, "Бю");
        Require(
            driver.prompts == 1 && !driver.choosers && !driver.losses && TestFiles::Bytes(path) == expectedBytes &&
                TestEditor::Text(frame) == expectedText && frame->DocumentEncoding() == FileEncoding::Windows1251 &&
                !frame->DocumentIsModified() && !editor->Send(CanUndo) && !editor->Send(CanRedo) &&
                editor->Send(GetAnchor) == 280 && editor->Send(GetCurrentPos) == 160 &&
                editor->Send(GetFirstVisibleLine) == top && editor->Send(GetXOffset) == horizontal,
            "Save writes the current format before re-reading; Discard reads external bytes with the original view");
    }
    std::puts("PASS: native Save/Discard load decisions, independent bytes, savepoint and original view");
}
void AcceptEncodingLoss(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("loss-accept-metadata.txt");
    const auto initial = Sample(7, 3, "\xc0\xff");
    TestFiles::WriteBytes(path, initial);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Windows1251).status == OpenStatus::Opened,
            "accepted loss starts with CP1251");
    auto* editor = frame->Editor();
    const std::string extra = "漢";
    editor->Send(AppendText, extra.size(), reinterpret_cast<intptr_t>(extra.data()));
    TestFiles::WriteBytes(path, Sample(9, 5, "\xc1\xfe"));
    ReloadResponse driver;
    driver.lossChoice = wxID_OK;
    NativeSearch::Command(frame, ReloadCommand(frame));
    driver.Stop();
    Require(driver.prompts == 1 && driver.losses == 1 && !driver.choosers && TestFiles::Bytes(path) == initial + "?" &&
                TestEditor::Text(frame) == Sample(7, 3, "Ая") + "?" && !frame->DocumentIsModified() &&
                !editor->Send(CanUndo) && !editor->Send(CanRedo),
            "accepted existing CP1251 BMP loss saves its literal placeholder before the new read");
    std::puts("PASS: accepted existing encoding-loss Save followed by metadata reload");
}
void FailedReads(EditorFrame* frame) {
    using enum Scintilla::Message;
    for (const bool dirty : {false, true}) {
        const auto path =
            TestFiles::TemporaryDirectory(dirty ? "missing-dirty-metadata.txt" : "missing-clean-metadata.txt");
        const auto moved =
            TestFiles::TemporaryDirectory(dirty ? "moved-dirty-metadata.txt" : "moved-clean-metadata.txt");
        const auto source = Sample(7, 3, "\xc0\xff");
        Require(!frame->DocumentIsModified(), "failed-read preparation starts after a completed prior operation");
        TestFiles::WriteBytes(path, source);
        Require(frame->Open(TestFiles::Filename(path), FileEncoding::Windows1252).status == OpenStatus::Opened,
                "read-failure source opens");
        auto* editor = frame->Editor();
        if (dirty) {
            editor->Send(BeginUndoAction);
            editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("dirty"));
            editor->Send(EndUndoAction);
            editor->Send(BeginUndoAction);
            editor->Send(InsertText, 0, reinterpret_cast<intptr_t>("redo"));
            editor->Send(EndUndoAction);
            editor->Send(Undo);
        }
        editor->Send(SetSel, 280, 160);
        editor->Send(SetFirstVisibleLine, 35);
        editor->Send(SetXOffset, 24);
        const auto before = DocumentState(frame);
        std::filesystem::rename(path, moved);
        ReloadResponse driver;
        driver.saveChoice = wxID_NO;
        NativeSearch::Command(frame, ReloadCommand(frame));
        driver.Stop();
        Require(driver.errors == 1 && driver.prompts == static_cast<int>(dirty) && DocumentState(frame) == before &&
                    !std::filesystem::exists(path) && TestFiles::Bytes(moved) == source,
                "failed clean/dirty reads retain the pre-read state and independent source bytes");
        if (dirty) {
            editor->Send(Undo);
            Require(TestEditor::Text(frame) == Sample(7, 3, "Àÿ"), "failed read retained real Undo text");
            editor->Send(Redo);
            Require(TestEditor::Text(frame) == "dirty" + Sample(7, 3, "Àÿ"), "failed read retained real Redo text");
            editor->Send(SetSavePoint);
        }
        const auto copy = TestFiles::TemporaryDirectory(dirty ? "failed-dirty-copy.txt" : "failed-clean-copy.txt");
        Require(frame->SaveCopy(TestFiles::Filename(copy)).status == SaveStatus::Saved &&
                    TestFiles::Bytes(copy) == (dirty ? "dirty" + source : source),
                "failed load keeps the old current codec and exact Save Copy bytes");
    }
    std::puts("PASS: clean/dirty failed native reads preserve document, actual history and current Save bytes");
}
void ReadOnlyAndUntitled(EditorFrame* frame) {
    using enum Scintilla::Message;
    const auto path = TestFiles::TemporaryDirectory("readonly-metadata.txt");
    const auto source = Sample(7, 3, "\xc0\xff");
    TestFiles::WriteBytes(path, source);
    struct RestorePermissions {
        std::filesystem::path path;
        std::filesystem::perms permissions;
        ~RestorePermissions() {
            std::error_code error;
            std::filesystem::permissions(path, permissions, error);
            if (error) DiagnosticPrint::Print(stderr, "FAIL: restore owned read-only fixture: {}\n", error.message());
        }
    } restore{path, std::filesystem::status(path).permissions()};
    std::filesystem::permissions(path, std::filesystem::perms::owner_read);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Windows1252).status == OpenStatus::Opened &&
                frame->Editor()->Send(GetReadOnly),
            "native read-only source opens protected");
    NativeKeys::Shortcut(frame, WXK_F8, false, true);
    Require(frame->Editor()->Send(GetReadOnly) && TestEditor::Text(frame) == Sample(7, 3, "Ая") &&
                frame->DocumentEncoding() == FileEncoding::Windows1251 && frame->Editor()->Send(GetTabWidth) == 7 &&
                frame->Editor()->Send(GetIndent) == 3 && !frame->Editor()->Send(GetUseTabs) &&
                TestFiles::Bytes(path) == source,
            "read-only Alt+F8 applies source metadata while retaining protection and disk bytes");
    Require(frame->NewDocument(), "clean protected document can become untitled");
    auto* editor = frame->Editor();
    editor->Send(AddText, 5, reinterpret_cast<intptr_t>("dirty"));
    const auto before = DocumentState(frame);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->IsEnabled(ReloadCommand(frame)), "dirty untitled also disables metadata reload");
    ReloadResponse driver;
    NativeKeys::Shortcut(frame, WXK_F8, false, true);
    driver.Stop();
    Require(DocumentState(frame) == before && driver.prompts == 0 && driver.choosers == 0,
            "dirty untitled native Alt+F8 is a no-op without prompting");
    editor->Send(SetSavePoint);
    std::puts("PASS: native read-only file and clean/dirty untitled metadata reload boundaries");
}
class ReloadFileVariablesApp final : public wxApp {
public:
    bool OnInit() override {
        const wxString flags = argc > 1 ? argv[1] : wxString("11");
        const int language = argc > 2 ? wxAtoi(argv[2]) : 1033;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        const auto ini = TestFiles::TemporaryDirectory("reload-file-variables.ini");
        const auto configuration =
            std::format("[Settings]\nSaveSettings=0\nDefaultEncoding=1252\nLoadANSIasUTF8=0\nLoadASCIIasUTF8=0\n"
                        "NoEncodingTags={}\nDetectIndentation=0\nFixLineEndings=0\nFixTrailingBlanks=0\n"
                        "FileWatchingMode=0\n[Settings2]\nNoFileVariables={}\nUILanguage={}\n",
                        static_cast<int>(flags[1] == '1'), static_cast<int>(flags[0] == '1'), language);
        TestFiles::WriteBytes(ini, configuration);
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        settings_->values.fileWatching.mode = FileWatchingMode::None;
        settings_->values.encoding.defaultEncoding = 1252;
        settings_->values.encoding.loadANSIasUTF8 = false;
        settings_->values.encoding.loadASCIIasUTF8 = false;
        settings_->values.encoding.noFileVariables = flags[0] == '1';
        settings_->values.encoding.noEncodingTags = flags[1] == '1';
        settings_->values.indentation.detectIndentation = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, language, ini, configuration](bool ready) {
            try {
                Require(ready, "reload fixture is presented on its private native display");
                const int id = ReloadCommand(frame);
                Require(id != wxNOT_FOUND, "Reload contains the approved With File Variables command");
                auto* item = frame->GetMenuBar()->FindItem(id);
                const auto label = wxString::FromUTF8(language == 2052   ? "应用文件变量(&V)\tAlt+F8"
                                                      : language == 1028 ? "套用檔案變數(&V)\tAlt+F8"
                                                                         : "With File &Variables\tAlt+F8");
                if (item->GetItemLabel() != label)
                    DiagnosticPrint::Print(stderr, "Menu label actual: '{}' expected: '{}'\n",
                                           item->GetItemLabel().utf8_str().data(), label.utf8_str().data());
                Require(item->GetItemLabel() == label, "approved three-language caption retains mnemonic and Alt+F8");
                Require(item->GetMenu()->FindItemByPosition(7) == item &&
                            item->GetMenu()->FindItemByPosition(6)->IsSeparator(),
                        "metadata reload occupies the original slot immediately after the separator");
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(!item->IsEnabled(), "untitled document disables With File Variables");
                NativeKeys::Shortcut(frame, WXK_F8, false, true);
                Require(frame->DocumentPath().empty() && !frame->DocumentIsModified(),
                        "untitled Alt+F8 leaves the document unchanged");
                std::puts("PASS: approved Reload menu and untitled native Alt+F8");
#ifdef __WXMSW__
                int ime = wxNOT_FOUND;
                if (language == 1033 && settings_->values.encoding.noFileVariables &&
                    settings_->values.encoding.noEncodingTags) {
                    ime = frame->GetMenuBar()->FindMenuItem(wxGetTranslation("Sett&ings"),
                                                            wxGetTranslation("Use &Inline Mode IME"));
                    Require(ime != wxNOT_FOUND && frame->GetMenuBar()->IsChecked(ime),
                            "actual Advanced Settings exposes the initially inline IME choice");
                    NativeSearch::Command(frame, ime);
                    Require(frame->Editor()->Send(Scintilla::Message::GetIMEInteraction) ==
                                    std::to_underlying(Scintilla::IMEInteraction::Windowed) &&
                                !frame->GetMenuBar()->IsChecked(ime),
                            "actual Advanced command switches live native IME to Windowed");
                }
#endif
                ReloadConfiguredFile(frame, *settings_);
#ifdef __WXMSW__
                if (ime != wxNOT_FOUND) {
                    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                    Require(frame->Editor()->Send(Scintilla::Message::GetIMEInteraction) ==
                                    std::to_underlying(Scintilla::IMEInteraction::Windowed) &&
                                !frame->GetMenuBar()->IsChecked(ime),
                            "Alt+F8 and ordinary Open preserve the live native IME selection");
                    std::puts("PASS: Advanced IME choice survives native Alt+F8 and ordinary Open");
                }
#endif
                CancelReload(frame);
                CancelEncodingLoss(frame);
                SaveDecisions(frame);
                AcceptEncodingLoss(frame);
                FailedReads(frame);
                ReadOnlyAndUntitled(frame);
                Require(TestFiles::Bytes(ini) == configuration,
                        "native reload flows never overwrite the persisted disable configuration");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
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
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(ReloadFileVariablesApp);
