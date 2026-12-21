#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "protected_style.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "encoded_file_helpers.h"
#include "calculate_expression_reference.h"
#include "clipboard_publication.h"
#include "evaluate_expression_reference.h"
#include <span>
#include "calculate_expression_encoding_reference.h"
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
class RectangleFeedback final : public wxModalDialogHook {
public:
    RectangleFeedback() { Register(); }
    int Enter(wxDialog*) override {
        ++shown;
        return wxID_OK;
    }
    int shown = 0;
};
void ResultBoundaries(EditorFrame* frame, int id) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    const auto check = [&](const char* text, intptr_t anchor, intptr_t caret) {
        Require(TestEditor::Text(editor) == text, "calculation inserts after a complete character or CRLF");
        TestEditor::RequireSelection(editor, anchor, caret, "calculation selects only complete result characters");
        editor->Send(Undo);
        Require(!editor->Send(CanUndo) && !editor->Send(GetModify), "one Undo removes the calculated result");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == text, "Redo restores the complete result");
        TestEditor::RequireSelection(editor, anchor, caret, "Redo restores the complete result selection");
    };
    TestEditor::ResetStream(editor, "1+2\r\nnext", 4, 0);
    NativeSearch::Command(frame, id);
    check("1+2\r\n 3next", 5, 7);
    TestEditor::ResetStream(editor, "1+2 中x", 0, 3);
    editor->Send(AddSelection, 5, 5);
    NativeSearch::Command(frame, id);
    check("1+2 中 3x", 7, 9);
    TestEditor::ResetStream(editor, "'x\\r'\nnext", 0, 5);
    NativeSearch::Command(frame, id);
    check("'x\\r' x\r\nnext", 5, 7);
    TestEditor::ResetStream(editor, "1+2中", 0, 3);
    editor->Send(SetReadOnly, 1);
    NativeSearch::Command(frame, id);
    TestEditor::RequireSelection(editor, 3, 3, "a rejected result cannot select half of the next character");
    editor->Send(SetReadOnly, 0);
    Require(TestEditor::Text(editor) == "1+2中" && !editor->Send(CanUndo), "read-only evaluation preserves text");
}
void ProtectedResults(EditorFrame* frame, int id) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ProtectedStyle style(editor);
    for (const bool split : {false, true}) {
        const auto* text = split ? "1+2\r\nnext" : "1+2next";
        const intptr_t anchor = split ? 4 : 3;
        const intptr_t end = split ? 5 : 3;
        TestEditor::ResetStream(editor, text, anchor, 0);
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        editor->Send(Undo);
        editor->Send(SetSel, anchor, 0);
        style.Protect(end - 1);
        style.Protect(end);
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(editor) == text && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                    editor->Send(CanRedo),
                "a calculated result cannot split a protected span at the resolved insertion point");
        TestEditor::RequireSelection(editor, anchor, 0, "a blocked calculation retains its original selection");
    }
    TestEditor::ResetStream(editor, "1+2next", 0, 3);
    style.Protect(3);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(editor) == "1+2 3next", "a calculated result can precede a protected suffix");
}
void SelectionModes(EditorFrame* frame, int id) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    TestEditor::ResetStream(editor, "1+2\n3+4", 0, 3);
    editor->Send(SetReadOnly, 1);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetMenuBar()->FindItem(id)->IsEnabled(), "original read-only selection keeps calculation enabled");
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "1+2\n3+4" && !editor->Send(GetModify) && !editor->Send(CanUndo) &&
                editor->Send(GetAnchor) == 3 && editor->Send(GetCurrentPos) == 5,
            "original read-only insertion is blocked while result-range selection is still applied");
    TestEditor::ResetStream(editor, "1+2\n3+4", 0, 3);
    editor->Send(SetSelectionMode, static_cast<uintptr_t>(Scintilla::SelectionMode::Rectangle));
    {
        RectangleFeedback feedback;
        NativeSearch::Command(frame, id);
        Require(feedback.shown == 1 && TestEditor::Text(frame) == "1+2\n3+4" && !editor->Send(GetModify) &&
                    !editor->Send(CanUndo),
                "rectangular selection warns once without editing or history");
    }
    TestEditor::ResetStream(editor, "1+2\n3+4", 0, 3);
    editor->Send(AddSelection, 7, 4);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "1+2\n3+4 7" && editor->Send(GetSelections) == 1 &&
                editor->Send(GetAnchor) == 7 && editor->Send(GetCurrentPos) == 9,
            "original concatenated selection text evaluates to 7 and inserts at the main selection end");
    editor->Send(Undo);
    Require(TestEditor::Text(frame) == "1+2\n3+4" && editor->Send(GetSelections) == 2 &&
                editor->Send(GetMainSelection) == 1 && editor->Send(GetAnchor) == 4 &&
                editor->Send(GetCurrentPos) == 7 && !editor->Send(GetModify),
            "Undo restores original multiple selections and main selection");
    editor->Send(Redo);
    Require(TestEditor::Text(frame) == "1+2\n3+4 7" && editor->Send(GetSelections) == 1,
            "Redo restores original main-expression result and single selection");
    TestEditor::ResetStream(editor, "1+2\n3+4", 0, 3);
    editor->Send(AddSelection, 7, 4);
    editor->Send(SetMainSelection, 0);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "1+2 7\n3+4" && editor->Send(GetSelections) == 1 &&
                editor->Send(GetAnchor) == 3 && editor->Send(GetCurrentPos) == 5,
            "selection text uses document order even when the main selection is the first range");
    for (const bool mainFirst : {false, true}) {
        TestEditor::ResetStream(editor, "1 gap 2", 1, 0);
        editor->Send(AddSelection, 6, 7);
        editor->Send(SetMainSelection, mainFirst ? 0 : 1);
        editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>("+"));
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(frame) == (mainFirst ? "1 3 gap 2" : "1 gap 2 3") &&
                    editor->Send(GetSelections) == 1 && editor->Send(GetAnchor) == (mainFirst ? 1 : 7) &&
                    editor->Send(GetCurrentPos) == (mainFirst ? 3 : 9),
                "custom selection separator participates in evaluation and inserts at either reversed main range");
        editor->Send(Undo);
        Require(TestEditor::Text(frame) == "1 gap 2" && editor->Send(GetSelections) == 2 &&
                    editor->Send(GetMainSelection) == (mainFirst ? 0 : 1) &&
                    editor->Send(GetSelectionNAnchor, 0) == 1 && editor->Send(GetSelectionNCaret, 0) == 0 &&
                    editor->Send(GetSelectionNAnchor, 1) == 7 && editor->Send(GetSelectionNCaret, 1) == 6 &&
                    !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo),
                "Undo restores every reversed range, main range and original save point with a custom separator");
        editor->Send(Redo);
        Require(TestEditor::Text(frame) == (mainFirst ? "1 3 gap 2" : "1 gap 2 3") && editor->Send(GetModify) &&
                    !editor->Send(CanRedo),
                "Redo restores complete custom-separator result");
    }
    editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(""));
    std::puts("PASS: original read-only, rectangle and main/multiple selection semantics");
}
#ifndef __WXMSW__
void ErrorPlacement(EditorFrame* frame, int id) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    struct Placement {
        const char* text;
        intptr_t firstEnd;
        intptr_t secondStart;
        intptr_t secondEnd;
        const char* separator;
    };
    // The independent QuickJS reference identifies foo as the failing token.
    // Calibrate the real notification surface at that literal document token,
    // so this tests source mapping without fixing platform font/pixel metrics.
    constexpr Placement cases[] = {{"1+2\nfoo", 3, 4, 7, ""},
                                   {"1+ skip foo", 2, 8, 11, "\n"},
                                   {"\"中文\"; foo", 9, 10, 13, "\n"},
                                   {"\"😀\"; foo", 7, 8, 11, "\n"},
                                   {"\"中\";\u2028 foo", 9, 10, 13, "\n"}};
    const auto popup = [editor] {
        auto* window = wxWindow::FindWindowByName("Color CallTip", editor);
        Require(window && window->IsShown(), "real native error notification is shown");
        return window->GetScreenRect();
    };
    for (const auto& scene : cases) {
        for (const bool mainFirst : {true, false}) {
            editor->Send(CallTipCancel);
            TestEditor::ResetStream(editor, scene.text, 0, scene.firstEnd, Scintilla::EndOfLine::CrLf);
            editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(scene.separator));
            editor->Send(AddSelection, scene.secondEnd, scene.secondStart);
            editor->Send(SetMainSelection, mainFirst ? 0 : 1);
            NativeSearch::DispatchEvents(frame);
            constexpr const char* ErrorText = "foo is not defined";
            editor->Send(ShowNotification, static_cast<uintptr_t>(scene.secondStart) << 2,
                         reinterpret_cast<intptr_t>(ErrorText));
            NativeSearch::DispatchEvents(frame);
            const auto expected = popup();
            editor->Send(ShowNotification, 0, reinterpret_cast<intptr_t>(ErrorText));
            NativeSearch::DispatchEvents(frame);
            Require(popup() != expected, "native popup calibration distinguishes actual source positions");
            NativeSearch::Command(frame, id);
            const auto actual = popup();
            if (actual != expected) {
                DiagnosticPrint::Print(stderr, "Error popup expected {},{} {}x{}, actual {},{} {}x{}\n", expected.x,
                                       expected.y, expected.width, expected.height, actual.x, actual.y, actual.width,
                                       actual.height);
                throw std::runtime_error("concatenated selection error points at the actual failing document token");
            }
            Require(TestEditor::Text(frame) == scene.text && !editor->Send(GetModify) && !editor->Send(CanUndo),
                    "positioned error preserves document and history");
        }
    }
    editor->Send(SetCopySeparator, 0, reinterpret_cast<intptr_t>(""));
    editor->Send(CallTipCancel);
    std::puts("PASS: real native error placement through default/custom selection separators and both main ranges");
}
#endif
void SyntaxErrorPlacement(EditorFrame* frame, int id) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    // The independent original popup calibration locates ')' at the real
    // second document line, including Unicode before the line break.
    for (const auto& [source, token] :
         {std::pair{"1+", 2}, std::pair{"1+\n)", 3}, std::pair{"\"中\";\n)", 7}, std::pair{"\"😀\";\n)", 8}}) {
        for (const bool reverse : {false, true}) {
            editor->Send(CallTipCancel);
            const auto end = static_cast<intptr_t>(std::string_view(source).size());
            TestEditor::ResetStream(editor, source, reverse ? end : 0, reverse ? 0 : end);
            constexpr const char* Calibration = "syntax error";
            editor->Send(ShowNotification, static_cast<uintptr_t>(token) << 2, reinterpret_cast<intptr_t>(Calibration));
            NativeSearch::DispatchEvents(frame);
            const auto popup = [editor] {
                auto* window = wxWindow::FindWindowByName("Color CallTip", editor);
                Require(window && window->IsShown(), "real syntax-error notification is shown");
                return window->GetScreenRect().GetTopLeft();
            };
            const auto expected = popup();
            editor->Send(CallTipCancel);
            NativeSearch::Command(frame, id);
            Require(popup() == expected && TestEditor::Text(frame) == source && !editor->Send(GetModify) &&
                        !editor->Send(CanUndo) && editor->Send(GetAnchor) == (reverse ? end : 0) &&
                        editor->Send(GetCurrentPos) == (reverse ? 0 : end),
                    "first-line and multiline syntax errors retain real source anchor, direction and history");
        }
    }
    editor->Send(CallTipCancel);
}
void EncodedFiles(EditorFrame* frame, int id) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    for (const auto& fixture : CalculationEncodingReferences) {
        const auto path = TestFiles::TemporaryDirectory() / (std::string(fixture.name) + ".txt");
        TestFiles::WriteBytes(path, fixture.before);
        editor->Send(SetSavePoint);
        Require(frame->Open(TestFiles::Filename(path), fixture.encoding).status == OpenStatus::Opened,
                "open real encoded expression through application");
        const auto originalBom = frame->DocumentHasBom();
        const auto originalEol = editor->Send(GetEOLMode);
        const auto expressionEnd = editor->Send(GetLineEndPosition, 0) - 5;
        editor->Send(SetSel, expressionEnd, 4);
        NativeSearch::Command(frame, id);
        Require(frame->DocumentEncoding() == fixture.encoding && frame->DocumentHasBom() == originalBom &&
                    editor->Send(GetEOLMode) == originalEol,
                "evaluation preserves current encoding, BOM and EOL metadata");
        TestFiles::RequireSavedUndoRedo(frame, path, fixture,
                                        {"saved expression/result has exact independent encoded bytes",
                                         "Undo and Save restore original encoded bytes",
                                         "Redo and Save restore result encoded bytes"});
    }
    std::puts("PASS: all ten delivered encodings, Unicode results, BOM/EOL and saved Undo/Redo bytes");
#ifdef __WXMSW__
    Require(frame->NewDocument(), "new empty native ANSI document");
    Require(frame->SelectEncoding(*NativeEncodingChoice()), "choose actual native ANSI encoding on empty document");
    const auto codePage = GetACP();
    const bool capturedAnsi = codePage == 936 || codePage == 1252 || codePage == CP_UTF8;
    const std::string expression = capturedAnsi ? R"("\ud83d\ude00")" : R"("A")";
    const std::string expectedResult = codePage == CP_UTF8 ? "😀" : capturedAnsi ? "??" : "A";
    TestEditor::ResetStream(editor, expression.c_str(), 0, static_cast<intptr_t>(expression.size()));
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == expression + " " + expectedResult,
            "native ANSI calculation retains original code-page substitution, including surrogate pairs");
    const auto path = TestFiles::TemporaryDirectory() / "native-ansi.txt";
    Require(frame->SaveAs(TestFiles::Filename(path)).status == SaveStatus::Saved &&
                TestFiles::Bytes(path) == expression + " " + expectedResult,
            "actual native ANSI saved bytes follow independent original conversion sample");
    if (codePage == 936 || codePage == 1252) {
        const bool dbcs = codePage == 936;
        const int sourceCharacters = dbcs ? 500 : 800;
        std::string nativeExpression = "\"";
        for (int character = 0; character < sourceCharacters; ++character)
            nativeExpression += dbcs ? "中" : "é";
        nativeExpression += dbcs ? "\".repeat(7)" : "\".repeat(4)";
        TestEditor::ResetStream(editor, nativeExpression.c_str(), 0, static_cast<intptr_t>(nativeExpression.size()));
        NativeSearch::Command(frame, id);
        Require(TestEditor::Text(frame) == nativeExpression && !editor->Send(GetModify) && !editor->Send(CanUndo),
                "native ANSI result capacity uses original native source bytes, rejecting oversized output without "
                "history");
    }
#endif
}
void Clipboard(bool seed) {
    wxTheClipboard->UsePrimarySelection(false);
    wxClipboardLocker lock;
    Require(!!lock, "open owned clipboard");
    const wxString text = wxString::FromUTF8("calculate-owned 中文😀");
    const wxDataFormat format("application/x-wxnotepad-calculation292");
    const std::string opaque("\0\1\x7f\xff", 4);
    if (seed) {
        auto composite = std::make_unique<wxDataObjectComposite>();
        composite->Add(std::make_unique<wxTextDataObject>(text).release(), true);
        auto custom = std::make_unique<wxCustomDataObject>(format);
        custom->SetData(opaque.size(), opaque.data());
        composite->Add(custom.release());
        Require(NativeClipboard::Publish(std::move(composite)), "seed independent clipboard data");
    } else {
        wxTextDataObject observed;
        wxCustomDataObject custom(format);
        Require(wxTheClipboard->GetData(observed) && observed.GetText() == text && wxTheClipboard->GetData(custom) &&
                    std::string(static_cast<const char*>(custom.GetData()), custom.GetSize()) == opaque,
                "calculation preserves clipboard text and opaque bytes");
    }
}
void ReferenceSample(EditorFrame* frame, int command, const CalculationReference& sample, bool reversed) {
    const std::string expression(sample.expression);
    const std::string before = "pre " + expression + " tail";
    const auto end = static_cast<intptr_t>(4 + expression.size());
    auto* editor = frame->Editor();
    editor->Send(Scintilla::Message::CallTipCancel);
    TestEditor::ResetStream(editor, before.c_str(), reversed ? end : 4, reversed ? 4 : end);
    NativeSearch::Command(frame, command);
    const std::string expected = "pre " + expression + sample.inserted + " tail";
    if (TestEditor::Text(frame) != expected) {
        DiagnosticPrint::Print(stderr, "Expression {} expected {} actual {}\n", expression, expected,
                               TestEditor::Text(frame));
        throw std::runtime_error("independent original expression bytes");
    }
    Require((editor->Send(Scintilla::Message::CallTipActive) != 0) == sample.error,
            "syntax and evaluation errors show native notification; empty values do not");
    if (std::string_view(sample.inserted).empty()) {
        Require(!editor->Send(Scintilla::Message::GetModify) && !editor->Send(Scintilla::Message::CanUndo) &&
                    editor->Send(Scintilla::Message::GetAnchor) == (reversed ? end : 4) &&
                    editor->Send(Scintilla::Message::GetCurrentPos) == (reversed ? 4 : end),
                "empty results and errors preserve selection, document and history");
    } else {
        Require(editor->Send(Scintilla::Message::GetAnchor) == end &&
                    editor->Send(Scintilla::Message::GetCurrentPos) ==
                        end + static_cast<intptr_t>(std::string_view(sample.inserted).size()),
                "forward result selection follows original for both source directions");
        editor->Send(Scintilla::Message::Undo);
        Require(TestEditor::Text(frame) == before && !editor->Send(Scintilla::Message::GetModify) &&
                    editor->Send(Scintilla::Message::GetAnchor) == (reversed ? end : 4) &&
                    editor->Send(Scintilla::Message::GetCurrentPos) == (reversed ? 4 : end),
                "single Undo restores original selection direction and save point");
        editor->Send(Scintilla::Message::Redo);
        Require(TestEditor::Text(frame) == expected && editor->Send(Scintilla::Message::GetModify),
                "single Redo restores complete result and modified document");
    }
}
void ReferenceSamples(EditorFrame* frame, int calculate, int evaluate) {
    for (const auto& [command, samples] :
         {std::pair{calculate, std::span<const CalculationReference>(CalculationReferences)},
          std::pair{evaluate, std::span<const CalculationReference>(EvaluationReferences)}}) {
        for (const auto& sample : samples) {
            for (const bool reversed : {false, true}) {
                ReferenceSample(frame, command, sample, reversed);
            }
        }
    }
}
void CapacityLimits(EditorFrame* frame, int id, int evaluate) {
    std::string originalLongExpression;
    for (int term = 0; term < 550; ++term)
        originalLongExpression += "1+";
    originalLongExpression += '1';
    TestEditor::ResetStream(frame->Editor(), originalLongExpression.c_str(), 0,
                            static_cast<intptr_t>(originalLongExpression.size()));
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == originalLongExpression &&
                !frame->Editor()->Send(Scintilla::Message::GetModify) &&
                frame->Editor()->Send(Scintilla::Message::CallTipActive),
            "original wsprintf Math wrapper limit reports error without document/history changes");
    TestEditor::ResetStream(frame->Editor(), originalLongExpression.c_str(), 0,
                            static_cast<intptr_t>(originalLongExpression.size()));
    NativeSearch::Command(frame, evaluate);
    Require(TestEditor::Text(frame) == originalLongExpression + " 551",
            "direct evaluation accepts independently captured raw source beyond 1024 UTF-16 units");
    for (const int characters : {3071, 3072}) {
        const auto expression = "\"x\".repeat(" + std::to_string(characters) + ")";
        TestEditor::ResetStream(frame->Editor(), expression.c_str(), 0, static_cast<intptr_t>(expression.size()));
        NativeSearch::Command(frame, evaluate);
        const auto expected = characters == 3071 ? expression + " " + std::string(3071, 'x') : expression;
        Require(TestEditor::Text(frame) == expected,
                "direct evaluation retains captured 3071/3072 UTF-16 result-capacity boundary");
        Require((frame->Editor()->Send(Scintilla::Message::CanUndo) != 0) == (characters == 3071),
                "capacity rejection creates no undo history");
    }
}
void ExerciseCalculationCommands(EditorFrame* frame) {
    const int evaluate = frame->GetMenuBar()->FindMenuItem("Tools", "Evaluate JS Expression");
    Require(evaluate != wxNOT_FOUND, "Web Tools exposes original Evaluate JS Expression");
    const int id = frame->GetMenuBar()->FindMenuItem("Tools", "Calculate Expression");
    Require(id != wxNOT_FOUND, "Tools Action on Selection exposes original Calculate Expression");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->FindItem(id)->IsEnabled(), "empty selection disables calculation");
    std::puts("PASS: original Calculate Expression menu and empty-selection availability");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!frame->GetMenuBar()->FindItem(evaluate)->IsEnabled(), "empty selection disables direct evaluation");
    const auto* web = frame->GetMenuBar()->FindItem(evaluate)->GetMenu();
    Require(web->GetMenuItemCount() == 10 && web->FindItemByPosition(0)->GetItemLabelText() == "CSS/JS/JSON Compress" &&
                web->FindItemByPosition(1)->GetItemLabelText() == "CSS/JS/JSON Pretty" &&
                web->FindItemByPosition(2)->IsSeparator() && web->FindItemByPosition(3)->GetId() == evaluate,
            "raw command follows original Web Tools formatting separator without a shortcut");
    Clipboard(true);
    TestEditor::ResetStream(frame->Editor(), "pre 1+2*3 tail", 4, 9);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "pre 1+2*3 7 tail",
            "original JavaScript precedence inserts result after expression");
    Require(frame->Editor()->Send(Scintilla::Message::GetAnchor) == 9 &&
                frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == 11,
            "inserted selection includes original leading space");
    frame->Editor()->Send(Scintilla::Message::Undo);
    Require(TestEditor::Text(frame) == "pre 1+2*3 tail" && !frame->Editor()->Send(Scintilla::Message::GetModify),
            "single Undo restores original document save point");
    ReferenceSamples(frame, id, evaluate);
    std::puts("PASS: independent original JavaScript/Math, types, objects, fresh state, errors and Undo/Redo");
    SelectionModes(frame, id);
    SelectionModes(frame, evaluate);
    ResultBoundaries(frame, id);
    ResultBoundaries(frame, evaluate);
    ProtectedResults(frame, id);
    ProtectedResults(frame, evaluate);
#ifndef __WXMSW__
    ErrorPlacement(frame, id);
    ErrorPlacement(frame, evaluate);
#endif
    CapacityLimits(frame, id, evaluate);
    TestEditor::ResetStream(frame->Editor(), "var PI=7;PI", 0, 11);
    NativeSearch::Command(frame, id);
    Require(TestEditor::Text(frame) == "var PI=7;PI 3.14159265358979312",
            "Calculate retains original Math-scope PI shadowing");
    TestEditor::ResetStream(frame->Editor(), "var PI=7;PI", 0, 11);
    NativeSearch::Command(frame, evaluate);
    Require(TestEditor::Text(frame) == "var PI=7;PI 7", "raw evaluation retains global PI shadowing");
    SyntaxErrorPlacement(frame, id);
    SyntaxErrorPlacement(frame, evaluate);
    EncodedFiles(frame, id);
    EncodedFiles(frame, evaluate);
    SyntaxErrorPlacement(frame, evaluate);
    Clipboard(false);
}
class CalculateExpressionApp final : public wxApp {
public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(TestFiles::TemporaryDirectory() / "calc.ini"));
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool presented) {
            try {
                Require(presented, "owned calculation frame presented");
                ExerciseCalculationCommands(frame);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                result_ = 1;
            }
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
    int result_ = 0;
};
} // namespace
wxIMPLEMENT_APP(CalculateExpressionApp);
