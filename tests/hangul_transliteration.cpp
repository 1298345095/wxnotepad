#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "editor/platform/custom_case.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "encoded_file_helpers.h"
#include "transliteration_test_helpers.h"
#include <SciLexer.h>
#include <wx/wx.h>
#include <wx/modalhook.h>
#include <wx/msgdlg.h>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <vector>
#ifdef __WXMSW__
#include "windows_export_test_helpers.h"
#include <windows.h>
#endif

namespace {
using enum Scintilla::Message;
namespace StateColumn {
constexpr size_t Capability = 0;
constexpr size_t Command = 1;
constexpr size_t Sample = 2;
constexpr size_t Shape = 3;
constexpr size_t BeforeText = 4;
constexpr size_t After = 5;
constexpr size_t AfterCanUndo = 9;
constexpr size_t Undo = 17;
constexpr size_t UndoCanRedo = 22;
constexpr size_t Redo = 29;
constexpr size_t FirstSelectionAnchor = 41;
} // namespace StateColumn
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
void Progress(std::string_view phase) {
    DiagnosticPrint::Print(stderr, "Korean phase: {}\n", phase);
    std::fflush(stderr);
}

using TestFiles::Unhex;

#ifdef __WXMSW__
using TestWindows::UnavailableApi;
#endif
using TestTransliteration::CompareFrozenState;

void ReferenceFixtures(EditorFrame* frame, std::string_view capability, int onlyCommand = 0) {
    Progress(std::string(capability) + " frozen states");
    std::ifstream stream{std::filesystem::path(HANGUL_STATE_REFERENCE)};
    Require(stream.good(), "independent Korean state reference is available");
    auto* editor = frame->Editor();
    TestTransliteration::PrepareReferenceFont(editor);
    int count = 0;
    for (std::string line; std::getline(stream, line);) {
        if (line.empty() || line.starts_with('#')) continue;
        std::istringstream row(line);
        std::vector<std::string> fields;
        for (std::string field; std::getline(row, field, '\t');)
            fields.push_back(field);
        if (fields[StateColumn::Capability] != capability) continue;
        const auto before = Unhex(fields.at(StateColumn::BeforeText));
        const int command = std::stoi(fields.at(StateColumn::Command));
        if (onlyCommand && command != onlyCommand) continue;
        const auto& shape = fields.at(StateColumn::Shape);
        TestTransliteration::ResetSelection(editor, before, shape);
        if (shape == "multiple") {
            // Match Python's scalar indexing in the independent capture. On
            // Windows wxString::Last() may be a lone UTF-16 low surrogate.
            size_t first = 1;
            while (first < before.size() && (static_cast<unsigned char>(before[first]) & 0xc0) == 0x80)
                ++first;
            size_t last = before.size() - 1;
            while (last && (static_cast<unsigned char>(before[last]) & 0xc0) == 0x80)
                --last;
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetSelection, first, 0);
            editor->Send(AddSelection, last, before.size());
            TestTransliteration::PrepareSelection(frame, before, "forward");
        } else {
            TestTransliteration::PrepareSelection(frame, before, shape);
        }
        const int id = frame->GetMenuBar()->FindMenuItem("Tools", command == 40221 ? "Korean Hangul Decomposition"
                                                                                   : "Korean Hanja to Hangul");
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(id) == !editor->Send(GetSelectionEmpty),
                "Korean menu enablement matches original selection rule including read-only");
        NativeSearch::Command(frame, id);
        const auto description =
            std::format("{} command {} sample {} {}", capability, command, fields[StateColumn::Sample], shape);
        CompareFrozenState(editor, fields, StateColumn::After, description + " after");
        TestTransliteration::RequireSelectionRanges(
            editor, fields, StateColumn::FirstSelectionAnchor,
            "Korean conversion preserves every original selected range and direction");
        editor->Send(SetReadOnly, 0);
        if (std::stoll(fields.at(StateColumn::AfterCanUndo))) editor->Send(Undo);
        CompareFrozenState(editor, fields, StateColumn::Undo, description + " undo");
        if (std::stoll(fields.at(StateColumn::UndoCanRedo))) editor->Send(Redo);
        CompareFrozenState(editor, fields, StateColumn::Redo, description + " redo");
        ++count;
    }
    Require(count == (onlyCommand ? 66 : 132), "all frozen original Korean cases for this capability were exercised");
    DiagnosticPrint::Print(stdout, "PASS: {} independent original Korean {} selection/history states\n", count,
                           capability);
}

class ServiceFeedback final : public wxModalDialogHook {
public:
    ServiceFeedback() { Register(); }
    int Enter(wxDialog* dialog) override {
        if (auto* message = wxDynamicCast(dialog, wxMessageDialog)) messages.push_back(message->GetMessage());
        return wxID_OK;
    }
    std::vector<wxString> messages;
};

void PartialDecomposition(EditorControl* editor) {
    TestEditor::ResetStream(editor, "x漢y", 3, 2);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    editor->Send(SetSel, 3, 2);
    Require(editor->Send(CustomCaseMapping, CustomCaseCommand::HangulDecomposition),
            "the decomposition service accepts an unrelated character");
    TestEditor::RequireSelection(editor, 3, 2, "unchanged decomposition retains the partial selection");
    Require(TestEditor::Text(editor) == "x漢y" && !editor->Send(CanUndo) && editor->Send(CanRedo),
            "unchanged decomposition retains pending redo");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "x漢y!", "pending redo executes after decomposition");

    TestEditor::ResetStream(editor, "x한y", 3, 2);
    Require(editor->Send(CustomCaseMapping, CustomCaseCommand::HangulDecomposition) &&
                TestEditor::Text(editor) == "xㅎㅏㄴy",
            "decomposition maps the whole selected Hangul syllable");
    TestEditor::RequireSelection(editor, 10, 1, "the reversed selection covers the decomposed letters");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "x한y" && !editor->Send(CanUndo), "Undo restores one syllable");
    TestEditor::RequireSelection(editor, 3, 2, "Undo restores the partial selection before decomposition");
}

void PartialHanja(EditorControl* editor) {
    TestEditor::ResetStream(editor, "x漢y", 3, 2);
    Require(editor->ConvertHanja() && TestEditor::Text(editor) == "x한y",
            "the Korean dictionary receives a complete character for a split selection");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "x漢y" && !editor->Send(CanUndo), "Undo restores the whole Hanja");
    TestEditor::RequireSelection(editor, 3, 2, "Undo restores the original partial Hanja selection");
    {
        UnavailableApi failure(GetModuleHandleW(L"combase.dll"), "CoCreateInstance", static_cast<DWORD>(E_FAIL));
        Require(!editor->ConvertHanja(), "an unavailable dictionary reports failure");
    }
    TestEditor::RequireSelection(editor, 3, 2, "dictionary failure preserves the exact partial selection");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "x한y", "dictionary failure keeps pending Redo");
    constexpr int locked = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, locked, 0);
    editor->Send(TextHeight);
    TestEditor::ResetStream(editor, "x漢y", 4, 1);
    editor->Send(StartStyling, 2);
    editor->Send(SetStyling, 1, locked);
    Require(editor->ConvertHanja() && TestEditor::Text(editor) == "x漢y" && !editor->Send(CanUndo),
            "a protected Hanja cannot receive a second spelling alongside the original");
    TestEditor::RequireSelection(editor, 4, 1, "a protected Hanja keeps its original selection");
    editor->Send(StyleSetChangeable, locked, 1);
    editor->Send(SetLexer, lexer);
}

void UnavailableServices(EditorFrame* frame) {
    ServiceFeedback feedback;
    {
        UnavailableApi failure(GetModuleHandleW(L"elscore.dll"), "MappingGetServices", static_cast<DWORD>(E_FAIL));
        ReferenceFixtures(frame, "unavailable", 40221);
    }
    Require(!feedback.messages.empty() &&
                feedback.messages.back() == "The Windows transliteration service is unavailable or failed.",
            "unavailable Hangul ELS produces explicit menu feedback without document/history changes");
    feedback.messages.clear();
    {
        UnavailableApi failure(GetModuleHandleW(L"combase.dll"), "CoCreateInstance", static_cast<DWORD>(E_FAIL));
        ReferenceFixtures(frame, "unavailable", 40222);
    }
    Require(!feedback.messages.empty() &&
                feedback.messages.back() == "The Korean Hanja dictionary is unavailable or failed.",
            "unavailable Korean dictionary produces explicit menu feedback without document/history changes");
}

FileEncoding Encoding(std::string_view name) {
    for (const auto& [label, encoding] :
         {std::pair{"Utf8", FileEncoding::Utf8}, std::pair{"Utf16Le", FileEncoding::Utf16Le},
          std::pair{"Utf16Be", FileEncoding::Utf16Be}, std::pair{"Windows949", FileEncoding::Windows949},
          std::pair{"Johab", FileEncoding::Johab}})
        if (label == name) return encoding;
    throw TestEditor::Failure("known Korean saved-file encoding");
}

void SavedBytes(EditorFrame* frame) {
    Progress("saved byte fixtures");
    std::ifstream stream{std::filesystem::path(HANGUL_STATE_REFERENCE).parent_path() / "hangul_files_reference.tsv"};
    Require(stream.good(), "independent Korean saved-byte reference opens");
    const auto directory = TestFiles::TemporaryDirectory("hangul-files");
    std::filesystem::create_directory(directory);
    auto* editor = frame->Editor();
    int count = 0;
    for (std::string line; std::getline(stream, line);) {
        if (line.empty() || line.starts_with('#')) continue;
        std::istringstream row(line);
        int command;
        std::string name, beforeText, afterText, beforeBytes, afterBytes;
        int loss = 0;
        row >> command >> name >> beforeText >> afterText >> beforeBytes >> afterBytes >> loss;
        Require(bool(row), "complete Korean saved-byte fixture");
        const auto path = directory / (std::to_string(command) + name + ".txt");
        const TestFiles::EncodedFixture fixture{name.c_str(), Encoding(name), Unhex(beforeBytes), Unhex(afterBytes)};
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetReadOnly, 0);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open Korean fixture through application file path");
        Require(TestEditor::Text(editor) == Unhex(beforeText),
                "independently encoded Korean input loads exact Unicode");
        const auto identity = frame->DocumentPath();
        const auto bom = frame->DocumentHasBom();
        const auto eol = editor->Send(GetEOLMode);
        editor->Send(SelectAll);
        NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", command == 40221
                                                                                    ? "Korean Hangul Decomposition"
                                                                                    : "Korean Hanja to Hangul"));
        Require(TestEditor::Text(editor) == Unhex(afterText), "Korean file command produces independent original text");
        if (loss) {
            bool asked = false;
            Require(frame->Save([&asked] {
                             asked = true;
                             return EncodingLossChoice::Cancel;
                         }).status == SaveStatus::Cancelled &&
                        asked && TestFiles::Bytes(path) == fixture.before &&
                        TestEditor::Text(editor) == Unhex(afterText) && editor->Send(GetModify) &&
                        editor->Send(CanUndo),
                    "original Johab loss cancellation retains bytes, mapped text, save point and Undo");
            const auto saveLoss = [&] {
                asked = false;
                Require(frame->Save([&asked] {
                                 asked = true;
                                 return EncodingLossChoice::Replace;
                             }).status == SaveStatus::Saved &&
                            asked && TestFiles::Bytes(path) == fixture.after &&
                            TestEditor::Text(editor) == Unhex(afterText),
                        "accepted Johab loss writes actual original replacement bytes while retaining Unicode");
            };
            saveLoss();
            editor->Send(Undo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == fixture.before &&
                        TestEditor::Text(editor) == Unhex(beforeText),
                    "Johab Undo saves original source bytes without loss");
            editor->Send(Redo);
            saveLoss();
        } else {
            TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                            {"Korean conversion saves independent expected bytes",
                                             "Korean conversion Undo saves original bytes",
                                             "Korean conversion Redo saves independent expected bytes"});
        }
        Require(frame->DocumentPath() == identity && frame->DocumentEncoding() == fixture.encoding &&
                    frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol && !editor->Send(GetModify),
                "Korean conversion preserves path encoding BOM EOL and saved state");
        ++count;
    }
    Require(count == 10, "both Korean commands save UTF-8 UTF-16LE/BE CP949 and Johab");
}

class HangulApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ =
            std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory() / "hangul.ini"));
        settings_->values.warnLineEndings = false;
        std::unique_ptr<wxLog> previousLog{wxLog::SetActiveTarget(new wxLogStderr)};
        previousLog.reset();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "owned Korean conversion editor must be presented");
                const int hanja = frame->GetMenuBar()->FindMenuItem("Tools", "Korean Hanja to Hangul");
                const int decomposition = frame->GetMenuBar()->FindMenuItem("Tools", "Korean Hangul Decomposition");
                Require(hanja != wxNOT_FOUND && decomposition != wxNOT_FOUND,
                        "Tools exposes original Korean Hanja and Hangul decomposition commands");
                PartialDecomposition(frame->Editor());
                PartialHanja(frame->Editor());
                ReferenceFixtures(frame, "available");
                SavedBytes(frame);
                UnavailableServices(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Editor()->Send(SetReadOnly, 0);
            frame->Editor()->Send(SetSavePoint);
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
wxIMPLEMENT_APP(HangulApp);
