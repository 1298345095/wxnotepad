#include "editor/target_edit.h"
#include "editor/native_byte_runs.h"

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

bool EditorControl::StripFirstCharacter() {
    using Scintilla::Message;
    // Notepad4 89b8b36 Edit.cpp::EditStripFirstCharacter.
    if (Send(Message::SelectionIsRectangle)) return false;
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    auto firstLine = Send(Message::LineFromPosition, start);
    auto lastLine = Send(Message::LineFromPosition, end);
    if (firstLine != lastLine) {
        if (start > Send(Message::PositionFromLine, firstLine)) ++firstLine;
        if (end <= Send(Message::PositionFromLine, lastLine)) --lastLine;
    }
    const TargetEditGroup group(*this);
    const auto lines = Send(Message::GetLineCount);
    // Removing a lone character between CR and LF renumbers all later lines.
    for (auto line = lastLine; line >= firstLine; --line) {
        const auto position = Send(Message::PositionFromLine, line);
        if (Send(Message::GetLineEndPosition, line) <= position) continue;
        // Adjacent native pairs can accidentally form a valid UTF-8 scalar.
        const bool native =
            nativeBufferCodePage_ && NativeByteRuns::Intersects(*RawNativeBytes(), position, position + 1);
        const auto after =
            native ? position + (IsNativeTrailByte(position + 1) ? 2 : 1) : Send(Message::PositionAfter, position);
        if (!DeleteTextRange(*this, position, after)) break;
    }
    RepairJoinedLineEndings(*this, lines);
    return true;
}

bool EditorControl::StripLastCharacter() {
    using Scintilla::Message;
    // Notepad4 89b8b36 Edit.cpp::EditStripLastCharacter.
    if (Send(Message::SelectionIsRectangle)) return false;
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    auto firstLine = Send(Message::LineFromPosition, start);
    auto lastLine = Send(Message::LineFromPosition, end);
    if (firstLine != lastLine) {
        if (start >= Send(Message::GetLineEndPosition, firstLine)) ++firstLine;
        if (end < Send(Message::GetLineEndPosition, lastLine)) --lastLine;
    }
    const TargetEditGroup group(*this);
    const auto lines = Send(Message::GetLineCount);
    // As above, keep unvisited line numbers stable when CR and LF join.
    for (auto line = lastLine; line >= firstLine; --line) {
        const auto lineStart = Send(Message::PositionFromLine, line);
        const auto lineEnd = Send(Message::GetLineEndPosition, line);
        if (lineEnd > lineStart) {
            const bool native =
                nativeBufferCodePage_ && NativeByteRuns::Intersects(*RawNativeBytes(), lineEnd - 1, lineEnd);
            const auto position =
                native ? lineEnd - (IsNativeTrailByte(lineEnd - 1) ? 2 : 1) : Send(Message::PositionBefore, lineEnd);
            if (!DeleteTextRange(*this, position, lineEnd)) break;
        }
    }
    RepairJoinedLineEndings(*this, lines);
    return true;
}
