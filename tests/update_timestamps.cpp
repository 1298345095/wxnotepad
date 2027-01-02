#include "diagnostics/print.h"
#include "app/localization.h"
#include "native_key_helpers.h"
#include "encoded_file_helpers.h"
#include "settings/settings_store.h"
#include "native_fixture.h"
#include <wx/ffile.h>
#include <wx/modalhook.h>
#include <wx/msgdlg.h>
#include <stdexcept>
#include <utility>
#include <array>
#include <ctime>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw NativeFixture::Failure(message);
}
class Feedback final : public wxModalDialogHook {
public:
    Feedback() { Register(); }
    int Count() const { return count_; }
    const wxString& LastMessage() const { return lastMessage_; }
    int Enter(wxDialog* dialog) override {
        ++count_;
        if (const auto* message = wxDynamicCast(dialog, wxMessageDialog)) {
            lastMessage_ = message->GetMessage();
            return wxID_OK;
        }
#ifdef __WXGTK__
        response_.Respond(dialog, wxID_OK);
#else
        wxTheApp->CallAfter([dialog] { NativeSearch::Click(dialog, wxID_OK); });
#endif
        return wxID_NONE;
    }
#ifdef __WXGTK__
    void Exit(wxDialog* dialog) override { response_.Cancel(dialog); }
#endif

private:
    int count_ = 0;
    wxString lastMessage_;
#ifdef __WXGTK__
    NativeSearch::FeedbackResponse response_;
#endif
};
void Configuration(const wxString& path, const wxString& value, bool present = true) {
    wxFFile output(path, "wb");
    Require(output.IsOpened() &&
                output.Write(wxString(wxUniChar(0xfeff)) +
                                 "[Settings]\nSaveSettings=0\nWarnLineEndings=0\n[Settings2]\n" +
                                 (present ? "TimeStamp=" + value + "\n" : wxString{}),
                             wxMBConvUTF16LE()) &&
                output.Close(),
            "write original Unicode timestamp template");
}
void SelectionCases(EditorFrame* frame, int id, const wxString& configuration) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    constexpr auto before = "KEEP OLD END\nOLD TAIL\nOLD LAST";
    Feedback feedback;
    Configuration(configuration, "C | UPDATED");
    TestEditor::ResetStream(editor, "C\nC\nC");
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
    editor->Send(SetRectangularSelectionAnchor, 0);
    editor->Send(SetRectangularSelectionCaret, 2);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(editor) == "C\nC\nC" && !editor->Send(CanUndo),
            "a zero-width rectangle cannot update timestamps throughout the document");
    TestEditor::RequireThinRectangleUnchanged(
        editor, [&] { NativeSearch::Command(frame, id); }, "a cleared column cannot update all timestamps");
    Configuration(configuration, "OLD | UPDATED");
    TestEditor::ResetStream(editor, "OLD\n\nOLD", 4, 4);
    editor->SelectLines();
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "OLD\n\nOLD" && !editor->Send(CanUndo),
            "a selected empty line does not update timestamps outside the selection");
    for (const auto [anchor, caret] : {std::pair{5, 8}, std::pair{8, 5}}) {
        TestEditor::ResetStream(editor, before, anchor, caret);
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(frame) == "KEEP UPDATED END\nOLD TAIL\nOLD LAST",
                "timestamp command updates only the selected existing marker");
        TestEditor::RequireSelection(editor, 5, 12, "original reverse and forward replacement selects forward");
        editor->Send(Undo);
        Require(TestEditor::Text(frame) == before && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "one Undo restores timestamp source and save point");
        TestEditor::RequireSelection(editor, anchor, caret, "Undo restores original directed timestamp selection");
        editor->Send(Redo);
        Require(TestEditor::Text(frame) == "KEEP UPDATED END\nOLD TAIL\nOLD LAST",
                "one Redo reapplies only the timestamp replacement");
        TestEditor::RequireSelection(editor, 5, 5, "original Redo collapses at the replaced marker start");
    }
    TestEditor::ResetStream(editor, before, 5, 8);
    editor->Send(AddSelection, 16, 13);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END\nUPDATED TAIL\nOLD LAST" && editor->Send(GetSelections) == 1,
            "timestamps update only the main selection and collapse multiple selections");
    TestEditor::RequireSelection(editor, 13, 20, "main replacement retains its updated forward range");
    editor->Send(Undo);
    Require(TestEditor::Text(frame) == before && editor->Send(GetSelections) == 2 && !editor->Send(GetModify),
            "one Undo restores multiple timestamp ranges and save point");
    TestEditor::ResetStream(editor, before);
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
    editor->Send(SetRectangularSelectionAnchor, 5);
    editor->Send(SetRectangularSelectionCaret, 16);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == before && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(GetSelections) == 2,
            "rectangular timestamp command warns without changing text, selections or history");
    TestEditor::RequireSelection(editor, 5, 16, "rejected rectangle keeps its anchor and caret");
    TestEditor::ResetStream(editor, before, 0, 0);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsEnabled(id), "original timestamp command remains enabled on read-only documents");
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == before && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "read-only timestamp invocation retains text, save point and history");
    editor->Send(SetReadOnly, 0);
    TestEditor::ResetStream(editor, "KEEP", 2, 2);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "unmatched timestamp command leaves text and history unchanged");
    TestEditor::RequireSelection(editor, 2, 2, "unmatched timestamp command retains caret");
    TestEditor::ResetStream(editor, before, 0, 0);
    NativeKeys::Shortcut(frame, WXK_F5, false, false, true);
    Require(TestEditor::Text(frame) == "KEEP UPDATED END\nUPDATED TAIL\nUPDATED LAST",
            "native Shift F5 invokes the same whole-document timestamp update");
    const auto updated = TestEditor::Text(frame);
    NativeKeys::Shortcut(frame, WXK_F5, false, true, true);
    Require(TestEditor::Text(frame) == updated, "extra Alt does not invoke timestamp update");
    std::puts("PASS: selected/reverse/main/rectangle/read-only/no-match/history and native Shift F5");
}
void RegexTemplateCases(EditorFrame* frame, int id, const wxString& configuration) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Feedback feedback;
    Configuration(configuration, "(OLD) | NEW");
    TestEditor::ResetStream(editor, "KEEP OLD END", 0, 0);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "timestamp templates retain the original legacy regex parentheses semantics");
    Configuration(configuration, R"(\(OLD\) | \1-DONE)");
    TestEditor::ResetStream(editor, "KEEP OLD $Date: old $ END", 0, 0);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD-DONE $Date: old-DONE $ END",
            "timestamp regex captures and case-insensitive matching follow native original literals");
    std::puts("PASS: original legacy-regex template syntax and replacement backreferences");
}
void TemplateCases(EditorFrame* frame, int id, const wxString& configuration) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Feedback feedback;
    for (const auto& value : {"", "\"\"", "OLD", " | NEW", "OLD | "}) {
        Configuration(configuration, value);
        TestEditor::ResetStream(editor, "KEEP OLD END", 4, 4);
        const auto count = feedback.Count();
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    feedback.Count() == count,
                "empty fields and absent separators retain original silent no-op behavior");
        TestEditor::RequireSelection(editor, 4, 4, "incomplete template retains original caret");
    }
    for (const auto& value : {"  OLD  |  NEW  ", "\"OLD | NEW\"", "OLD | NEW | END"}) {
        Configuration(configuration, value);
        TestEditor::ResetStream(editor, "KEEP OLD END", 0, 0);
        NativeSearch::Command(frame, id);
        const auto expected = wxString(value).Contains("NEW | END") ? "KEEP NEW | END END" : "KEEP NEW END";
        Require(TestEditor::Text(frame) == expected,
                "first separator and original space/quote parsing retain native literals");
    }
    Configuration(configuration, "\tOLD\t | NEW");
    TestEditor::ResetStream(editor, "KEEP OLD END", 0, 0);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify),
            "timestamp find trimming does not remove the original trailing tab");
    Configuration(configuration, "OLD | " + wxString('N', 260));
    TestEditor::ResetStream(editor, "AOLDZ", 0, 0);
    NativeSearch::Command(frame, id);
    constexpr size_t ObservedTruncatedReplacementLength = 249;
    Require(TestEditor::Text(frame) == "A" + std::string(ObservedTruncatedReplacementLength, 'N') + "Z",
            "original native 255 UTF-16-unit template truncation is retained");
    Configuration(configuration, "[ | NEW");
    TestEditor::ResetStream(editor, "KEEP OLD END", 4, 4);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "malformed regex retains pending Redo and save point");
    Configuration(configuration, "", false);
    TestEditor::ResetStream(editor, "KEEP $Date: old $ / $DATE: two $ / $Date:$", 0, 0);
    // Independent CRT samples retain the native formatter's process-local TZ and DST rules.
    const auto before = std::time(nullptr);
    NativeSearch::Command(frame, id);
    const auto after = std::time(nullptr);
    const auto actual = TestEditor::Text(frame);
    Require(actual.starts_with("KEEP $Date: ") && actual.ends_with(" / $Date:$"),
            "missing TimeStamp uses original default and retains empty date marker");
    constexpr size_t OriginalTimestampTextBytes = 28;
    const auto stamp = actual.substr(5, OriginalTimestampTextBytes);
    Require(actual == "KEEP " + stamp + " / " + stamp + " / $Date:$",
            "default uses one sampled local clock value for both matching markers");
    std::tm calendar{};
    Require(std::sscanf(stamp.c_str(), "$Date: %d/%d/%d %d:%d:%d $", &calendar.tm_year, &calendar.tm_mon,
                        &calendar.tm_mday, &calendar.tm_hour, &calendar.tm_min, &calendar.tm_sec) == 6,
            "default timestamp has original local time format");
    calendar.tm_year -= 1900;
    --calendar.tm_mon;
    calendar.tm_isdst = -1;
    const auto inserted = std::mktime(&calendar);
    Require(inserted >= before && inserted <= after, "default timestamp falls within independent local-clock samples");
    std::puts("PASS: default/empty/quoted/split/bounded templates, malformed regex and live local clock");
}
void InsertionFailureCases(EditorFrame* frame, SettingsStore& settings) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Feedback feedback;
    wxString overflow;
    for (int i = 0; i < 100; ++i)
        overflow += "%Y";
    settings.values.dateTimeShort = overflow;
    settings.values.dateTimeLong = overflow;
    for (const auto* label : {"Time/Date (&Short Form)\tCtrl+F5", "Time/Date (&Long Form)\tCtrl+Shift+F5"}) {
        const auto id = frame->GetMenuBar()->GetMenu(1)->FindItem(wxMenuItem::GetLabelText(wxGetTranslation(label)));
        Require(id != wxNOT_FOUND, "the configured time/date command exists");
        TestEditor::ResetStream(editor, "KEEP OLD END", 8, 5);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 8, 5);
        const auto count = feedback.Count();
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "invalid date insertion preserves text, save point and pending Redo");
        TestEditor::RequireSelection(editor, 8, 5, "invalid date insertion preserves directed selection");
        Require(feedback.Count() == count + 1 &&
                    feedback.LastMessage() == wxGetTranslation("Invalid date/time format."),
                "invalid date insertion presents the localized format warning");
    }
}

void FormatFailureCases(EditorFrame* frame, int id, const wxString& configuration) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Feedback feedback;
    wxString overflow;
    constexpr size_t OverflowYearDirectives = 100;
    for (size_t index = 0; index < OverflowYearDirectives; ++index)
        overflow += "%Y";
    for (const auto& pattern : {overflow, wxString("%Q"), wxString("%")}) {
        Configuration(configuration, "OLD | " + pattern);
        TestEditor::ResetStream(editor, "KEEP OLD END", 8, 5);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, 8, 5);
        const auto count = feedback.Count();
        NativeSearch::Command(frame, id);
#ifndef __WXMSW__
        if (pattern != overflow) {
            Require(TestEditor::Text(frame) == "KEEP " + pattern.ToStdString() + " END" && editor->Send(GetModify),
                    "successful native Linux unknown/lone-percent formatting retains measured literal results");
            continue;
        }
#endif
        Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "real formatting failure preserves text, save point and pending Redo");
        TestEditor::RequireSelection(editor, 8, 5, "formatting failure preserves directed selection");
        Require(feedback.Count() == count + 1 &&
                    feedback.LastMessage() == wxGetTranslation("Invalid date/time format."),
                "real formatting failure presents localized invalid-format feedback");
    }
    Configuration(configuration, "OLD | OLD");
    TestEditor::ResetStream(editor, "KEEP OLD END", 0, 0);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(CanRedo),
            "approved byte-identical replacement preserves clean state and existing history");
    TestEditor::ResetStream(editor, "KEEP OLD END", 0, 0);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END!" && editor->Send(GetModify) && editor->Send(CanUndo),
            "identical timestamp replacement preserves preexisting dirty text and Undo");
    editor->Send(Undo);
    Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "identical replacement does not insert an Undo entry above the preexisting edit");
    Configuration(configuration, "OLD | " + overflow);
    TestEditor::ResetStream(editor, "KEEP OLD END", 8, 5);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(SetSel, 8, 5);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "KEEP OLD END!" && editor->Send(GetModify) && editor->Send(CanUndo),
            "format failure preserves preexisting dirty text and Undo");
    TestEditor::RequireSelection(editor, 8, 5, "format failure also preserves a dirty document's directed selection");
    editor->Send(Undo);
    Require(TestEditor::Text(frame) == "KEEP OLD END" && !editor->Send(GetModify) && !editor->Send(CanUndo),
            "format failure does not insert an Undo entry above the preexisting edit");
    std::puts("PASS: approved native format failures, platform literals and identical replacement history");
}
void PreserveTemplate(EditorFrame* frame, int id, const wxString& configuration) {
    Feedback feedback;
    const auto saveSettings =
        frame->GetMenuBar()->GetMenu(5)->FindItem(wxMenuItem::GetLabelText(wxGetTranslation("Save Settings &Now")));
    Require(saveSettings != wxNOT_FOUND, "native explicit settings-save command exists");
    for (const bool present : {true, false}) {
        Configuration(configuration, "  \"OLD | NEW\"  ", present);
        TestEditor::ResetStream(frame->Editor(), "KEEP OLD END", 0, 0);
        NativeSearch::Command(frame, id);
        NativeSearch::Command(frame, saveSettings);
        wxFFile input(configuration, "rb");
        wxString saved;
        Require(input.IsOpened() && input.ReadAll(&saved, wxMBConvUTF16LE()), "read independently saved original INI");
        Require(present ? saved.Contains("TimeStamp=  \"OLD | NEW\"  ") : !saved.Contains("TimeStamp="),
                "explicit settings save retains raw timestamp template without creating a missing key");
    }
    std::puts("PASS: timestamp template is read at invocation and preserved by explicit native settings save");
}
void SavedBytes(EditorFrame* frame, int id, const wxString& configuration, const std::filesystem::path& directory) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    Feedback feedback;
    Configuration(configuration, wxString::FromUTF8("OLD | 时刻"));
    const std::array<TestFiles::EncodedFixture, 3> fixtures = {
        {{"utf8.txt", FileEncoding::Utf8, "AOLDZ", "A时刻Z"},
         {"utf16.txt", FileEncoding::Utf16Le, std::string("\x{ff}\x{fe}A\0O\0L\0D\0Z\0", 12),
          std::string("\x{ff}\x{fe}A\0\x{f6}\x{65}\x{3b}\x{52}Z\0", 10)},
         {"cp936.txt", FileEncoding::Gbk, "AOLDZ", "A\x{ca}\x{b1}\x{bf}\x{cc}Z"}}};
    for (const auto& fixture : fixtures) {
        editor->Send(SetSavePoint);
        const auto path = directory / fixture.name;
        TestFiles::WriteBytes(path, fixture.before);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "timestamp encoding fixture opens through actual document flow");
        const auto before = std::filesystem::last_write_time(path);
        const auto encoding = frame->DocumentEncoding();
        const bool bom = frame->DocumentHasBom();
        const auto eol = editor->Send(GetEOLMode);
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(frame) == "A时刻Z" && TestFiles::Bytes(path) == fixture.before &&
                    std::filesystem::last_write_time(path) == before,
                "timestamp command updates editor text without saving bytes or changing disk timestamp");
        Require(frame->DocumentEncoding() == encoding && frame->DocumentHasBom() == bom &&
                    editor->Send(GetEOLMode) == eol,
                "timestamp update preserves current encoding, BOM and EOL");
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"Save writes independent timestamp bytes", "Undo Save restores source bytes",
                                         "Redo Save restores independent timestamp bytes"});
    }
    editor->Send(SetSavePoint);
    const auto path = directory / "unrepresentable.txt";
    TestFiles::WriteBytes(path, "AOLDZ");
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Gbk).status == OpenStatus::Opened,
            "lossy timestamp fixture opens with CP936 current encoding");
    Configuration(configuration, wxString::FromUTF8("OLD | 😀"));
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "A😀Z", "Unicode timestamp format remains editable before save confirmation");
    Require(frame->Save([] { return EncodingLossChoice::Cancel; }).status == SaveStatus::Cancelled &&
                TestFiles::Bytes(path) == "AOLDZ" && editor->Send(GetModify),
            "encoding-loss cancellation retains timestamp edit and independent original bytes");
    Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == "A??Z",
            "accepted encoding loss uses existing replacement policy and independently verified disk bytes");
    std::puts("PASS: independent UTF-8/UTF-16LE/CP936 bytes, disk-time independence and encoding loss choices");
}
class TimestampApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        int language = 1033;
        if (argc == 3 && wxString(argv[1]) == "--localized") language = wxString(argv[2]) == "zh_TW" ? 1028 : 2052;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        directory_ = TestFiles::TemporaryDirectory("update-timestamps");
        std::filesystem::create_directories(directory_);
        const auto path = directory_ / "wxnotepad.ini";
        Configuration(TestFiles::Filename(path), "OLD | NEW");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(path));
        // wx owns this top-level window; completion keeps the native Destroy path.
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame,
                                      [this, frame, language](bool presented) { Execute(frame, language, presented); });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        std::filesystem::remove_all(directory_);
        return result_;
    }

private:
    static wxString ExpectedCommandLabel(int language) {
        if (language == 2052) return wxString::FromUTF8("更新时间戳(&T)\tShift+F5");
        if (language == 1028) return wxString::FromUTF8("更新時間戳(&T)\tShift+F5");
        return "Update &Timestamps\tShift+F5";
    }
    // Native callback boundary: report any scenario failure, then perform the
    // same frame destruction and event-loop exit for both success and failure.
    void Execute(EditorFrame* frame, int language, bool presented) noexcept {
        try {
            Require(presented, "owned timestamp editor is presented");
            const auto id = frame->GetMenuBar()->GetMenu(1)->FindItem(
                wxMenuItem::GetLabelText(wxGetTranslation("Update &Timestamps\tShift+F5")));
            Require(id != wxNOT_FOUND, "Update Timestamps exists in native Edit Special menu");
            const auto expected = ExpectedCommandLabel(language);
            Require(frame->GetMenuBar()->FindItem(id)->GetItemLabel() == expected,
                    "native timestamp label and shortcut use the requested release language");
            TestEditor::ResetStream(frame->Editor(), "KEEP OLD END\nOLD TAIL\nOLD LAST", 0, 0);
            {
                Feedback feedback;
                NativeSearch::Command(frame, id);
                Require(feedback.Count() == 1, "original replacement result is presented");
            }
            Require(TestEditor::Text(frame) == "KEEP NEW END\nNEW TAIL\nNEW LAST",
                    "whole document timestamp replacement retains surrounding text");
            std::puts("PASS: native Update Timestamps replaces existing markers");
            SelectionCases(frame, id, settings_->Path());
            RegexTemplateCases(frame, id, settings_->Path());
            TemplateCases(frame, id, settings_->Path());
            FormatFailureCases(frame, id, settings_->Path());
            PreserveTemplate(frame, id, settings_->Path());
            SavedBytes(frame, id, settings_->Path(), directory_);
            InsertionFailureCases(frame, *settings_);
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        frame->Editor()->Send(Scintilla::Message::SetSavePoint);
        frame->Destroy();
        ExitMainLoop();
    }
    std::filesystem::path directory_;
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(TimestampApp);
