#include "editor/editor_core.h"
#include "app/editor_frame.h"
#include "editor/editor_ids.h"
#include "document/document_session.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "protected_style.h"
#include "syntax/syntax_scheme.h"
#include <wx/wx.h>
#include <wx/modalhook.h>
#include <wx/dnd.h>
#include <imm.h>
#include <cstdio>
#include <stdexcept>
#include <vector>

struct EditorCoreObservation {
    static bool Insert(EditorControl& editor, std::wstring_view text, Scintilla::CharacterSource source) {
        return editor.core_->InsertImeText(text, source);
    }
    static void Preedit(EditorControl& editor) {
        constexpr unsigned char marks[] = {Scintilla::Internal::IndicatorInput, Scintilla::Internal::IndicatorInput};
        editor.core_->InsertImeText(L"zh", Scintilla::CharacterSource::TentativeInput, marks);
    }
    static void PreviewAt(EditorControl& editor, std::wstring_view text, intptr_t cursor) {
        if (!editor.core_->InsertImeText(text, Scintilla::CharacterSource::TentativeInput))
            throw std::runtime_error("IME preview must be accepted");
        editor.core_->PositionImeCarets(text, cursor);
    }
    static void Cancel(EditorControl& editor) { editor.core_->UndoImePreedit(); }
    static void Commit(EditorControl& editor) {
        editor.core_->InsertImeText(L"中文", Scintilla::CharacterSource::ImeResult);
    }
};

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckVirtualInput(EditorControl* editor) {
    using enum Scintilla::Message;
    editor->Send(SetVirtualSpaceOptions, std::to_underlying(Scintilla::VirtualSpace::UserAccessible));
    editor->Send(SetMultipleSelection, 1);
    editor->Send(SetAdditionalSelectionTyping, 1);
    editor->Send(SetUseTabs, 1);
    editor->SetIndentationWidths(4, 4);
    for (const bool preedit : {false, true}) {
        for (const bool mixed : {false, true}) {
            for (const auto& columns : {std::vector{2}, std::vector{1, 3}, std::vector{3, 1}}) {
                const auto original = mixed ? "a\r  \nend" : "a\n  \nend";
                TestEditor::ResetStream(editor, original, 4, 4);
                const auto count = std::ssize(columns);
                if (count > 1) editor->Send(AddSelection, 4, 4);
                for (int i = 0; i < count; ++i) {
                    editor->Send(SetSelectionNAnchorVirtualSpace, i, columns[i]);
                    editor->Send(SetSelectionNCaretVirtualSpace, i, columns[i]);
                }
                const auto marker = editor->Send(MarkerAdd, 1, EditorMarker::Bookmark);
                const auto restored = [&] {
                    Require(TestEditor::Text(editor) == original && !editor->Send(CanUndo) &&
                                !editor->Send(GetModify) && editor->Send(MarkerLineFromHandle, marker) == 1 &&
                                editor->Send(GetSelections) == count && editor->Send(GetMainSelection) == count - 1,
                            "IME cancellation and Undo restore the original row, bookmark and save point");
                    for (int i = 0; i < count; ++i)
                        Require(editor->Send(GetSelectionNCaret, i) == 4 &&
                                    editor->Send(GetSelectionNCaretVirtualSpace, i) == columns[i] &&
                                    editor->Send(GetSelectionNAnchorVirtualSpace, i) == columns[i],
                                "IME restores each original virtual column");
                };
                const auto check = [&](const std::string& word) {
                    const auto expected = std::string(mixed ? "a\r" : "a\n") +
                                          (count > 1 ? "   " + word + "  " + word : "\t" + word) + "\nend";
                    Require(TestEditor::Text(editor) == expected && editor->Send(MarkerLineFromHandle, marker) == 1,
                            "IME input respects virtual carets and blank-line markers");
                };
                if (preedit) {
                    EditorCoreObservation::Preedit(*editor);
                    check("zh");
                    EditorCoreObservation::Cancel(*editor);
                    restored();
                }
                EditorCoreObservation::Commit(*editor);
                check("中文");
                editor->Send(Undo);
                restored();
                editor->Send(Redo);
                check("中文");
                editor->Send(MarkerDeleteHandle, marker);
            }
        }
    }
    TestEditor::ResetStream(editor, "a\rword\nend", 6, 2);
    EditorCoreObservation::Preedit(*editor);
    Require(TestEditor::Text(editor) == "a\rzh\nend", "IME preedit replaces selected text");
    EditorCoreObservation::Cancel(*editor);
    Require(TestEditor::Text(editor) == "a\rword\nend" && !editor->Send(CanUndo) && !editor->Send(GetModify),
            "cancelling preedit restores selected text without an edit");
    TestEditor::RequireSelection(editor, 6, 2, "cancelling preedit restores selection direction");
    EditorCoreObservation::Commit(*editor);
    Require(TestEditor::Text(editor) == "a\r中文\nend", "a committed IME word replaces the selection once");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "a\rword\nend" && !editor->Send(CanUndo),
            "one Undo restores text replaced by a committed word");
    TestEditor::RequireSelection(editor, 6, 2, "Undo restores the original selected word");
}

void CheckRejectedInput(EditorControl* editor) {
    using enum Scintilla::Message;
    constexpr auto indicator = Scintilla::Internal::IndicatorInput;
    TestEditor::ResetStream(editor, "abcd", 3, 1);
    editor->Send(SetUndoCollection, 0);
    EditorCoreObservation::Preedit(*editor);
    EditorCoreObservation::Cancel(*editor);
    const bool cancelled = TestEditor::Text(editor) == "abcd";
    EditorCoreObservation::Commit(*editor);
    const bool committed = TestEditor::Text(editor) == "a中文d" && !editor->Send(CanUndo);
    editor->Send(SetUndoCollection, 1);
    bool untouched = true;
    for (const bool overtype : {false, true}) {
        for (const bool multiple : {false, true}) {
            const int pos = overtype ? 0 : 2;
            TestEditor::ResetStream(editor, "abcd", pos, pos);
            editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
            editor->Send(Undo);
            editor->Send(SetSel, pos, pos);
            editor->Send(SetOvertype, overtype);
            if (multiple) editor->Send(AddSelection, 4, 4);
            TestEditor::ProtectedStyle locked(editor);
            locked.Protect(1);
            locked.Protect(2);
            Require(editor->Send(CanRedo), "rejected input starts with a pending Redo");
            EditorCoreObservation::Preedit(*editor);
            const bool marked = editor->Send(IndicatorValueAt, indicator, 0) ||
                                editor->Send(IndicatorValueAt, indicator, 1) ||
                                editor->Send(IndicatorValueAt, indicator, 3);
            EditorCoreObservation::Cancel(*editor);
            EditorCoreObservation::Commit(*editor);
            const bool intact = !marked && TestEditor::Text(editor) == "abcd" && editor->Send(CanRedo) &&
                                !editor->Send(CanUndo) && editor->Send(GetSelectionNCaret, 0) == pos &&
                                editor->Send(GetSelections) == (multiple ? 2 : 1);
            if (!intact)
                std::fprintf(stderr, "protected IME overtype=%d multiple=%d marked=%d redo=%d text=%s\n", overtype,
                             multiple, marked, !!editor->Send(CanRedo), TestEditor::Text(editor).c_str());
            untouched &= intact;
        }
    }
    editor->Send(SetOvertype, 0);
    Require(cancelled && committed,
            "without Undo, preedit leaves no bytes and only confirmed text replaces the selection");
    Require(untouched, "rejected IME input leaves protected text, indicators, selections and Redo intact");
    for (const int edge : {1, 3}) {
        TestEditor::ResetStream(editor, "abcd", edge, edge);
        TestEditor::ProtectedStyle locked(editor);
        locked.Protect(1);
        locked.Protect(2);
        constexpr int mark = 37;
        editor->Send(SetIndicatorCurrent, EditorIndicator::Occurrence);
        editor->Send(SetIndicatorValue, mark);
        EditorCoreObservation::Preedit(*editor);
        Require(editor->Send(IndicatorValueAt, indicator, edge) && editor->Send(IndicatorValueAt, indicator, edge + 1),
                "preedit marks both letters at a writable edge");
        Require(editor->Send(GetIndicatorCurrent) == EditorIndicator::Occurrence &&
                    editor->Send(GetIndicatorValue) == mark,
                "painting the composition preserves the caller's indicator and value");
        EditorCoreObservation::Cancel(*editor);
        Require(editor->Send(GetIndicatorCurrent) == EditorIndicator::Occurrence &&
                    editor->Send(GetIndicatorValue) == mark,
                "cancelling the composition preserves the caller's indicator and value");
        EditorCoreObservation::Commit(*editor);
        Require(TestEditor::Text(editor) == std::string("abcd").insert(edge, "中文"),
                "IME allows insertion on either side of a protected span");
    }
}

void CheckPreeditHistory(EditorControl* editor) {
    using enum Scintilla::Message;
    for (const bool saved : {false, true}) {
        TestEditor::ResetStream(editor, "abcd", 3, 1);
        EditorCoreObservation::Commit(*editor);
        if (saved) editor->Send(SetSavePoint);
        editor->Send(Undo);
        Require(editor->Send(CanRedo) && !!editor->Send(GetModify) == saved, "pending Redo before preedit");
        editor->Send(SetSel, 0, 1);
        for (int update = 0; update < 2; ++update) {
            EditorCoreObservation::Preedit(*editor);
            Require(TestEditor::Text(editor) == "zhbcd", "preedit remains visible before cancellation");
            EditorCoreObservation::Cancel(*editor);
            Require(editor->Send(CanRedo) && !editor->Send(CanUndo) && !!editor->Send(GetModify) == saved,
                    "cancelled preedit keeps the pending Redo and its save point");
            TestEditor::RequireSelection(editor, 0, 1, "each cancelled preview restores its own selection");
        }
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == "a中文d" && !!editor->Send(GetModify) != saved,
                "Redo after a preview reaches the original edit and save point");
        TestEditor::RequireSelection(editor, 7, 7, "Redo restores the committed caret after preedit");
        editor->Send(Undo);
        TestEditor::RequireSelection(editor, 3, 1, "Undo restores the committed selection after preedit");
    }

    TestEditor::ResetStream(editor, "ab", 1, 1);
    editor->Send(SetTargetRange, 1, 1);
    editor->ReplaceTargetWithNativeBytes("\x81]", {{0, 2}});
    editor->Send(Undo);
    EditorCoreObservation::Preedit(*editor);
    EditorCoreObservation::Cancel(*editor);
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "a\x81]b" && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}},
            "Redo after cancelled preedit restores the native bytes and their provenance");
    editor->Send(SetSel, 1, 3);
    EditorCoreObservation::Preedit(*editor);
    Require(editor->RawNativeBytes()->empty(), "preedit temporarily replaces the native bytes");
    editor->Send(SetReadOnly, 1);
    EditorCoreObservation::Cancel(*editor);
    Require(TestEditor::Text(editor) == "a\x81]b" && *editor->RawNativeBytes() == NativeByteRanges{{1, 3}},
            "switching to read-only discards preedit before locking the document");
    editor->Send(SetReadOnly, 0);
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "ab" && !editor->Send(GetModify) && editor->RawNativeBytes()->empty(),
            "the original Undo still reaches the save point after cancelling preedit");
    EditorCoreObservation::Preedit(*editor);
    EditorCoreObservation::Cancel(*editor);
    EditorCoreObservation::Commit(*editor);
    Require(!editor->Send(CanRedo), "confirmed input discards the old redo branch");
}

void CheckPreeditHistoryCommands(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "draft", 5, 5);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(Undo);
    EditorCoreObservation::Preedit(*editor);
    Require(!editor->Send(CanUndo) && editor->Send(CanRedo) && TestEditor::Text(editor) == "draftzh",
            "history commands reflect committed edits without dismissing the preview");
    editor->Send(Redo);
    Require(TestEditor::Text(editor) == "draft!" && editor->Send(GetUndoTentative) < 0,
            "Redo replaces the preview with the pending committed edit");
    EditorCoreObservation::Preedit(*editor);
    Require(editor->Send(CanUndo) && !editor->Send(CanRedo), "the committed edit is undoable during preedit");
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "draft" && editor->Send(GetUndoTentative) < 0,
            "Undo cancels the preview before undoing the committed edit");
    EditorCoreObservation::Preedit(*editor);
    editor->ToggleChangeHistory();
    Require(editor->Send(GetChangeHistory) && editor->Send(GetUndoTentative) >= 0 &&
                TestEditor::Text(editor) == "draftzh",
            "changing the marker preference keeps the preview visible");
    EditorCoreObservation::Cancel(*editor);
    editor->Send(Redo);
    Require(editor->Send(MarkerGet, 0) && TestEditor::Text(editor) == "draft!",
            "enabling change markers with only Redo pending attaches them to the committed history");
    editor->ToggleChangeHistory();
}

void CheckImeCompletion(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::CharacterSource;
    editor->Send(AutoCSetSeparator, ' ');
    editor->Send(AutoCSetFillUps, 0, reinterpret_cast<intptr_t>(";"));
    TestEditor::ResetStream(editor, "al", 2, 2);
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
    const auto window = static_cast<HWND>(editor->GetHandle());
    SendMessageW(window, WM_CHAR, ';', 0);
    Require(TestEditor::Text(editor) == "alpha;", "direct punctuation still accepts a completion");
    TestEditor::ResetStream(editor, "al", 2, 2);
    editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
    SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
    const bool dismissed = !editor->Send(AutoCActive);
    SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
    Require(dismissed && TestEditor::Text(editor) == "al", "composition takes over without accepting the popup");
    for (const auto source : {TentativeInput, ImeResult}) {
        TestEditor::ResetStream(editor, "al", 2, 2);
        editor->Send(AutoCShow, 2, reinterpret_cast<intptr_t>("alpha alpine"));
        Require(editor->Send(AutoCActive), "completion is open before the input method takes over");
        Require(EditorCoreObservation::Insert(*editor, L";", source), "IME punctuation is accepted");
        if (TestEditor::Text(editor) != "al;")
            std::fprintf(stderr, "composition source=%d text=<%s>\n", static_cast<int>(source),
                         TestEditor::Text(editor).c_str());
        Require(TestEditor::Text(editor) == "al;" && !editor->Send(AutoCActive),
                "IME punctuation cannot accept an unrelated completion candidate");
        if (source == TentativeInput)
            EditorCoreObservation::Cancel(*editor);
        else
            editor->Send(Undo);
        Require(TestEditor::Text(editor) == "al" && !editor->Send(CanUndo), "the original prefix is recoverable");
    }
    editor->Send(AutoCSetFillUps, 0, reinterpret_cast<intptr_t>(""));
}

void CheckImeScalars(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::CharacterSource;
    for (const auto input : {L"ok\xd800", L"\xdc00x", L"\xd800\xd800", L"中\xdfff文"}) {
        for (const auto source : {TentativeInput, ImeResult}) {
            TestEditor::ResetStream(editor, "original", 7, 1);
            const auto revision = editor->DocumentRevision();
            Require(!EditorCoreObservation::Insert(*editor, input, source) && editor->DocumentRevision() == revision &&
                        !editor->Send(CanUndo) && editor->Send(GetUndoTentative) < 0 &&
                        TestEditor::Text(editor) == "original",
                    "an incomplete UTF-16 word cannot replace text or start an IME preview");
            TestEditor::RequireSelection(editor, 7, 1, "a malformed IME result preserves the original selection");
        }
    }
    TestEditor::ResetStream(editor, "abc", 0, 0);
    editor->Send(SetOvertype, 1);
    Require(EditorCoreObservation::Insert(*editor, L"😀中", ImeResult) && TestEditor::Text(editor) == "😀中c",
            "a valid surrogate pair overwrites one character");
    editor->Send(SetOvertype, 0);
    editor->Send(Undo);
    Require(TestEditor::Text(editor) == "abc" && !editor->Send(CanUndo), "one Undo restores a mixed UTF-16 word");
}

void CheckImePhrases(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::CharacterSource;
    for (const auto& [phrase, expected] : {std::pair{L"(中文)", "(中文)"}, {L"a,b", "a,b"}, {L"\"😀\"", "\"😀\""}}) {
        TestEditor::ResetStream(editor, "old", 3, 0);
        Require(EditorCoreObservation::Insert(*editor, phrase, ImeResult), "IME commits the phrase");
        if (TestEditor::Text(editor) != expected)
            std::fprintf(stderr, "IME phrase <%s> became <%s>\n", expected, TestEditor::Text(editor).c_str());
        Require(TestEditor::Text(editor) == expected, "a complete IME phrase keeps its own punctuation and spacing");
        editor->Send(Undo);
        Require(TestEditor::Text(editor) == "old" && !editor->Send(CanUndo), "one Undo restores the entire selection");
        editor->Send(Redo);
        Require(TestEditor::Text(editor) == expected, "Redo restores only the committed phrase");
    }
    TestEditor::ResetStream(editor, "");
    Require(EditorCoreObservation::Insert(*editor, L"(", ImeResult) && TestEditor::Text(editor) == "()",
            "single-character input still uses the configured matching bracket");
}

void CheckImeCarets(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "abc\nxyz", 2, 2);
    editor->Send(AddSelection, 6, 6);
    constexpr std::wstring_view preview = L"a😀中";
    constexpr intptr_t offsets[] = {0, 1, 1, 5, 8};
    bool valid = true;
    for (const int cursor : {0, 1, 2, 3, 4, -1, 5}) {
        EditorCoreObservation::PreviewAt(*editor, preview, cursor);
        const auto offset = offsets[std::clamp(cursor, 0, 4)];
        const auto first = editor->Send(GetSelectionNCaret, 0);
        const auto second = editor->Send(GetSelectionNCaret, 1);
        if (first != 2 + offset || second != 14 + offset) {
            valid = false;
            std::fprintf(stderr, "IME cursor=%d carets=%lld,%lld\n", cursor, static_cast<long long>(first),
                         static_cast<long long>(second));
        }
        EditorCoreObservation::Cancel(*editor);
    }
    Require(valid, "IME caret offsets stay on whole characters within each preview");
}

void CheckPreviewMarkers(EditorControl* editor) {
    using enum Scintilla::Message;
    bool restored = true;
    for (const bool whole : {false, true}) {
        constexpr char original[] = "one\ntwo\nthree\nfour";
        TestEditor::ResetStream(editor, original, whole ? std::ssize(original) - 1 : 12, whole ? 0 : 1);
        std::vector<intptr_t> markers;
        for (int line = 0; line < 4; ++line)
            markers.push_back(editor->Send(MarkerAdd, line, EditorMarker::Bookmark));
        EditorCoreObservation::Preedit(*editor);
        EditorCoreObservation::Cancel(*editor);
        for (int line = 0; line < 4; ++line) {
            const auto actual = editor->Send(MarkerLineFromHandle, markers[line]);
            if (actual != line) {
                std::fprintf(stderr, "IME bookmarks whole=%d line=%d restored=%lld\n", whole, line,
                             static_cast<long long>(actual));
                restored = false;
            }
            editor->Send(MarkerDeleteHandle, markers[line]);
        }
    }
    Require(restored, "cancelling a multi-line preview preserves every bookmark handle on its original line");
    TestEditor::ResetStream(editor, "a\nb\nc", 0, 4);
    const auto marker = editor->Send(MarkerAdd, 2, EditorMarker::Bookmark);
    EditorCoreObservation::Preedit(*editor);
    EditorCoreObservation::Cancel(*editor);
    Require(!(editor->Send(MarkerGet, 0) & EditorMarker::BookmarkMask) &&
                editor->Send(MarkerLineFromHandle, marker) == 2,
            "the first row must not retain a copy of the merged bookmark");
    editor->Send(MarkerDeleteHandle, marker);
    TestEditor::ResetStream(editor, "");
    const auto empty = editor->Send(MarkerAdd, 0, EditorMarker::Bookmark);
    EditorCoreObservation::Preedit(*editor);
    EditorCoreObservation::Cancel(*editor);
    Require(editor->Send(MarkerLineFromHandle, empty) == 0, "cancelling the only text keeps the empty row's bookmark");
    editor->Send(MarkerDeleteHandle, empty);
}

void CheckPreeditSave(EditorControl* editor) {
    using enum Scintilla::Message;
    const TestFiles::TemporaryRoot directory;
    const auto file = directory.Path() / "before.txt";
    const auto copy = directory.Path() / "copy.txt";
    DocumentSession document(*editor);
    TestEditor::ResetStream(editor, "word  ", 4, 0);
    Require(document.SaveFirst(TestFiles::Filename(file)).status == SaveStatus::Saved, "save the original document");
    editor->Send(SetSel, 4, 0);
    EditorCoreObservation::Preedit(*editor);
    document.SaveBackup(true);
    const auto entries =
        std::distance(std::filesystem::directory_iterator(directory.Path()), std::filesystem::directory_iterator{});
    document.SetSaveCleanup({false, true});
    const auto copied = document.SaveCopy(TestFiles::Filename(copy));
    const auto saved = document.Save();
    if (saved.status == SaveStatus::Saved || copied.status == SaveStatus::Saved || entries != 1)
        std::fprintf(stderr, "preedit save entries=%lld disk=<%s> editor=<%s> modified=%d\n",
                     static_cast<long long>(entries), TestFiles::Bytes(file).c_str(), TestEditor::Text(editor).c_str(),
                     !!editor->Send(GetModify));
    Require(entries == 1 && copied.status == SaveStatus::Failed && saved.status == SaveStatus::Failed &&
                !saved.error.empty() && !std::filesystem::exists(copy) && TestFiles::Bytes(file) == "word  " &&
                TestEditor::Text(editor) == "zh  ",
            "preedit must not enter a saved file, backup or cleanup pass");
    EditorCoreObservation::Cancel(*editor);
    Require(!editor->Send(GetModify) && TestEditor::Text(editor) == "word  ",
            "cancellation keeps the original save point");
    EditorCoreObservation::Commit(*editor);
    document.SaveBackup(true);
    bool backedUp = false;
    for (const auto& entry : std::filesystem::directory_iterator(directory.Path())) {
        if (entry.path() != file) backedUp = TestFiles::Bytes(entry.path()) == "中文  ";
    }
    Require(backedUp, "the next periodic backup captures confirmed text before save cleanup");
    Require(document.Save().status == SaveStatus::Saved && TestFiles::Bytes(file) == "中文" &&
                TestEditor::Text(editor) == "中文" && !editor->Send(GetModify),
            "confirmed input and save cleanup are persisted together");
}

void CheckPreeditConversions(EditorControl* editor) {
    using enum Scintilla::Message;
    const EncodingChoice native(FileEncoding::Windows1252, false, true);
    DocumentSession document(*editor);
    const auto original = document.CurrentEncoding();
    TestEditor::ResetStream(editor, "word!", 4, 0);
    EditorCoreObservation::Preedit(*editor);
    Require(!document.SelectEncoding(native) && !document.ConvertToLargeFileMode() &&
                document.CurrentEncoding() == original && !document.IsLargeFileMode() && document.HasTentativeInput() &&
                TestEditor::Text(editor) == "zh!",
            "both conversions leave the pending input untouched");
    EditorCoreObservation::Cancel(*editor);
    Require(TestEditor::Text(editor) == "word!" && !editor->Send(GetModify),
            "cancellation restores the original saved text after a blocked conversion");
    TestEditor::RequireSelection(editor, 4, 0, "conversion preserves the selected source text");
    Require(!document.SelectEncoding(native,
                                     [&](EncodingChangeWarning) {
                                         EditorCoreObservation::Preedit(*editor);
                                         return true;
                                     }) &&
                document.HasTentativeInput() && document.CurrentEncoding() == original,
            "conversion rechecks pending input after a modal confirmation");
    EditorCoreObservation::Cancel(*editor);
    Require(document.SelectEncoding(native) && document.ConvertToLargeFileMode() && TestEditor::Text(editor) == "word!",
            "both conversions work again after cancellation");
}

void CheckPreeditChangeMarkers(EditorControl* editor) {
    using enum Scintilla::Message;
    using enum Scintilla::ChangeHistoryOption;
    const auto previous = editor->Send(GetChangeHistory);
    const auto check = [&](bool reverted) {
        editor->Send(SetChangeHistory, std::to_underlying(Disabled));
        TestEditor::ResetStream(editor, "first\nsecond");
        editor->Send(SetChangeHistory, std::to_underlying(Enabled) | std::to_underlying(Markers));
        editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
        if (reverted) {
            editor->Send(SetSavePoint);
            editor->Send(Undo);
        }
        const auto text = TestEditor::Text(editor);
        const auto first = editor->Send(MarkerGet, 0);
        const auto second = editor->Send(MarkerGet, 1);
        Require(!first && second && !!editor->Send(CanRedo) == reverted, "only the second row has a change marker");
        for (const auto end : {text.find('\n'), text.size(), size_t{0}}) {
            editor->Send(SetSel, 0, end);
            EditorCoreObservation::Preedit(*editor);
            EditorCoreObservation::Cancel(*editor);
            Require(editor->Send(MarkerGet, 0) == first && editor->Send(MarkerGet, 1) == second &&
                        TestEditor::Text(editor) == text && !!editor->Send(CanRedo) == reverted,
                    "cancelling a preview restores the exact change markers on either side of a save point");
        }
        editor->Send(reverted ? Redo : Undo);
        Require(TestEditor::Text(editor) == (reverted ? "first\nsecond!" : "first\nsecond") &&
                    !editor->Send(GetModify) && !editor->Send(MarkerGet, 0),
                "the original history still reaches its saved state after preedit");
    };
    check(false);
    check(true);
    editor->Send(SetChangeHistory, previous);
}

void CheckPreeditLink(EditorControl* editor) {
    using enum Scintilla::Message;
    ApplySyntaxLanguage(*editor, SyntaxLanguage::PlainText);
    constexpr auto link = std::to_underlying(Scintilla::IndicatorNumbers::Link);
    constexpr std::string_view input = "https://host/path,";
    constexpr auto comma = input.size() - 1;
    TestEditor::ResetStream(editor, input.data(), input.size(), input.size());
    EditorCoreObservation::Preedit(*editor);
    editor->Send(Colourise, 0, -1);
    Require(editor->Send(IndicatorValueAt, link, comma), "preview extends the URL beyond the comma");
    EditorCoreObservation::Cancel(*editor);
    editor->Send(Colourise, 0, -1);
    Require(TestEditor::Text(editor) == input && !editor->Send(IndicatorValueAt, link, comma) &&
                editor->Send(IndicatorValueAt, link, comma - 1),
            "cancelling a preview at EOF must restyle the final punctuation");
}

void CheckPreeditDrop(EditorControl* editor) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "draft", 0, 5);
    EditorCoreObservation::Preedit(*editor);
    wxTextDataObject data("offer");
    auto* target = editor->GetDropTarget();
    target->MSWSetDataSource(data.GetInterface());
    const auto action = target->OnData(50, 5, wxDragMove);
    target->MSWSetDataSource(nullptr);
    const auto preview = TestEditor::Text(editor);
    EditorCoreObservation::Cancel(*editor);
    if (action != wxDragNone)
        std::fprintf(stderr, "drop action=%d preview=<%s> after cancellation=<%s>\n", static_cast<int>(action),
                     preview.c_str(), TestEditor::Text(editor).c_str());
    Require(action == wxDragNone && preview == "zh" && TestEditor::Text(editor) == "draft" && !editor->Send(CanUndo),
            "reject moves into temporary text before the sender deletes its copy");
}

void CheckPreeditDiscard() {
    using enum Scintilla::Message;
    class CancelDiscard final : public wxModalDialogHook {
    public:
        CancelDiscard() { Register(); }
        int Enter(wxDialog* dialog) override {
            if (dialog->GetTitle() != "Save changes?") return wxID_NONE;
            ++prompts;
            return wxID_CANCEL;
        }
        int prompts = 0;
    };
    auto* frame = new EditorFrame;
    auto* editor = frame->Editor();
    editor->Send(AddText, 5, reinterpret_cast<intptr_t>("draft"));
    editor->Send(SetSel, 0, 5);
    EditorCoreObservation::PreviewAt(*editor, L" ", 1);
    Require(TestEditor::Text(editor) == " ", "a temporary space hides the unsaved draft");
    CancelDiscard cancel;
    const TestFiles::TemporaryRoot directory;
    const auto other = directory.Path() / "other.txt";
    TestFiles::WriteBytes(other, "other");
    Require(!frame->NewDocument() && frame->Open(TestFiles::Filename(other)).status == OpenStatus::Cancelled &&
                !frame->Close() && cancel.prompts == 3,
            "New, Open and Close must ask before discarding a draft hidden by temporary whitespace");
    EditorCoreObservation::Cancel(*editor);
    Require(TestEditor::Text(editor) == "draft" && frame->DocumentIsModified() && editor->Send(CanUndo),
            "cancelling the preview after the prompts restores the unsaved draft and history");
    frame->Destroy();
}

void CheckGeometry(EditorControl* editor) {
    using Scintilla::Message;
    const auto position = editor->Send(Message::GetCurrentPos);
    const auto x = editor->Send(Message::PointXFromPosition, 0, position);
    const auto y = editor->Send(Message::PointYFromPosition, 0, position);
    const auto height = editor->Send(Message::TextHeight, 0);
    const auto window = static_cast<HWND>(editor->GetHandle());
    const auto context = ImmGetContext(window);
    Require(context != nullptr, "the focused editor must have an IMM context");
    COMPOSITIONFORM composition{};
    CANDIDATEFORM candidate{};
    LOGFONTW font{};
    const bool read = ImmGetCompositionWindow(context, &composition) && ImmGetCandidateWindow(context, 0, &candidate) &&
                      ImmGetCompositionFontW(context, &font);
    ImmReleaseContext(window, context);
    std::printf("IME caret=%lld:%lld composition=%ld:%ld candidate=%ld:%ld height=%lld\n", static_cast<long long>(x),
                static_cast<long long>(y), composition.ptCurrentPos.x, composition.ptCurrentPos.y,
                candidate.ptCurrentPos.x, candidate.ptCurrentPos.y, static_cast<long long>(height));
    Require(read, "IMM must expose composition, candidate and font geometry");
    Require(composition.dwStyle == CFS_POINT && composition.ptCurrentPos.x == x && composition.ptCurrentPos.y == y,
            "composition must start at the core caret position");
    Require(candidate.dwStyle == CFS_EXCLUDE && candidate.ptCurrentPos.x == x &&
                candidate.ptCurrentPos.y == y + height && candidate.rcArea.left == x && candidate.rcArea.top == y &&
                candidate.rcArea.right == x + 1 && candidate.rcArea.bottom == y + height,
            "candidate must exclude the caret line");
    Require(font.lfHeight < 0 && font.lfFaceName[0] != 0, "composition must use an explicit editor font");
    const auto style = editor->Send(Message::GetStyleIndexAt, position);
    const auto size = editor->Send(Message::StyleGetSizeFractional, style);
    const auto zoom = editor->Send(Message::GetZoom);
    const int expectedHeight = -MulDiv(static_cast<int>(size * zoom / 100), editor->GetDPI().y, 72 * 100);
    std::printf("IME font height=%ld expected=%d line=%lld dpi=%d\n", font.lfHeight, expectedHeight,
                static_cast<long long>(height), editor->GetDPI().y);
    Require(font.lfHeight == expectedHeight, "composition font must match editor point size rather than line height");
}

class ImeApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "Windows IME geometry check", wxDefaultPosition, wxSize(640, 320));
        auto* editor = new EditorControl(frame);
        auto* otherFocus = new wxButton(frame, wxID_ANY, "Focus target");
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(editor, 1, wxEXPAND);
        layout->Add(otherFocus, 0);
        frame->SetSizer(layout);
        frame->Show();
        editor->SetFocus();
        if (argc == 2 && wxString(argv[1]) == "--manual") {
            // A human-only fixture, kept out of the application. Positioning
            // uses the real control's public API without navigation-key mappings.
            std::string blankLines;
            for (int line = 1; line < 100; ++line)
                blankLines += "\r\n";
            editor->Send(Scintilla::Message::SetText, 0, reinterpret_cast<intptr_t>(blankLines.c_str()));
            editor->Send(Scintilla::Message::EmptyUndoBuffer);
            editor->Send(Scintilla::Message::SetSavePoint);
            editor->Send(Scintilla::Message::GotoPos, 0);
            auto* positions = new wxBoxSizer(wxHORIZONTAL);
            const auto addPosition = [frame, editor, positions](const char* label, int line) {
                auto* button = new wxButton(frame, wxID_ANY, label);
                positions->Add(button, 0);
                button->Bind(wxEVT_BUTTON, [editor, line](wxCommandEvent&) {
                    const auto position = editor->Send(Scintilla::Message::PositionFromLine, line);
                    editor->Send(Scintilla::Message::GotoPos, position);
                    editor->Send(Scintilla::Message::ScrollCaret);
                    editor->SetFocus();
                });
            };
            addPosition("First line", 0);
            addPosition("Second line", 1);
            addPosition("Scrolled last line", 99);
            layout->Insert(1, positions, 0, wxEXPAND);
            frame->Layout();
            frame->SetTitle("Microsoft Pinyin manual check - 100 blank lines");
            result_ = 0;
            return true;
        }
        CallAfter([this, frame, editor, otherFocus] {
            try {
                using Scintilla::Message;
                wxYield();
                Require(editor->HasFocus(), "the editor must receive native focus");
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("first line\r\nsecond line"));
                editor->Send(Message::GotoPos, 5);
                editor->Update();
                CheckGeometry(editor);
                std::puts("PASS: first-line native IME composition/candidate position and font");
                editor->Send(Message::GotoPos, 16);
                Require(editor->Send(Message::PointYFromPosition, 0, 16) > 0,
                        "the second-line sample must exercise a different vertical point");
                editor->Update();
                CheckGeometry(editor);
                std::puts("PASS: second-line native IME position");
                std::string lines;
                for (int line = 0; line < 80; ++line)
                    lines += "scroll sample\r\n";
                editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>(lines.c_str()));
                const auto position = editor->Send(Message::PositionFromLine, 40) + 6;
                editor->Send(Message::GotoPos, position);
                editor->Send(Message::SetFirstVisibleLine, 38);
                Require(editor->Send(Message::GetFirstVisibleLine) == 38, "the scroll sample must move the viewport");
                editor->Update();
                CheckGeometry(editor);
                std::puts("PASS: scrolled native IME position");
                otherFocus->SetFocus();
                wxYield();
                Require(otherFocus->HasFocus(), "focus must leave the editor");
                editor->Send(Message::GotoPos, position + 3);
                editor->SetFocus();
                wxYield();
                Require(editor->HasFocus(), "the editor must regain native focus");
                CheckGeometry(editor);
                std::puts("PASS: native IME position after refocus");
                editor->Send(Message::GotoPos, position + 5);
                SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_IME_STARTCOMPOSITION, 0, 0);
                CheckGeometry(editor);
                SendMessageW(static_cast<HWND>(editor->GetHandle()), WM_IME_ENDCOMPOSITION, 0, 0);
                std::puts("PASS: native composition start refreshes a pending caret move");
                CheckVirtualInput(editor);
                CheckRejectedInput(editor);
                CheckPreeditHistory(editor);
                CheckPreeditHistoryCommands(editor);
                CheckImeCompletion(editor);
                CheckImeCarets(editor);
                CheckImeScalars(editor);
                CheckImePhrases(editor);
                CheckPreeditSave(editor);
                CheckPreviewMarkers(editor);
                CheckPreeditDrop(editor);
                CheckPreeditLink(editor);
                CheckPreeditChangeMarkers(editor);
                CheckPreeditConversions(editor);
                CheckPreeditDiscard();
                result_ = 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
                result_ = 1;
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnExit() override { return result_; }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ImeApp);
