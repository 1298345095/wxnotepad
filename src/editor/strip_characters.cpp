#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

bool EditorControl::StripFirstCharacter() {
    using Scintilla::Message;
    // Notepad4 89b8b36 Edit.cpp::EditStripFirstCharacter.
    if (IsRectangularSelection(*this)) return false;
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    auto firstLine = Send(Message::LineFromPosition, start);
    auto lastLine = Send(Message::LineFromPosition, end);
    if (firstLine != lastLine) {
        if (start > Send(Message::PositionFromLine, firstLine)) ++firstLine;
        if (end <= Send(Message::PositionFromLine, lastLine)) --lastLine;
    }
    const TargetEditGroup group(*this);
    const auto revision = DocumentRevision();
    const auto lines = Send(Message::GetLineCount);
    // Removing a lone character between CR and LF renumbers all later lines.
    for (auto line = lastLine; line >= firstLine; --line) {
        const auto position = Send(Message::PositionFromLine, line);
        if (Send(Message::GetLineEndPosition, line) <= position) continue;
        const auto after = Send(Message::PositionAfter, position);
        if (core_->RangeContainsProtected(position, after)) continue;
        if (!DeleteTextRange(*this, position, after)) break;
    }
    RepairLineEditSelections(*this, revision, Send(Message::GetLineCount) < lines);
    return true;
}

bool EditorControl::StripLastCharacter() {
    using Scintilla::Message;
    // Notepad4 89b8b36 Edit.cpp::EditStripLastCharacter.
    if (IsRectangularSelection(*this)) return false;
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    auto firstLine = Send(Message::LineFromPosition, start);
    auto lastLine = Send(Message::LineFromPosition, end);
    if (firstLine != lastLine) {
        if (start >= Send(Message::GetLineEndPosition, firstLine)) ++firstLine;
        if (end < Send(Message::GetLineEndPosition, lastLine)) --lastLine;
    }
    const TargetEditGroup group(*this);
    const auto revision = DocumentRevision();
    const auto lines = Send(Message::GetLineCount);
    // As above, keep unvisited line numbers stable when CR and LF join.
    for (auto line = lastLine; line >= firstLine; --line) {
        const auto lineStart = Send(Message::PositionFromLine, line);
        const auto lineEnd = Send(Message::GetLineEndPosition, line);
        if (lineEnd > lineStart) {
            const auto position = Send(Message::PositionBefore, lineEnd);
            if (core_->RangeContainsProtected(position, lineEnd)) continue;
            if (!DeleteTextRange(*this, position, lineEnd)) break;
        }
    }
    RepairLineEditSelections(*this, revision, Send(Message::GetLineCount) < lines);
    return true;
}
