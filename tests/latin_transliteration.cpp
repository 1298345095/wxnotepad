#include "diagnostics/print.h"
#include "app/localization.h"
#include "editor_test_helpers.h"
#include "els_failure_test_helpers.h"
#include "encoded_file_helpers.h"
#include "editor/platform/custom_case.h"
#include "native_transform_helpers.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "transliteration_test_helpers.h"
#include <SciLexer.h>
#include <wx/wx.h>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>
#include <windows.h>

namespace {
using enum Scintilla::Message;
namespace StateColumn {
constexpr size_t Command = 0;
constexpr size_t Sample = 1;
constexpr size_t Shape = 2;
constexpr size_t BeforeText = 3;
constexpr size_t After = 4;
constexpr size_t AfterCanUndo = 8;
constexpr size_t Undo = 16;
constexpr size_t UndoCanRedo = 21;
constexpr size_t Redo = 28;
constexpr size_t FirstSelectionAnchor = 40;
} // namespace StateColumn
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
const char* Label(int command) {
    switch (command) {
    case 40217:
        return "&Malayalam to Latin";
    case 40218:
        return "&Devanagari to Latin";
    case 40219:
        return "C&yrillic to Latin";
    case 40220:
        return "&Bengali to Latin";
    }
    throw TestEditor::Failure("known original Latin command");
}
int Menu(EditorFrame* frame, int command) {
    return frame->GetMenuBar()->FindMenuItem(wxMenuItem::GetLabelText(wxGetTranslation("&Tools")),
                                             wxMenuItem::GetLabelText(wxGetTranslation(Label(command))));
}
std::vector<std::vector<std::string>> Rows(const char* path) {
    std::ifstream stream{std::filesystem::path(path)};
    Require(stream.good(), "independently captured original Latin fixtures are available");
    std::vector<std::vector<std::string>> result;
    for (std::string line; std::getline(stream, line);) {
        if (line.empty() || line.starts_with('#')) continue;
        std::istringstream row(line);
        std::vector<std::string> fields;
        for (std::string field; std::getline(row, field, '\t');)
            fields.push_back(field);
        result.push_back(std::move(fields));
    }
    return result;
}
void CompareState(EditorControl* editor, const std::vector<std::string>& fields, size_t offset) {
    TestTransliteration::CompareFrozenState(editor, fields, offset, "original Latin state");
}
using TestTransliteration::ResetSelection;
void Reference(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto rows = Rows(LATIN_REFERENCE);
    Require(rows.size() == 192, "all independent original Latin selection/history scenes are retained");
    for (const auto& fields : rows) {
        const int command = std::stoi(fields[StateColumn::Command]);
        const auto before = TestFiles::Unhex(fields[StateColumn::BeforeText]);
        ResetSelection(editor, before, fields[StateColumn::Shape]);
        TestTransliteration::PrepareSelection(frame, before, fields[StateColumn::Shape]);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(Menu(frame, command)) == !editor->Send(GetSelectionEmpty),
                "original Latin selection enablement includes read-only selections");
        NativeSearch::Command(frame, Menu(frame, command));
        CompareState(editor, fields, StateColumn::After);
        TestTransliteration::RequireSelectionRanges(editor, fields, StateColumn::FirstSelectionAnchor,
                                                    "every original selected range and direction is retained");
        editor->Send(SetReadOnly, 0);
        if (std::stoll(fields.at(StateColumn::AfterCanUndo))) editor->Send(Undo);
        CompareState(editor, fields, StateColumn::Undo);
        if (std::stoll(fields.at(StateColumn::UndoCanRedo))) editor->Send(Redo);
        CompareState(editor, fields, StateColumn::Redo);
    }
    std::puts("PASS: 192 original Latin selection/history scenes");
}
void SavedBytes(EditorFrame* frame) {
    const auto rows = Rows(LATIN_FILES);
    Require(rows.size() == 128, "all independent Latin saved-byte fixtures are retained");
    const auto directory = TestFiles::TemporaryDirectory("latin-files");
    std::filesystem::create_directory(directory);
    auto* editor = frame->Editor();
    size_t index = 0;
    for (const auto& fields : rows) {
        const auto path = directory / std::to_string(index++);
        const auto encoding = fields[2] == "utf-8"       ? FileEncoding::Utf8
                              : fields[2] == "utf-16-le" ? FileEncoding::Utf16Le
                                                         : FileEncoding::Utf16Be;
        const auto before = TestFiles::Unhex(fields[3]);
        const auto after = TestFiles::Unhex(fields[4]);
        TestFiles::WriteBytes(path, before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), encoding).status == OpenStatus::Opened,
                "open Latin fixture through application file boundary");
        Require(TestEditor::Text(editor) == TestFiles::Unhex(fields[5]), "source bytes decode to original input");
        const auto identity = frame->DocumentPath();
        const auto bom = frame->DocumentHasBom();
        const auto eol = editor->Send(GetEOLMode);
        editor->Send(SelectAll);
        NativeSearch::Command(frame, Menu(frame, std::stoi(fields[0])));
        Require(TestEditor::Text(editor) == TestFiles::Unhex(fields[6]) && TestFiles::Bytes(path) == before,
                "Latin conversion matches original body without autosaving");
        Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                "Latin Save writes independently encoded exact disk bytes");
        if (before != after) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == TestFiles::Unhex(fields[5]), "atomic Undo restores original body");
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == before,
                    "Undo Save restores exact original disk bytes");
            editor->Send(Redo);
            Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == after,
                    "atomic Redo Save restores exact converted disk bytes");
        }
        Require(frame->DocumentPath() == identity && frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol,
                "Latin commands preserve filename, BOM and EOL identity");
    }
    std::filesystem::remove_all(directory);
    std::puts("PASS: 128 exact Latin saved-byte workflows");
}
void PartialTransliteration(EditorControl* editor) {
    TestEditor::ResetStream(editor, "xМy", 2, 1);
    Require(editor->Send(CustomCaseMapping, CustomCaseCommand::CyrillicLatin) && TestEditor::Text(editor) == "xMy",
            "ELS receives the complete Cyrillic letter at a split selection");
    TestEditor::RequireSelection(editor, 2, 1, "ELS selects the reversed transliteration");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "xМy" && !editor->Send(CanUndo), "Undo restores the Cyrillic letter");
    TestEditor::RequireSelection(editor, 2, 1, "Undo restores the original partial Cyrillic selection");
    editor->Send(SetSel, 2, 3);
    {
        TestEls::ApiPatch absent("MappingGetServices");
        absent.Fail();
        Require(!editor->Send(CustomCaseMapping, CustomCaseCommand::CyrillicLatin), "failed ELS reports failure");
    }
    TestEditor::RequireSelection(editor, 2, 3, "failed ELS preserves the exact partial selection");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "xMy", "failed ELS keeps pending Redo");

    TestEditor::ResetStream(editor, "xМy", 2, 1);
    editor->Send(AddSelection, 2, 3);
    Require(editor->Send(CustomCaseMapping, CustomCaseCommand::CyrillicLatin) && TestEditor::Text(editor) == "xMy" &&
                editor->Send(GetSelections) == 1,
            "two selected halves of one letter produce a single ELS mapping");
    TestEditor::RequireSelection(editor, 2, 1, "the merged result keeps the primary selection direction");
    editor->Send(Undo);
    Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == 1 &&
                editor->Send(GetSelectionNAnchor, 0) == 2 && editor->Send(GetSelectionNCaret, 0) == 1 &&
                editor->Send(GetAnchor) == 3 && editor->Send(GetCurrentPos) == 2,
            "Undo restores both halves of a merged ELS selection");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "xMy" && editor->Send(GetSelections) == 1,
            "Redo restores the single transliterated result");
    constexpr int locked = 60;
    const auto lexer = editor->Send(GetLexer);
    editor->Send(SetLexer, SCLEX_CONTAINER);
    editor->Send(StyleSetChangeable, locked, 0);
    editor->Send(TextHeight);
    TestEditor::ResetStream(editor, "xМy", 3, 1);
    editor->Send(StartStyling, 2);
    editor->Send(SetStyling, 1, locked);
    Require(editor->Send(CustomCaseMapping, CustomCaseCommand::CyrillicLatin) && TestEditor::Text(editor) == "xМy" &&
                !editor->Send(CanUndo),
            "protected Cyrillic text skips ELS without reporting a service failure");
    TestEditor::RequireSelection(editor, 3, 1, "protected ELS input keeps the original selection");
    editor->Send(StyleSetChangeable, locked, 1);
    editor->Send(SetLexer, lexer);
}
void NativeTransliteration(EditorFrame* frame) {
    EditorControl editor(frame);
    const std::string before = "Привет \xc2\x81 Москва";
    const std::string after = "Privet \xc2\x81 Moskva";
    EditorCoreObservation::SetNativeText(editor, before, {{13, 15}});
    editor.Send(EmptyUndoBuffer);
    editor.Send(SetSavePoint);
    editor.Send(SetSel, before.size(), 0);
    Require(editor.Send(CustomCaseMapping, CustomCaseCommand::CyrillicLatin), "Windows ELS maps the native selection");
    Require(TestEditor::Text(&editor) == after && *editor.RawNativeBytes() == NativeByteRanges{{7, 9}},
            "Latin conversion preserves native bytes between translated words");
    TestEditor::RequireSelection(&editor, after.size(), 0, "Latin conversion keeps the reversed selection");
    editor.Send(Undo);
    Require(TestEditor::Text(&editor) == before && *editor.RawNativeBytes() == NativeByteRanges{{13, 15}} &&
                !editor.Send(GetModify),
            "one Undo restores the native range and save point");
    editor.Send(Redo);
    Require(TestEditor::Text(&editor) == after && *editor.RawNativeBytes() == NativeByteRanges{{7, 9}},
            "Redo restores the shifted native range");

    editor.Send(Undo);
    editor.Send(SetMultipleSelection, 1);
    editor.Send(SetSelection, 15, 0);
    editor.Send(AddSelection, before.size(), 16);
    {
        TestEls::LaterRecognitionFailure failSecond;
        Require(!editor.Send(CustomCaseMapping, CustomCaseCommand::CyrillicLatin) && failSecond.calls == 2 &&
                    failSecond.firstChanges,
                "a later recognition error aborts the whole native conversion");
    }
    Require(TestEditor::Text(&editor) == before && *editor.RawNativeBytes() == NativeByteRanges{{13, 15}} &&
                !editor.Send(GetModify) && !editor.Send(CanUndo) && editor.Send(CanRedo),
            "failed recognition preserves native ranges and pending Redo");
    editor.Send(Redo);
    Require(TestEditor::Text(&editor) == after && *editor.RawNativeBytes() == NativeByteRanges{{7, 9}},
            "pending Redo remains usable after failed recognition");
}

void Failures(EditorFrame* frame) {
    auto* editor = frame->Editor();
    for (const auto& [command, sample] :
         {std::pair{40220, "বাংলা"}, std::pair{40219, "Москва"}, std::pair{40218, "भारत"}, std::pair{40217, "കേരളം"}}) {
        const std::string text = std::string(sample) + '|' + sample;
        const size_t first = std::strlen(sample);
        for (const bool late : {false, true}) {
            ResetSelection(editor, text, "reverse");
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetSelection, first, 0);
            editor->Send(AddSelection, first + 1, text.size());
            editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor->Send(Undo);
            std::array<intptr_t, 4> selections{
                editor->Send(GetSelectionNAnchor, 0), editor->Send(GetSelectionNCaret, 0),
                editor->Send(GetSelectionNAnchor, 1), editor->Send(GetSelectionNCaret, 1)};
            const auto main = editor->Send(GetMainSelection);
            TestEls::FailureFeedback feedback;
            if (late) {
                TestEls::LaterRecognitionFailure failSecond;
                NativeSearch::Command(frame, Menu(frame, command));
                Require(failSecond.calls == 2 && failSecond.firstChanges,
                        "first selection reaches real Windows ELS and would change, second recognition really fails");
            } else {
                TestEls::ApiPatch absent("MappingGetServices");
                absent.Fail();
                NativeSearch::Command(frame, Menu(frame, command));
            }
            Require(TestEditor::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                        editor->Send(CanRedo),
                    "failed ELS retains bytes, save point, Undo and pending Redo");
            Require(editor->Send(GetSelections) == 2 && editor->Send(GetMainSelection) == main,
                    "failed ELS retains multiple and main selections");
            for (intptr_t n = 0; n < 2; ++n)
                Require(editor->Send(GetSelectionNAnchor, n) == selections[n * 2] &&
                            editor->Send(GetSelectionNCaret, n) == selections[n * 2 + 1],
                        "failed ELS retains every selected endpoint and direction");
            Require(feedback.count == 1 &&
                        feedback.text ==
                            wxGetTranslation("The Windows transliteration service is unavailable or failed."),
                    "missing or failed service reports exactly one explicit warning");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == text + '!',
                    "original pending Redo remains executable after service failure");
        }
    }
    std::puts("PASS: real unavailable and later-selection ELS failures preserve document and history");
}

void LocalizedCommands(EditorFrame* frame, int language) {
    const std::array<const char*, 4> simplified{"孟加拉文转拉丁字母(&B)", "西里尔文转拉丁字母(&Y)",
                                                "天城文转拉丁字母(&D)", "马拉雅拉姆文转拉丁字母(&M)"};
    const std::array<const char*, 4> traditional{"孟加拉文轉拉丁字母(&B)", "西里爾文轉拉丁字母(&Y)",
                                                 "天城文轉拉丁字母(&D)", "馬拉雅拉姆文轉拉丁字母(&M)"};
    const auto& labels = language == 2052 ? simplified : traditional;
    const auto rows = Rows(LATIN_REFERENCE);
    size_t index = 0;
    wxMenu* parent = nullptr;
    for (const int command : {40220, 40219, 40218, 40217}) {
        auto* item = frame->GetMenuBar()->FindItem(Menu(frame, command));
        Require(item && item->GetItemLabel() == wxString::FromUTF8(labels[index]),
                "actual release catalog supplies original Latin command label");
        Require(!item->GetHelp().empty() &&
                    item->GetHelp() != wxString::FromUTF8("Transliterate selected Bengali text to Latin."),
                "release catalog translates command help");
        if (!parent) parent = item->GetMenu();
        Require(item->GetMenu() == parent, "all four Latin commands retain one original menu group");
        const auto found = std::find_if(rows.begin(), rows.end(), [command](const auto& row) {
            return std::stoi(row[StateColumn::Command]) == command && row[StateColumn::Sample] == "0" &&
                   row[StateColumn::Shape] == "forward";
        });
        Require(found != rows.end(), "independent original scene exists for every localized command");
        const auto before = TestFiles::Unhex((*found)[StateColumn::BeforeText]);
        ResetSelection(frame->Editor(), before, "forward");
        TestTransliteration::PrepareSelection(frame, before, "forward");
        NativeSearch::Command(frame, item->GetId());
        CompareState(frame->Editor(), *found, StateColumn::After);
        frame->Editor()->Send(Undo);
        CompareState(frame->Editor(), *found, StateColumn::Undo);
        frame->Editor()->Send(Redo);
        CompareState(frame->Editor(), *found, StateColumn::Redo);
        ++index;
    }
    Require(parent && parent->GetMenuItemCount() >= 5, "original Latin group is present");
    const auto count = parent->GetMenuItemCount();
    Require(parent->FindItemByPosition(count - 5)->IsSeparator(), "Latin group retains its original separator");
    for (size_t n = 0; n < labels.size(); ++n)
        Require(parent->FindItemByPosition(count - 4 + n)->GetItemLabel() == wxString::FromUTF8(labels[n]),
                "original Bengali, Cyrillic, Devanagari, Malayalam order");
    Failures(frame);
    std::puts("PASS: localized Latin menu grouping, conversions, Undo/Redo and feedback");
}

class LatinApp final : public wxApp {
public:
    bool OnInit() override {
        wxString preference;
        const bool localized = wxGetEnv("WXNOTEPAD_LATIN_LANGUAGE", &preference);
        const auto language = static_cast<uint16_t>(wxAtoi(preference));
        if (localized) AppLocalization::Initialize(language);
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory() / "latin.ini"));
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, localized, language](bool presented) {
            try {
                Require(presented, "owned Latin editor is presented");
                for (const int command : {40220, 40219, 40218, 40217})
                    Require(Menu(frame, command) != wxNOT_FOUND, "Tools exposes all four original Latin commands");
                if (localized)
                    LocalizedCommands(frame, language);
                else {
                    PartialTransliteration(frame->Editor());
                    Reference(frame);
                    SavedBytes(frame);
                    Failures(frame);
                    NativeTransliteration(frame);
                }
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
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
wxIMPLEMENT_APP(LatinApp);
