#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "native_search_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include "encoded_file_helpers.h"
#include <wx/wx.h>
#include <fstream>
#include <sstream>
#include <array>

namespace {
using enum Scintilla::Message;
void Require(bool condition, const char* message) {
    if (!condition) throw TestEditor::Failure(message);
}
std::string Unhex(const std::string& hex) {
    std::string result;
    for (size_t index = 0; index < hex.size(); index += 2)
        result += static_cast<char>(std::stoi(hex.substr(index, 2), nullptr, 16));
    return result;
}
void OriginalFixtures(EditorFrame* frame) {
    auto* editor = frame->Editor();
    std::ifstream stream(std::filesystem::path(WIDTH_KANA_REFERENCE));
    Require(bool(stream), "independent original reference opens");
    std::string line;
    int count = 0;
    while (std::getline(stream, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        int command;
        std::string name, inputHex, outputHex;
        fields >> command >> name >> inputHex >> outputHex;
        const auto before = Unhex(inputHex), after = Unhex(outputHex);
        TestEditor::ResetStream(editor, "");
        editor->Send(AddText, before.size(), reinterpret_cast<intptr_t>(before.data()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, 0, before.size());
        editor->Send(CustomCaseMapping, command);
        if (TestEditor::Text(editor) != after) {
            std::println(stderr, "command={} fixture={}", command, name);
            throw TestEditor::Failure("width/kana output matches independently captured original bytes");
        }
        const bool changed = before != after;
        Require(bool(editor->Send(GetModify)) == changed && bool(editor->Send(CanUndo)) == changed,
                "original changed/unchanged history and save point");
        TestEditor::RequireSelection(editor, 0, static_cast<intptr_t>(after.size()),
                                     "original UTF-8 selection endpoint after width/kana mapping");
        if (changed) {
            editor->Send(Undo);
            Require(TestEditor::Text(editor) == before && !editor->Send(GetModify),
                    "Undo restores original bytes and save point");
            editor->Send(Redo);
            Require(TestEditor::Text(editor) == after && editor->Send(GetModify), "Redo restores mapped bytes");
        }
        ++count;
    }
    Require(count == 48, "all independent original width/kana samples execute");
    std::puts("PASS: 48 independent original width/kana outputs, NUL gates and Undo/Redo");
}
struct State {
    std::string text;
    std::array<intptr_t, 11> values;
};
State ReadState(std::istream& stream) {
    State result;
    std::string hex;
    stream >> hex;
    result.text = Unhex(hex);
    for (auto& value : result.values)
        stream >> value;
    Require(bool(stream), "complete independent state fixture");
    return result;
}
void RequireState(EditorControl* editor, const State& expected, const std::string& context) {
    constexpr std::array messages{GetAnchor,   GetCurrentPos, GetModify,        CanUndo,
                                  CanRedo,     GetSelections, GetMainSelection, GetSelectionMode,
                                  GetCodePage, GetEOLMode,    GetReadOnly};
    if (TestEditor::Text(editor) != expected.text) {
        std::println(stderr, "{}: document bytes differ", context);
        throw TestEditor::Failure("selection conversion matches literal original state bytes");
    }
    for (size_t index = 0; index < messages.size(); ++index) {
        const auto actual = editor->Send(messages[index]);
        if (actual != expected.values[index]) {
            std::println(stderr, "{}: state field {} actual={} expected={}", context, index, actual,
                         expected.values[index]);
            throw TestEditor::Failure("selection conversion matches original endpoints, history and format state");
        }
    }
}
void OriginalSelectionStates(EditorFrame* frame) {
    auto* editor = frame->Editor();
    std::ifstream input(std::filesystem::path(WIDTH_KANA_STATES));
    Require(bool(input), "independent original selection state table opens");
    std::string line;
    int count = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        int command;
        std::string name, shape;
        fields >> command >> name >> shape;
        const auto before = ReadState(fields);
        const auto text = before.text;
        TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::CrLf);
        editor->Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        editor->Send(SetSel, shape == "reverse" ? text.size() : 0,
                     shape == "reverse" || shape == "empty" ? 0 : text.size());
        if (shape == "multiple") {
            // The original capture chooses Unicode scalars, including LF
            // inside CRLF. SCI_POSITIONBEFORE treats CRLF as one unit.
            const auto decoded = wxString::FromUTF8(text.data(), text.size());
            const auto first = wxString(decoded[0]).utf8_string().size();
            const auto last = text.size() - wxString(decoded.Last()).utf8_string().size();
            editor->Send(SetMultipleSelection, 1);
            editor->Send(SetSelection, first, 0);
            editor->Send(AddSelection, last, text.size());
        } else if (shape == "rectangle") {
            editor->Send(SetSelectionMode, 1);
            editor->Send(SetRectangularSelectionAnchor, 0);
            editor->Send(SetRectangularSelectionCaret, text.size());
        }
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        NativeSearch::DispatchEvents(frame);
        editor->Send(Undo);
        NativeSearch::DispatchEvents(frame);
        if (shape == "readonly") editor->Send(SetReadOnly, 1);
        const auto context = std::to_string(command) + "/" + name + "/" + shape;
        RequireState(editor, before, context + "/before");
        editor->Send(CustomCaseMapping, command);
        const auto after = ReadState(fields), undo = ReadState(fields), redo = ReadState(fields);
        RequireState(editor, after, context + "/after");
        for (intptr_t selection = 0; selection < after.values[5]; ++selection) {
            intptr_t anchor, caret;
            fields >> anchor >> caret;
            Require(editor->Send(GetSelectionNAnchor, selection) == anchor &&
                        editor->Send(GetSelectionNCaret, selection) == caret,
                    "all disjoint and rectangular endpoints match independent original capture");
        }
        editor->Send(SetReadOnly, 0);
        if (editor->Send(CanUndo)) editor->Send(Undo);
        RequireState(editor, undo, context + "/undo");
        if (editor->Send(CanRedo)) editor->Send(Redo);
        RequireState(editor, redo, context + "/redo");
        ++count;
    }
    Require(count == 288, "all independent original width/kana selection scenes execute");
    std::puts("PASS: 288 exact original forward/reversed/empty/read-only/multiple/rectangle states and pending redo");
}
void SavedBytes(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto directory = TestFiles::TemporaryDirectory("width-kana");
    std::filesystem::create_directory(directory);
    struct Conversion {
        int command;
        const char* label;
        const char* before;
        const char* after;
        const char* utf16Before;
        const char* utf16After;
        const char* gbkBefore;
        const char* gbkAfter;
    };
    const std::array conversions{Conversion{40211, "Halfwidth Form to Fullwidth", "A\r\n", "Ａ\r\n", "41000d000a00",
                                            "21ff0d000a00", "410d0a", "a3c10d0a"},
                                 Conversion{40212, "Fullwidth Form to Halfwidth", "Ａ\r\n", "A\r\n", "21ff0d000a00",
                                            "41000d000a00", "a3c10d0a", "410d0a"},
                                 Conversion{40215, "Japanese Katakana to Hiragana", "ガ\r\n", "が\r\n", "ac300d000a00",
                                            "4c300d000a00", "a5ac0d0a", "a4ac0d0a"},
                                 Conversion{40216, "Japanese Hiragana to Katakana", "が\r\n", "ガ\r\n", "4c300d000a00",
                                            "ac300d000a00", "a4ac0d0a", "a5ac0d0a"}};
    for (const auto& conversion : conversions) {
        const std::array fixtures{
            TestFiles::EncodedFixture{"utf8", FileEncoding::Utf8, Unhex("efbbbf") + conversion.before,
                                      Unhex("efbbbf") + conversion.after},
            TestFiles::EncodedFixture{"utf16", FileEncoding::Utf16Le, Unhex("fffe") + Unhex(conversion.utf16Before),
                                      Unhex("fffe") + Unhex(conversion.utf16After)},
            TestFiles::EncodedFixture{"gbk", FileEncoding::Gbk, Unhex(conversion.gbkBefore),
                                      Unhex(conversion.gbkAfter)}};
        for (const auto& fixture : fixtures) {
            const auto path = directory / (std::to_string(conversion.command) + fixture.name);
            TestFiles::WriteBytes(path, fixture.before);
            editor->Send(SetReadOnly, 0);
            editor->Send(SetSavePoint);
            Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                    "open width/kana encoding fixture through application file command");
            const auto identity = frame->DocumentPath();
            const auto bom = frame->DocumentHasBom();
            const auto eol = editor->Send(GetEOLMode);
            editor->Send(SelectAll);
            NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", conversion.label));
            Require(TestEditor::Text(editor) == conversion.after, "encoded input converts to exact original Unicode");
            TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                            {"width/kana saves independent expected bytes", "Undo saves original bytes",
                                             "Redo saves independently expected mapped bytes"});
            Require(frame->DocumentPath() == identity && frame->DocumentEncoding() == fixture.encoding &&
                        frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol && !editor->Send(GetModify),
                    "width/kana preserves file identity encoding BOM EOL and saved state");
        }
    }
    const auto loss = directory / "gbk-loss";
    TestFiles::WriteBytes(loss, Unhex("a5ab")); // GBK カ; halfwidth ｶ has no GBK representation.
    Require(frame->Open(TestFiles::Filename(loss), FileEncoding::Gbk).status == OpenStatus::Opened,
            "open legacy width-conversion loss fixture");
    editor->Send(SelectAll);
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Fullwidth Form to Halfwidth"));
    Require(TestEditor::Text(editor) == "ｶ", "halfwidth output retains exact Unicode before legacy Save");
    bool asked = false;
    Require(frame->Save([&asked] {
                     asked = true;
                     return EncodingLossChoice::Cancel;
                 }).status == SaveStatus::Cancelled &&
                asked && TestFiles::Bytes(loss) == Unhex("a5ab") && editor->Send(GetModify),
            "existing legacy loss cancellation preserves disk and modified conversion");
    Require(frame->Save([] { return EncodingLossChoice::Replace; }).status == SaveStatus::Saved &&
                TestFiles::Bytes(loss) == "?" && TestEditor::Text(editor) == "ｶ" && !editor->Send(GetModify),
            "existing legacy replacement policy preserves converted Unicode");
    std::filesystem::remove_all(directory);
    std::puts("PASS: UTF-8 BOM/UTF-16/GBK exact saved bytes, format identity, Undo/Redo and existing loss policy");
}
void NativeAnsi(EditorFrame* frame) {
    auto* editor = frame->Editor();
    const auto path = TestFiles::TemporaryDirectory() / "width-kana-native-ansi.txt";
    TestFiles::WriteBytes(path, "");
    editor->Send(SetSavePoint);
    Require(frame->Open(TestFiles::Filename(path), FileEncoding::Utf8).status == OpenStatus::Opened,
            "open empty owned file for native ANSI identity");
    const int ansi = frame->GetMenuBar()->FindMenuItem("File", "ANSI");
    Require(ansi != wxNOT_FOUND, "supported native ANSI is available");
    NativeSearch::Command(frame, ansi);
    TestEditor::ResetStream(editor, "A\r\n", 0, 3);
    Require(frame->Save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "A\r\n",
            "native ANSI baseline saves exact ASCII bytes");
    NativeSearch::Command(frame, frame->GetMenuBar()->FindMenuItem("Tools", "Halfwidth Form to Fullwidth"));
    Require(TestEditor::Text(editor) == "Ａ\r\n", "native ANSI selection conversion retains original Unicode");
    std::string expected;
    switch (frame->DocumentEncoding()) {
    case FileEncoding::Utf8:
        expected = "Ａ\r\n";
        break;
    case FileEncoding::Gbk:
    case FileEncoding::Gb18030:
    case FileEncoding::Windows949:
        expected = Unhex("a3c10d0a");
        break;
    case FileEncoding::Big5:
        expected = Unhex("a2cf0d0a");
        break;
    case FileEncoding::Windows932:
        expected = Unhex("82600d0a");
        break;
    case FileEncoding::Windows1252:
    case FileEncoding::Dos437:
        expected = "?\r\n";
        break;
    default:
        throw TestEditor::Failure("native ANSI has an expected delivered codec");
    }
    const auto save = [frame] { return frame->Save([] { return EncodingLossChoice::Replace; }); };
    Require(save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
            "native ANSI saves literal mapped bytes through the existing loss policy");
    editor->Send(Undo);
    Require(save().status == SaveStatus::Saved && TestFiles::Bytes(path) == "A\r\n",
            "native ANSI Undo saves original bytes");
    editor->Send(Redo);
    Require(save().status == SaveStatus::Saved && TestFiles::Bytes(path) == expected,
            "native ANSI Redo saves literal mapped bytes");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->IsChecked(ansi) && frame->DocumentPath() == TestFiles::Filename(path) &&
                !frame->DocumentHasBom(),
            "native ANSI format and named-file identity persist across conversion and saves");
    std::filesystem::remove(path);
    std::puts("PASS: actual native ANSI menu identity, Unicode conversion and independent saved bytes with Undo/Redo");
}
class WidthKanaApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        settings_->values.warnLineEndings = false;
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "private compositor presents owned editor");
                OriginalFixtures(frame);
                OriginalSelectionStates(frame);
                SavedBytes(frame);
                NativeAnsi(frame);
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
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
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(WidthKanaApp);
