#include "diagnostics/print.h"
#include "native_renderer_helpers.h"
#include "native_search_helpers.h"
#include "syntax/syntax_scheme.h"
#include "document/document_session.h"
#include "native_transform_helpers.h"
#ifdef __WXGTK__
#include "protected_style.h"
#endif
#include <wx/wx.h>
#include <wx/timer.h>
#include <initializer_list>
#include "auto_insertion_reference.h"
#include <cstdio>
#include <print>
#include <stdexcept>
#include <utility>
namespace {
void Character(EditorControl* editor, int ch) {
    wxKeyEvent event(wxEVT_CHAR);
    event.m_keyCode = ch;
    event.m_uniChar = ch;
    event.SetEventObject(editor);
    editor->GetEventHandler()->ProcessEvent(event);
}
void State(EditorControl* editor, const AutoInsertionReference::State& state) {
    using enum Scintilla::Message;
    if (NativeSearch::Text(editor) != state.text) {
        std::println(stderr, "actual='{}' expected='{}'", NativeSearch::Text(editor).c_str(), state.text);
        throw std::runtime_error("character notification must reproduce original text");
    }
    if (editor->Send(GetAnchor) != state.anchor || editor->Send(GetCurrentPos) != state.caret)
        throw std::runtime_error("original anchor and caret direction");
    if (editor->Send(GetSelections) != static_cast<intptr_t>(state.selections.size()))
        throw std::runtime_error("original selection count");
    size_t index = 0;
    for (const auto& selection : state.selections) {
        if (editor->Send(GetSelectionNAnchor, index) != selection.anchor ||
            editor->Send(GetSelectionNCaret, index) != selection.caret)
            throw std::runtime_error("original additional selection positions");
        ++index;
    }
    if (bool(editor->Send(GetModify)) != state.modified || bool(editor->Send(CanUndo)) != state.canUndo ||
        bool(editor->Send(CanRedo)) != state.canRedo)
        throw std::runtime_error("original modification and history state");
}
#ifdef __WXGTK__
void CheckImeCommit(EditorControl* editor) {
    using enum Scintilla::Message;
    if (!editor->m_imContext) throw std::runtime_error("realized editor has a GTK input context");
    TestEditor::ResetStream(editor, "old", 3, 0);
    constexpr auto phrase = "(中文),😀";
    g_signal_emit_by_name(editor->m_imContext, "commit", phrase);
    if (NativeSearch::Text(editor) != phrase) {
        std::println(stderr, "GTK committed '{}' as '{}'", phrase, NativeSearch::Text(editor));
        throw std::runtime_error("GTK input replaces the selected text with the entire phrase verbatim");
    }
    editor->Send(Undo);
    if (NativeSearch::Text(editor) != "old" || editor->Send(CanUndo))
        throw std::runtime_error("one Undo restores the selection before the GTK commit");
    editor->Send(Redo);
    if (NativeSearch::Text(editor) != phrase) throw std::runtime_error("one Redo restores the GTK phrase");
    TestEditor::ResetStream(editor, "");
    g_signal_emit_by_name(editor->m_imContext, "commit", "(");
    if (NativeSearch::Text(editor) != "()") throw std::runtime_error("ordinary GTK key commits still pair brackets");
    TestEditor::ResetStream(editor, "al", 2, 2);
    editor->Send(AutoCSetSeparator, ' ');
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
    if (!editor->Send(AutoCActive)) throw std::runtime_error("GTK completion opens before preedit");
    g_signal_emit_by_name(editor->m_imContext, "preedit-start");
    const bool dismissed = !editor->Send(AutoCActive);
    g_signal_emit_by_name(editor->m_imContext, "preedit-end");
    if (!dismissed || NativeSearch::Text(editor) != "al")
        throw std::runtime_error("GTK preedit takes over without accepting the outstanding completion");
    TestEditor::ResetStream(editor, "abc");
    editor->Send(SetOvertype, 1);
    {
        TestEditor::ProtectedStyle locked(editor);
        locked.Protect(1);
        g_signal_emit_by_name(editor->m_imContext, "commit", "😀中");
        if (NativeSearch::Text(editor) != "abc" || editor->Send(CanUndo))
            throw std::runtime_error("protected second character rejects the whole GTK phrase");
    }
    g_signal_emit_by_name(editor->m_imContext, "commit", "😀中");
    editor->Send(SetOvertype, 0);
    if (NativeSearch::Text(editor) != "😀中c") throw std::runtime_error("GTK overtype counts Unicode characters");
}
#endif
void CheckMixedRowTyping(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::PlainText);
    for (const auto ch : {'X', '('}) {
        for (const bool reverse : {false, true}) {
            TestEditor::ResetStream(editor, "a\rbc\nd", reverse ? 4 : 2, reverse ? 2 : 4);
            const auto middle = editor->Send(MarkerAdd, 1, 0);
            const auto last = editor->Send(MarkerAdd, 2, 0);
            const auto check = [&] {
                const bool enclosed = ch == '(';
                if (NativeSearch::Text(editor) != (enclosed ? "a\r(bc)\nd" : "a\rX\nd"))
                    throw std::runtime_error("typing replaces or encloses the middle row");
                TestEditor::RequireSelection(editor, enclosed && reverse ? 5 : 3, enclosed && !reverse ? 5 : 3,
                                             "typing keeps the correct selection direction");
                if (editor->Send(MarkerLineFromHandle, middle) != 1 || editor->Send(MarkerLineFromHandle, last) != 2)
                    throw std::runtime_error("typing keeps bookmarks on the same mixed-ending rows");
            };
            Character(editor, ch);
            check();
            editor->Send(Undo);
            if (NativeSearch::Text(editor) != "a\rbc\nd" || editor->Send(CanUndo) ||
                editor->Send(MarkerLineFromHandle, middle) != 1 || editor->Send(MarkerLineFromHandle, last) != 2)
                throw std::runtime_error("Undo restores the original row and both bookmarks");
            TestEditor::RequireSelection(editor, reverse ? 4 : 2, reverse ? 2 : 4, "Undo restores the directed range");
            editor->Send(Redo);
            check();
        }
    }
    const auto overtype = editor->Send(GetOvertype);
    editor->Send(SetOvertype, 1);
    TestEditor::ResetStream(editor, "a\r中\nd", 2, 2);
    const auto marker = editor->Send(MarkerAdd, 1, 0);
    Character(editor, 'Z');
    editor->Send(SetOvertype, overtype);
    if (NativeSearch::Text(editor) != "a\rZ\nd" || editor->Send(MarkerLineFromHandle, marker) != 1)
        throw std::runtime_error("overtype keeps the bookmark when replacing a one-character row");
    editor->Send(Undo);
    if (NativeSearch::Text(editor) != "a\r中\nd" || editor->Send(CanUndo) ||
        editor->Send(MarkerLineFromHandle, marker) != 1)
        throw std::runtime_error("Undo restores the multibyte row and its bookmark");
    editor->Send(Redo);
    TestEditor::RequireSelection(editor, 3, 3, "Redo keeps the caret after the overtyped character");
}
void CheckMixedRowMultiTyping(EditorControl* editor) {
    using enum Scintilla::Message;
    const auto multiple = editor->Send(GetMultipleSelection);
    const auto typing = editor->Send(GetAdditionalSelectionTyping);
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    const auto overtype = editor->Send(GetOvertype);
    for (const bool overwrite : {false, true}) {
        editor->Send(SetOvertype, overwrite);
        for (const bool rectangle : {false, true}) {
            for (const bool reverse : {false, true}) {
                constexpr auto before = "a\rb\nc\rd\ne";
                TestEditor::ResetStream(editor, before, 0, 0);
                const auto endFirst = overwrite ? 2 : 3;
                const auto endLast = overwrite ? 6 : 7;
                if (rectangle) {
                    editor->Send(SetRectangularSelectionAnchor, reverse ? endLast : 2);
                    editor->Send(SetRectangularSelectionCaret, reverse ? 2 : endLast);
                } else {
                    editor->Send(SetSel, reverse ? endLast : 2, reverse ? 6 : endFirst);
                    editor->Send(AddSelection, reverse ? 2 : endLast, reverse ? endFirst : 6);
                }
                const auto first = editor->Send(MarkerAdd, 1, 0);
                const auto third = editor->Send(MarkerAdd, 3, 0);
                const auto check = [&] {
                    if (NativeSearch::Text(editor) != (rectangle ? "a\rX\nX\rX\ne" : "a\rX\nc\rX\ne") ||
                        editor->Send(GetSelections) != (rectangle ? 3 : 2) ||
                        editor->Send(GetSelectionNCaret, 0) != (reverse ? 7 : 3) ||
                        editor->Send(GetSelectionNCaret, rectangle ? 2 : 1) != (reverse ? 3 : 7))
                        throw std::runtime_error("typing follows each original row in creation order");
                    if (editor->Send(MarkerLineFromHandle, first) != 1 ||
                        editor->Send(MarkerLineFromHandle, third) != 3)
                        throw std::runtime_error("multi-selection typing preserves the bookmarks on both mixed rows");
                };
                Character(editor, 'X');
                check();
                editor->Send(Undo);
                if (NativeSearch::Text(editor) != before || editor->Send(CanUndo) ||
                    bool(editor->Send(SelectionIsRectangle)) != rectangle ||
                    bool(editor->Send(GetSelectionEmpty)) != overwrite)
                    throw std::runtime_error("one Undo restores the original mixed rows and selection shape");
                editor->Send(Redo);
                check();
            }
        }
    }
    editor->Send(SetOvertype, overtype);
    for (const auto ch : {'X', '('}) {
        for (const bool reverse : {false, true}) {
            constexpr auto before = "p\nqa\rXY\nb";
            TestEditor::ResetStream(editor, before, reverse ? 5 : 1, reverse ? 7 : 2);
            editor->Send(AddSelection, reverse ? 2 : 7, reverse ? 1 : 5);
            const auto row = editor->Send(MarkerAdd, 2, 0);
            const auto following = editor->Send(MarkerAdd, 3, 0);
            const auto check = [&] {
                const bool enclose = ch == '(';
                const auto line = enclose ? 2 : 1;
                if (NativeSearch::Text(editor) != (enclose ? "p(\n)qa\r(XY)\nb" : "pXqa\rX\nb") ||
                    editor->Send(GetSelections) != 2)
                    throw std::runtime_error("typing edits both the earlier separator and the selected row");
                if (editor->Send(MarkerLineFromHandle, row) != line ||
                    editor->Send(MarkerLineFromHandle, following) != line + 1)
                    throw std::runtime_error("a multiline selection must not displace another row's bookmark");
            };
            Character(editor, ch);
            check();
            editor->Send(Undo);
            if (NativeSearch::Text(editor) != before || editor->Send(CanUndo) || editor->Send(GetSelections) != 2 ||
                editor->Send(MarkerLineFromHandle, row) != 2 || editor->Send(MarkerLineFromHandle, following) != 3)
                throw std::runtime_error("Undo restores the earlier separator and both bookmarks");
            editor->Send(Redo);
            check();
        }
    }
    editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
    editor->Send(SetAdditionalSelectionTyping, typing);
    editor->Send(SetMultipleSelection, multiple);
}

void CheckNativeEnclosure(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::PlainText);
    const NativeByteRanges before{{1, 3}, {6, 8}};
    EditorCoreObservation::SetNativeText(*editor, "AéB CéD", before);
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(SetSel, 4, 0);
    editor->Send(AddSelection, 9, 5);
    Character(editor, '(');
    const NativeByteRanges after{{2, 4}, {9, 11}};
    if (NativeSearch::Text(editor) != "(AéB) (CéD)" || *editor->RawNativeBytes() != after)
        throw std::runtime_error("typing parentheses retains the native bytes in both directed selections");
    editor->Send(Undo);
    if (NativeSearch::Text(editor) != "AéB CéD" || *editor->RawNativeBytes() != before || editor->Send(CanUndo))
        throw std::runtime_error("Undo restores native bytes before typed enclosure");
    editor->Send(Redo);
    if (*editor->RawNativeBytes() != after) throw std::runtime_error("Redo retains native bytes in both enclosures");
    editor->Send(SetSel, 0, 0);
}

void CheckNativeBraceInsertion(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::PlainText);
    EditorCoreObservation::SetNativeText(*editor, "\x81]", {{0, 2}});
    editor->Send(GotoPos, 0);
    Character(editor, '[');
    if (NativeSearch::Text(editor) != "[]\x81]" || *editor->RawNativeBytes() != NativeByteRanges{{2, 4}})
        throw std::runtime_error("a native trail cannot supply the closing bracket");
    EditorCoreObservation::SetNativeText(*editor, "\x81{ }", {{0, 2}});
    editor->Send(GotoPos, 2);
    Character(editor, '{');
    if (NativeSearch::Text(editor) != "\x81{{ }" || *editor->RawNativeBytes() != NativeByteRanges{{0, 2}})
        throw std::runtime_error("a native trail cannot claim an existing closing brace");
}

void CheckQuoteEscapes(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Cpp);
    bool passed = true;
    for (const bool native : {false, true}) {
        const NativeByteRanges raw = native ? NativeByteRanges{{1, 3}} : NativeByteRanges{};
        for (size_t count = 0; count <= 5; ++count) {
            // GBK 81 5C is one character. Only literal backslashes escape the typed quote.
            const std::string prefix = std::string(native ? "\"\x81\\" : "\"") + std::string(count, '\\');
            EditorCoreObservation::SetNativeText(*editor, prefix, raw);
            editor->Send(GotoPos, prefix.size());
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            Character(editor, '"');
            const auto expected = prefix + (count % 2 ? "\"" : "\"\"");
            if (NativeSearch::Text(editor) != expected || *editor->RawNativeBytes() != raw ||
                editor->Send(GetCurrentPos) != static_cast<intptr_t>(prefix.size() + 1)) {
                std::println(stderr, "quote after native={} slashes={} actual length={} expected={}", native, count,
                             editor->Send(GetLength), expected.size());
                passed = false;
            }
        }
    }
    if (!passed) throw std::runtime_error("quote pairing must respect literal escape runs");
    EditorCoreObservation::SetNativeText(*editor, "\"\x81\\", {{1, 3}});
    editor->Send(DeleteRange, 1, 1);
    editor->Send(GotoPos, 2);
    Character(editor, '"');
    if (NativeSearch::Text(editor) != "\"\\\"")
        throw std::runtime_error("a backslash escapes a typed quote after deletion of its native lead byte");
}

void CheckSingleQuotePrefixes(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Cpp);
    const auto check = [&](std::string prefix, NativeByteRanges raw, bool pair) {
        EditorCoreObservation::SetNativeText(*editor, prefix, raw);
        editor->Send(GotoPos, prefix.size());
        editor->Send(EmptyUndoBuffer);
        Character(editor, '\'');
        const bool matched =
            NativeSearch::Text(editor) == prefix + (pair ? "''" : "'") && *editor->RawNativeBytes() == raw;
        if (!matched) std::println(stderr, "single quote prefix bytes={} expected pair={}", prefix.size(), pair);
        return matched;
    };
    // A GBK trail must not act as punctuation before L, or as the u in u8.
    bool passed = check("丂", {}, false);
    passed &= check("丂L", {}, false);
    passed &= check("u8", {}, true);
    passed &= check(" u8", {}, true);
    passed &= check("menu8", {}, false);
    passed &= check("丂u8", {}, false);
    passed &= check("\x81@u8", {{0, 2}}, false);
    passed &= check("@L", {}, true);
    passed &= check("\x81@", {{0, 2}}, false);
    passed &= check("\x81@L", {{0, 2}}, false);
    passed &= check("\x81u8", {{0, 2}}, false);
    ApplySyntaxLanguage(*editor, SyntaxLanguage::Python);
    for (const auto* prefix : {"fr", " Rf", "bR", "rB", "Tr", "rT", "u"})
        passed &= check(prefix, {}, true);
    for (const auto* word : {"attr", "buf", "bf", "ff", "tf", "丂fr"})
        passed &= check(word, {}, false);
    passed &= check("\x81@fr", {{0, 2}}, false);
    if (!passed) throw std::runtime_error("single quote pairing requires a standalone literal prefix");
}

void CheckBeforePaint(EditorControl* editor) {
    using enum Scintilla::Message;
    struct Scene {
        SyntaxLanguage language;
        const char* before;
        intptr_t caret;
        char typed;
        const char* after;
    };
    // Same cases as the styled reference fixtures, but the next key
    // arrives before paint has styled a paste or other preceding edit.
    constexpr Scene scenes[] = {
        {SyntaxLanguage::Cpp, "vector", 6, '<', "vector<>"},
        {SyntaxLanguage::Cpp, "'a'", 2, '(', "'a('"},
        {SyntaxLanguage::Cpp, R"("\")", 2, '"', R"("\"")"},
        {SyntaxLanguage::Html, "<script>a<b", 11, '>', "<script>a<b>"},
        {SyntaxLanguage::Html, "<style>a<b", 10, '>', "<style>a<b>"},
    };
    bool passed = true;
    for (const auto& scene : scenes) {
        ApplySyntaxLanguage(*editor, scene.language);
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>(scene.before));
        editor->Send(GotoPos, scene.caret);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        Character(editor, scene.typed);
        if (NativeSearch::Text(editor) != scene.after) {
            std::println(stderr, "before paint: actual='{}' expected='{}'", NativeSearch::Text(editor), scene.after);
            passed = false;
        }
    }
    if (!passed) throw std::runtime_error("typing before repaint must use the current syntax context");
}

void CheckGb18030Insertion(EditorControl* editor) {
    const TestFiles::TemporaryRoot directory;
    const auto path = directory.Path() / "auto-insertion.cpp";
    TestFiles::WriteBytes(path, "seed");
    DocumentSession document(*editor);
    const EncodingChoice gb18030(FileEncoding::Gb18030, false, true);
    if (document.Load(DocumentLoad::Open{TestFiles::Filename(path), gb18030}).status != OpenStatus::Opened)
        throw std::runtime_error("open a GB18030 document for automatic insertion");
    CheckNativeBraceInsertion(editor);
    CheckQuoteEscapes(editor);
    CheckSingleQuotePrefixes(editor);
    if (document.New().status != OpenStatus::Opened) throw std::runtime_error("reset automatic insertion document");
}

class AutoInsertionApp final : public wxApp {
public:
    bool OnInit() override {
        frame_ = new EditorFrame;
        TestRenderer::Select(frame_->Editor());
        frame_->ShowWithoutActivating();
        timer_.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Step(); }, timer_.GetId());
        CallAfter([this] { Step(); });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override { return result_; }

private:
    void Step() {
        try {
            using enum Scintilla::Message;
            auto* editor = frame_->Editor();
            if (!next_) {
#ifdef __WXGTK__
                CheckImeCommit(editor);
#endif
                CheckBeforePaint(editor);
                CheckMixedRowTyping(editor);
                CheckMixedRowMultiTyping(editor);
                CheckQuoteEscapes(editor);
                CheckSingleQuotePrefixes(editor);
                CheckNativeBraceInsertion(editor);
                CheckNativeEnclosure(editor);
                CheckGb18030Insertion(editor);
#ifdef __WXMSW__
                TestFiles::CheckNativeTransform(frame_, TestFiles::TemporaryDirectory("typed-quote.txt"), "a\xc2\x81z",
                                                "\"a\xc2\x81z\"", [](EditorControl& control) {
                                                    control.Send(SelectAll);
                                                    Character(&control, '"');
                                                });
#endif
            }
            const auto& item = AutoInsertionReference::cases[next_];
            std::println("case {:d} language={:d} ch={:d}", next_++,
                         static_cast<int>(std::to_underlying(item.language)), item.character);
            editor->Send(SetReadOnly, 0);
            ApplySyntaxLanguage(*editor, item.language);
            editor->Send(SetUndoSelectionHistory, 0);
            editor->Send(SetText, 0, reinterpret_cast<intptr_t>(item.before));
            editor->Send(SetSel, item.anchor, item.position);
            if (item.extraCaret >= 0) editor->Send(AddSelection, item.extraCaret, item.extraAnchor);
            editor->Send(SetOvertype, item.overtype);
            editor->Send(EmptyUndoBuffer);
            editor->Send(SetSavePoint);
            editor->Send(SetUndoSelectionHistory, 3);
            editor->Send(Colourise, 0, -1);
            editor->Send(SetReadOnly, item.readOnly);
            Character(editor, item.character);
            State(editor, item.after);
            for (const auto& state : item.undo) {
                editor->Send(Undo);
                State(editor, state);
            }
            for (const auto& state : item.redo) {
                editor->Send(Redo);
                State(editor, state);
            }
            DocumentSession document(*editor);
            const auto path = TestFiles::TemporaryDirectory("auto-insertion.txt");
            if (document.SaveCopy(TestFiles::Filename(path)).status != SaveStatus::Saved ||
                TestFiles::Bytes(path) != item.saved)
                throw std::runtime_error("saved bytes reproduce independently captured original file");
            if (next_ < AutoInsertionReference::cases.size()) {
                // A native timer returns to the GUI loop between independent
                // cases so painting, input and accessibility requests can run.
                if (!timer_.StartOnce(1)) throw std::runtime_error("schedule the next automatic-insertion case");
                return;
            }
            editor->Send(SetReadOnly, 0);
            std::puts("PASS: original character notifications, styles, read-only state and Undo/Redo");
            result_ = 0;
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        }
        timer_.Stop();
        frame_->Destroy();
        ExitMainLoop();
    }
    EditorFrame* frame_ = nullptr;
    wxTimer timer_;
    size_t next_ = 0;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(AutoInsertionApp);
