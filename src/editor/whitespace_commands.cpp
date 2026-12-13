#include "editor/editor_core.h"
#include "editor/character_boundary.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/whitespace_edit.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <string_view>
#include <utility>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
bool StripTrailingLineBlanks(EditorControl& editor, intptr_t line, intptr_t start) {
    using enum Scintilla::Message;
    const auto end = editor.Send(GetLineEndPosition, line);
    auto position = end;
    while (position >= start) {
        const auto ch = editor.Send(GetCharAt, --position);
        if (ch != ' ' && ch != '\t') break;
    }
    return DeleteTextRange(editor, position + 1, end);
}
void StripSelectedBlanks(EditorControl& editor, bool leading) {
    using enum Scintilla::Message;
    // EditReplaceAllInSelection searches through EOF with real line anchors,
    // accepting only complete matches inside the live selection endpoint.
    const std::string_view pattern = leading ? "^[ \t]+" : "[ \t]+$";
    Scintilla::TextToFindFull find{{editor.Send(GetSelectionStart), editor.Send(GetLength)},
                                   pattern.data(),
                                   static_cast<Scintilla::Position>(pattern.size()),
                                   {0, 0}};
    const auto lines = editor.Send(GetLineCount);
    bool editing = false;
    while (editor.Send(FindTextFull, static_cast<uintptr_t>(std::to_underlying(Scintilla::FindOption::RegExp)),
                       reinterpret_cast<intptr_t>(&find)) >= 0 &&
           find.chrgText.cpMax <= editor.Send(GetSelectionEnd)) {
        if (!editing) {
            editor.Send(BeginUndoAction);
            editing = true;
        }
        editor.Send(SetTargetStart, find.chrgText.cpMin);
        editor.Send(SetTargetEnd, find.chrgText.cpMax);
        const auto revision = editor.DocumentRevision();
        editor.Send(ReplaceTarget, 0, reinterpret_cast<intptr_t>(""));
        // Both a rejected edit and a successful deletion return zero.
        if (editor.DocumentRevision() == revision) {
            RepairJoinedLineEndings(editor, lines);
            editor.Send(EndUndoAction);
            return;
        }
        find.chrg.cpMin = find.chrgText.cpMin;
        find.chrg.cpMax += find.chrg.cpMin - find.chrgText.cpMax;
        if (leading && find.chrg.cpMin != find.chrg.cpMax) {
            if (const auto line = editor.Send(LineFromPosition, find.chrg.cpMin);
                editor.Send(PositionFromLine, line) == find.chrg.cpMin)
                find.chrg.cpMin = editor.Send(PositionFromLine, line + 1);
        }
        if (find.chrg.cpMin == find.chrg.cpMax) break;
    }
    if (editing) {
        RepairJoinedLineEndings(editor, lines);
        editor.Send(EndUndoAction);
        // The old deletion target may now be between the joined CR and LF.
        const auto end = SnapToCharacterBoundary(editor, editor.Send(GetTargetEnd), BoundaryDirection::Backward);
        if (editor.Send(GetSelectionEnd) < end) {
            const auto anchor = editor.Send(GetAnchor);
            const auto caret = editor.Send(GetCurrentPos);
            editor.Send(SetSel, anchor > caret ? end : anchor, anchor > caret ? caret : end);
        }
    }
}

} // namespace

void EditorControl::Core::StripBlanks(bool leading, bool wholeDocument) {
    using enum Scintilla::Message;
    auto& editor = window_;
    // Notepad4 89b8b36 EditStripLeadingBlanks / EditStripTrailingBlanks.
    if (!wholeDocument && !editor.Send(SelectionIsRectangle)) {
        if (!editor.Send(GetSelectionEmpty)) {
            StripSelectedBlanks(editor, leading);
            return;
        }
        if (IsWholeLineSelection(editor)) return;
    }
    const auto revision = editor.DocumentRevision();
    editor.Send(BeginUndoAction);
    // Keep the save cleanup order. Clearing a whitespace-only line can join
    // CR and LF, shifting every remaining line up by one.
    const auto lines = editor.Send(GetLineCount);
    for (auto remaining = lines; remaining > 0; --remaining) {
        const auto line = editor.Send(GetLineCount) - remaining;
        const auto start = editor.Send(PositionFromLine, line);
        if (leading) {
            const auto end = editor.Send(GetLineIndentPosition, line);
            if (!DeleteTextRange(editor, start, end)) break;
        } else if (!StripTrailingLineBlanks(editor, line, start)) {
            break;
        }
    }
    RepairJoinedLineEndings(editor, lines);
    if (sel.selType == Scintilla::Internal::Selection::SelTypes::thin && editor.DocumentRevision() != revision) {
        // Deletions move the individual carets but not the saved Thin corners.
        // Different indents may leave carets that no single column can represent.
        RunNativeOperation([&] {
            auto actual = sel;
            ThinRectangularRange();
            bool matches = sel.Count() == actual.Count();
            for (size_t i = 0; matches && i < sel.Count(); ++i)
                matches = sel.Range(i) == actual.Range(i);
            if (!matches) {
                sel = std::move(actual);
                sel.selType = Scintilla::Internal::Selection::SelTypes::stream;
                sel.SetMoveExtends(false);
            }
            ContainerNeedsUpdate(Scintilla::Update::Selection);
        });
    }
    editor.Send(EndUndoAction);
}

bool EditorControl::RemoveBlankLines(bool merge) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditRemoveBlankLines.
    if (IsRectangularSelection(*this)) return false;

    auto selectionStart = Send(Message::GetSelectionStart);
    auto selectionEnd = Send(Message::GetSelectionEnd);
    const bool wholeLines = IsWholeLineSelection(*this);
    if (selectionStart == selectionEnd && !wholeLines) {
        selectionStart = 0;
        selectionEnd = Send(Message::GetLength);
    }
    auto firstLine = Send(Message::LineFromPosition, selectionStart);
    auto lastLine = Send(Message::LineFromPosition, selectionEnd);
    if (selectionStart > Send(Message::PositionFromLine, firstLine)) ++firstLine;
    if (lastLine != Send(Message::GetLineCount) - 1 && IsExclusiveLineStart(*this, selectionEnd, lastLine)) --lastLine;

    const auto lines = Send(Message::GetLineCount);
    Send(Message::BeginUndoAction);
    for (auto line = firstLine; line <= lastLine;) {
        intptr_t blanks = 0;
        while (line + blanks <= lastLine &&
               Send(Message::GetLineIndentPosition, line + blanks) == Send(Message::GetLineEndPosition, line + blanks))
            ++blanks;
        if (blanks == 0 || (blanks == 1 && merge)) {
            line += blanks + 1;
        } else {
            if (merge) --blanks;
            const auto start = Send(Message::PositionFromLine, line);
            auto end = Send(Message::PositionFromLine, line + blanks);
            if (merge || wholeLines) end = LineDeletionEnd(*this, start, end);
            if (!DeleteTextRange(*this, start, end)) break;
            if (merge) ++line;
            lastLine -= blanks;
        }
    }
    RepairJoinedLineEndings(*this, lines);
    Send(Message::EndUndoAction);
    return true;
}

// Adapted from Notepad4 89b8b36 Edit.cpp::EditCompressSpaces and EditReplaceRange.
bool EditorControl::CompressWhitespace() {
    using Scintilla::Message;
    if (IsRectangularSelection(*this)) return false;

    auto start = Send(Message::GetSelectionStart);
    auto end = Send(Message::GetSelectionEnd);
    const auto length = Send(Message::GetLength);
    char previous = '\n';
    char next = '\n';
    if (start == end) {
        if (IsWholeLineSelection(*this)) return true;
        start = 0;
        end = length;
    } else {
        if (start != 0) previous = static_cast<char>(Send(Message::GetCharAt, start - 1));
        if (end < length) next = static_cast<char>(Send(Message::GetCharAt, end));
    }

    if (start == end) return true;
    WhitespaceEdit edit(*this, start, end);
    const auto text = edit.Bytes();
    for (size_t index = 0; (index = text.find_first_of(" \t", index)) != text.npos;) {
        const auto first = index;
        index = text.find_first_not_of(" \t", first);
        if (index == text.npos) index = text.size();
        const char before = first ? text[first - 1] : previous;
        const char after = index < text.size() ? text[index] : next;
        const bool lineEdge = before == '\r' || before == '\n' || after == '\r' || after == '\n';
        edit.Replace(first, index, lineEdge ? "" : " ");
    }
    edit.Apply();
    return true;
}

void EditorControl::StripLeadingBlanks() {
    core_->StripBlanks(true);
}

void EditorControl::StripTrailingBlanks(bool wholeDocument) {
    core_->StripBlanks(false, wholeDocument);
}
