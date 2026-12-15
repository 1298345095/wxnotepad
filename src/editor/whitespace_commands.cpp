#include "editor/editor_core.h"
#include "editor/character_boundary.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/whitespace_edit.h"
#include <ScintillaTypes.h>
#include <algorithm>
#include <string_view>
#include <utility>
#include <wx/scopeguard.h>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
intptr_t TrailingBlanksStart(const Scintilla::Internal::Document& document, intptr_t start, intptr_t end) {
    auto position = end;
    while (position > start) {
        const auto ch = document.CharAt(position - 1);
        if (ch != ' ' && ch != '\t') break;
        --position;
    }
    return position;
}
} // namespace

bool EditorControl::Core::NormalizeParagraphBreak(intptr_t start, intptr_t end, std::string_view replacement) {
    using enum Scintilla::EndOfLine;
    auto& doc = *pdoc;
    if (replacement.empty()) {
        // At EOF the first blank row survives. Otherwise these are whole
        // rows before an unselected suffix. Undo must insert them ahead
        // of that suffix so its markers follow it back down.
        if (end == doc.LengthNoExcept()) return DeleteFollowingRows(start, end);
        return doc.DeleteChars(start, LineDeletionEnd(window_, start, end) - start);
    }
    if (replacement.front() != '\r' && replacement.front() != '\n') {
        // Undo must restore the break after the joining space, before
        // removing that space, so the first row keeps its markers.
        wxON_BLOCK_EXIT_OBJ0(nativeBytes_, NativeByteHistory::FinishInsertion);
        return InsertBeforeRemoving(start, end, replacement, ReplacementRange::Target) != 0;
    }
    const auto mode = replacement.starts_with("\r\n") ? CrLf : replacement.front() == '\r' ? Cr : Lf;
    const bool keepBlank = replacement.size() > (mode == CrLf ? 2u : 1u);
    const auto first = doc.SciLineFromPosition(start);
    const auto last = doc.SciLineFromPosition(end) - 1;
    // Keep the separator immediately before the next paragraph. Removing
    // that line start would merge its markers into the preceding paragraph.
    const auto from = keepBlank ? doc.LineStart(first + 1) : start;
    const auto to = doc.LineEnd(last);
    if (from < to) {
        if (from && doc.CharAt(from - 1) == '\r' && doc.CharAt(to) == '\n' && !ConvertLineEnding(last, CrLf))
            return false;
        if (!DeleteFollowingRows(from, to)) return false;
    }
    if (!keepBlank) return ConvertLineEnding(first, mode);
    // Convert the neighbour which could absorb a new CR or LF first.
    return ConvertLineEnding(first + (mode == Cr), mode) && ConvertLineEnding(first + (mode != Cr), mode);
}

void EditorControl::WhitespaceEdit::ApplyChanges() {
    if (IsProtectedEdit(editor_, start_, start_ + static_cast<intptr_t>(bytes_.size()))) return;
    editor_.core_->ApplyLineChanges(start_, output_, ranges_, changes_);
}

void EditorControl::Core::StripSelectedBlanks(bool leading) {
    using enum Scintilla::Message;
    auto& editor = window_;
    // Preserve the original line anchors without overwriting regex captures
    // or scanning the document beyond the selected lines.
    const auto first = editor.Send(GetSelectionStart);
    const auto lines = pdoc->LinesTotal();
    const auto initialRevision = editor.DocumentRevision();
    bool editing = false;
    for (auto line = pdoc->SciLineFromPosition(first); line < pdoc->LinesTotal(); ++line) {
        const auto lineStart = pdoc->LineStart(line);
        const auto limit = editor.Send(GetSelectionEnd);
        if (lineStart >= limit) break;
        if (leading && lineStart < first) continue;
        const auto end = leading ? pdoc->GetLineIndentPosition(line) : pdoc->LineEnd(line);
        if (end > limit) break;
        const auto start = leading ? lineStart : TrailingBlanksStart(*pdoc, std::max(first, lineStart), end);
        if (start >= end || RangeContainsProtected(start, end)) continue;
        if (!editing) {
            editor.Send(BeginUndoAction);
            editing = true;
        }
        editor.Send(SetTargetStart, start);
        editor.Send(SetTargetEnd, end);
        const auto revision = editor.DocumentRevision();
        editor.Send(ReplaceTarget, 0, reinterpret_cast<intptr_t>(""));
        // Both a rejected edit and a successful deletion return zero.
        if (editor.DocumentRevision() == revision) {
            RepairLineEditSelections(initialRevision, pdoc->LinesTotal() < lines);
            editor.Send(EndUndoAction);
            return;
        }
        // Removing the blanks between CR and LF can join two lines.
        line = pdoc->SciLineFromPosition(start);
    }
    if (editing) {
        RepairLineEditSelections(initialRevision, pdoc->LinesTotal() < lines);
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
        const auto start = leading ? lineStart : TrailingBlanksStart(*pdoc, lineStart, end);
        if (!RangeContainsProtected(start, end) && !DeleteTextRange(editor, start, end)) break;
    }
    const bool joined = editor.Send(GetLineCount) < lines;
    RepairLineEditSelections(revision, joined);
    if (sel.IsRectangular() && editor.DocumentRevision() != revision) {
        SyncEditedColumn();
        // The first repair only sees the corners. A removed interior row
        // can leave a separate caret between CR and LF after conversion.
        if (joined && !sel.IsRectangular()) RepairJoinedCharacters(editor);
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
    const bool reversed = wholeLines && Send(Message::GetCurrentPos) < Send(Message::GetAnchor);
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
            const auto end = LineDeletionEnd(*this, start, Send(Message::PositionFromLine, line + deleted));
            if (core_->RangeContainsProtected(start, end)) {
                line += blanks;
                continue;
            }
            if (!DeleteTextRange(*this, start, end)) break;
            if (merge) ++line;
            lastLine -= deleted;
        }
    }
    if (wholeLines && DocumentRevision() != revision) {
        // Deleting a trailing run moves its endpoint to the first unselected
        // row. Line mode includes that row even at column zero. Rebuild the
        // main range from the surviving rows, preserving any other ranges.
        const auto first = Send(Message::PositionFromLine, firstLine);
        const auto main = Send(Message::GetMainSelection);
        if (lastLine < firstLine) {
            Send(Message::ChangeSelectionMode, std::to_underlying(Scintilla::SelectionMode::Stream));
            Send(Message::SetMoveExtendsSelection, 0);
        }
        const auto last = lastLine < firstLine ? first : Send(Message::GetLineEndPosition, lastLine);
        Send(Message::SetSelectionNAnchor, main, reversed ? last : first);
        Send(Message::SetSelectionNCaret, main, reversed ? first : last);
    }
    core_->RepairLineEditSelections(revision, Send(Message::GetLineCount) < lines);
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
