#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "encoded_file_helpers.h"
#include "native_key_helpers.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include "transliteration_test_helpers.h"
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
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
const char* Label(int command) {
    switch (command) {
    case 40217:
        return "Malayalam to Latin";
    case 40218:
        return "Devanagari to Latin";
    case 40219:
        return "Cyrillic to Latin";
    case 40220:
        return "Bengali to Latin";
    }
    throw TestEditor::Failure("known original Latin command");
}
int Menu(EditorFrame* frame, int command) {
    return frame->GetMenuBar()->FindMenuItem("Tools", Label(command));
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
    TestTransliteration::StateValues values;
    for (size_t index = 0; index < values.size(); ++index)
        values[index] = std::stoll(fields.at(offset + 1 + index));
    TestTransliteration::RequireState(editor, TestFiles::Unhex(fields.at(offset)), values, "original Latin state");
}
void Reset(EditorControl* editor, std::string_view text, std::string_view shape) {
    TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::CrLf);
    editor->Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    editor->Send(SetSel, shape == "reverse" ? text.size() : 0,
                 shape == "reverse" || shape == "empty" ? 0 : static_cast<intptr_t>(text.size()));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}
void Reference(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto rows = Rows(LATIN_REFERENCE);
    Require(rows.size() == 192, "all independent original Latin selection/history scenes are retained");
    for (const auto& fields : rows) {
        const int command = std::stoi(fields[0]);
        const auto before = TestFiles::Unhex(fields[3]);
        Reset(editor, before, fields[2]);
        TestTransliteration::PrepareSelection(frame, before, fields[2]);
        frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
        Require(frame->GetMenuBar()->IsEnabled(Menu(frame, command)) == !editor->Send(GetSelectionEmpty),
                "original Latin selection enablement includes read-only selections");
        NativeSearch::Command(frame, Menu(frame, command));
        CompareState(editor, fields, 4);
        for (intptr_t index = 0; index < editor->Send(GetSelections); ++index) {
            Require(editor->Send(GetSelectionNAnchor, index) == std::stoll(fields.at(40 + index * 2)) &&
                        editor->Send(GetSelectionNCaret, index) == std::stoll(fields.at(41 + index * 2)),
                    "every original selected range and direction is retained");
        }
        editor->Send(SetReadOnly, 0);
        if (std::stoll(fields.at(8))) editor->Send(Undo);
        CompareState(editor, fields, 16);
        if (std::stoll(fields.at(21))) editor->Send(Redo);
        CompareState(editor, fields, 28);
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
class LatinApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "owned Latin editor is presented");
                for (const int command : {40220, 40219, 40218, 40217})
                    Require(Menu(frame, command) != wxNOT_FOUND, "Tools exposes all four original Latin commands");
                Reference(frame);
                SavedBytes(frame);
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
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(LatinApp);
