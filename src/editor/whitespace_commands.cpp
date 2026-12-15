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

bool EditorControl::WhitespaceEdit::NormalizeParagraphBreak(intptr_t start, intptr_t end,
                                                            std::string_view replacement) {
    using enum Scintilla::EndOfLine;
    auto& core = *editor_.core_;
    auto& doc = *core.pdoc;
    const auto mode = replacement.starts_with("\r\n") ? CrLf : replacement.front() == '\r' ? Cr : Lf;
    const bool keepBlank = replacement.size() > (mode == CrLf ? 2u : 1u);
    const auto first = doc.SciLineFromPosition(start);
    const auto last = doc.SciLineFromPosition(end) - 1;
    // Keep the separator immediately before the next paragraph. Removing
    // that line start would merge its markers into the preceding paragraph.
    const auto from = keepBlank ? doc.LineStart(first + 1) : start;
    const auto to = doc.LineEnd(last);
    if (from < to) {
        if (from && doc.CharAt(from - 1) == '\r' && doc.CharAt(to) == '\n' && !core.ConvertLineEnding(last, CrLf))
            return false;
        if (!doc.DeleteChars(from, to - from)) return false;
    }
    if (!keepBlank) return core.ConvertLineEnding(first, mode);
    // Convert the neighbour which could absorb a new CR or LF first.
    return core.ConvertLineEnding(first + (mode == Cr), mode) && core.ConvertLineEnding(first + (mode != Cr), mode);
}

void EditorControl::WhitespaceEdit::ApplyChanges() {
    using enum Scintilla::Message;
    const auto end = start_ + static_cast<intptr_t>(bytes_.size());
    if (IsProtectedEdit(editor_, start_, end)) return;
    if (changes_.empty()) {
        // Join Paragraphs deliberately records an identical replacement.
        // Rewrite the paragraph bodies without deleting the breaks between them.
        for (size_t begin = 0; (begin = bytes_.find_first_not_of("\r\n", begin)) != bytes_.npos;) {
            const auto limit = std::min(bytes_.find_first_of("\r\n", begin), bytes_.size());
            changes_.push_back({begin, limit, begin, limit});
            begin = limit;
        }
    }
    const bool backwards = editor_.Send(GetAnchor) > editor_.Send(GetCurrentPos);
    const auto resultEnd = start_ + static_cast<intptr_t>(output_.size());
    constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
    editor_.Send(SetStatus, ok);
    {
        // Batch the notifications as well as Undo. Work backwards so the
        // original offsets remain valid after the first buffer edit.
        editor_.Send(BeginUndoAction, 0, 1);
        wxON_BLOCK_EXIT0([this] { editor_.Send(EndUndoAction, 0, 1); });
        for (auto it = changes_.rbegin(); it != changes_.rend(); ++it) {
            const auto text = std::string_view(output_).substr(it->outputBegin, it->outputEnd - it->outputBegin);
            if (it->paragraph) {
                bool converted = false;
                if (!editor_.core_->RunNativeOperation(
                        [&] { converted = NormalizeParagraphBreak(start_ + it->begin, start_ + it->end, text); }) ||
                    !converted)
                    return;
                continue;
            }
            NativeByteRanges raw;
            NativeByteRuns::CopyRanges(raw, ranges_, it->outputBegin, it->outputEnd, 0);
            editor_.Send(SetTargetRange, start_ + it->begin, start_ + it->end);
            if (raw.empty())
                editor_.Send(ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
            else
                editor_.ReplaceTargetWithNativeBytes(text, std::move(raw));
            if (editor_.Send(GetStatus) != ok) return;
        }
        // Match the target and Redo caret of a single ReplaceTarget.
        editor_.Send(SetTargetRange, start_, resultEnd);
        SetSelectionAfterEdit(editor_, start_, start_);
    }
    SetSelectionAfterEdit(editor_, backwards ? resultEnd : start_, backwards ? start_ : resultEnd);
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
