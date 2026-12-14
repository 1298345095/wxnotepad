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
intptr_t TrailingBlanksStart(EditorControl& editor, intptr_t start, intptr_t end) {
    using enum Scintilla::Message;
    auto position = end;
    while (position > start) {
        const auto ch = editor.Send(GetCharAt, position - 1);
        if (ch != ' ' && ch != '\t') break;
        --position;
    }
    return position;
}
} // namespace

void EditorControl::Core::StripSelectedBlanks(bool leading) {
    using enum Scintilla::Message;
    auto& editor = window_;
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
        if (RangeContainsProtected(find.chrgText.cpMin, find.chrgText.cpMax)) {
            find.chrg.cpMin = find.chrgText.cpMax;
            continue;
        }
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
            RepairJoinedCharacters(editor, lines);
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
        RepairJoinedCharacters(editor, lines);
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

void EditorControl::Core::StripBlanks(bool leading, bool wholeDocument) {
    using enum Scintilla::Message;
    auto& editor = window_;
    // Notepad4 89b8b36 EditStripLeadingBlanks / EditStripTrailingBlanks.
    if (!wholeDocument && !editor.Send(SelectionIsRectangle)) {
        if (!editor.Send(GetSelectionEmpty)) {
            StripSelectedBlanks(leading);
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
        const auto lineStart = editor.Send(PositionFromLine, line);
        const auto end = editor.Send(leading ? GetLineIndentPosition : GetLineEndPosition, line);
        const auto start = leading ? lineStart : TrailingBlanksStart(editor, lineStart, end);
        if (!RangeContainsProtected(start, end) && !DeleteTextRange(editor, start, end)) break;
    }
    RepairLineEditSelections(editor, revision, editor.Send(GetLineCount) < lines);
    if (sel.IsRectangular() && editor.DocumentRevision() != revision) {
        // Trimming can move just the outer rows. Redo must not project
        // their new columns onto an unchanged selection in the middle.
        RunNativeOperation([this] { SyncColumnRanges(sel.selType); });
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
        if (!Send(Message::GetSelectionEmpty)) return true;
        selectionStart = 0;
        selectionEnd = Send(Message::GetLength);
    }
    auto firstLine = Send(Message::LineFromPosition, selectionStart);
    auto lastLine = Send(Message::LineFromPosition, selectionEnd);
    if (selectionStart > Send(Message::PositionFromLine, firstLine)) ++firstLine;
    if (lastLine != Send(Message::GetLineCount) - 1 && IsExclusiveLineStart(*this, selectionEnd, lastLine)) --lastLine;

    const auto lines = Send(Message::GetLineCount);
    const auto revision = DocumentRevision();
    Send(Message::BeginUndoAction);
    for (auto line = firstLine; line <= lastLine;) {
        intptr_t blanks = 0;
        while (line + blanks <= lastLine &&
               Send(Message::GetLineIndentPosition, line + blanks) == Send(Message::GetLineEndPosition, line + blanks))
            ++blanks;
        if (blanks == 0 || (blanks == 1 && merge)) {
            line += blanks + 1;
        } else {
            const auto deleted = merge ? blanks - 1 : blanks;
            const auto start = Send(Message::PositionFromLine, line);
            auto end = Send(Message::PositionFromLine, line + deleted);
            if (merge || wholeLines) end = LineDeletionEnd(*this, start, end);
            if (core_->RangeContainsProtected(start, end)) {
                line += blanks;
                continue;
            }
            if (!DeleteTextRange(*this, start, end)) break;
            if (merge) ++line;
            lastLine -= deleted;
        }
    }
    RepairLineEditSelections(*this, revision, Send(Message::GetLineCount) < lines);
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
        if (IsWholeLineSelection(*this) || !Send(Message::GetSelectionEmpty)) return true;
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
