#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include <algorithm>
#include <cstring>
#include <optional>
#include <string>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
enum class CommentAction { None, Add, Delete };

bool MatchesComment(const char* bytes, const char* prefix, intptr_t length) {
    // Original _strnicmp comparison; every supported comment marker is ASCII.
    for (intptr_t index = 0; index < length; ++index) {
        const auto lower = [](unsigned char ch) { return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch; };
        if (lower(static_cast<unsigned char>(bytes[index])) != lower(static_cast<unsigned char>(prefix[index])))
            return false;
    }
    return true;
}

void AddLineComment(EditorControl& editor, intptr_t line, intptr_t end, std::optional<intptr_t> column,
                    const char* prefix, const std::string& padded) {
    using enum Scintilla::Message;
    // With no nonblank line to align to, append at each line's own indent.
    const auto position = column ? editor.Send(FindColumn, line, *column) : end;
    if (position < end || !column) {
        const char* comment = position == end ? prefix : padded.c_str();
        editor.Send(InsertText, position, reinterpret_cast<intptr_t>(comment));
        return;
    }
    const auto current = editor.Send(GetColumn, position, line);
    intptr_t tabs = 0;
    auto spaces = *column - current;
    if (editor.Send(GetUseTabs)) {
        const auto tabWidth = editor.Send(GetTabWidth);
        // Existing spaces can put the first tab partway to the next stop.
        tabs = *column / tabWidth - current / tabWidth;
        if (tabs) spaces = *column % tabWidth;
    }
    const std::string comment = std::string(tabs, '\t') + std::string(spaces, ' ') + prefix;
    editor.Send(InsertText, position, reinterpret_cast<intptr_t>(comment.c_str()));
}

void ToggleLineComment(EditorControl& editor, intptr_t line, std::optional<intptr_t> column, const char* prefix,
                       intptr_t prefixLength, const std::string& padded, bool spaceAfterComment, bool requireBoundary,
                       CommentAction& action, const auto& removeMarker) {
    using enum CommentAction;
    using enum Scintilla::Message;
    const auto indent = editor.Send(GetLineIndentPosition, line);
    const auto end = editor.Send(GetLineEndPosition, line);
    const auto length = std::min(prefixLength + 1, end - indent);
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(GetRangePointer, indent, length));
    const bool commented =
        length >= prefixLength && MatchesComment(bytes, prefix, prefixLength) &&
        (!requireBoundary || length == prefixLength || static_cast<unsigned char>(bytes[prefixLength]) <= ' ');
    if (action == None) action = commented ? Delete : Add;
    if (!commented) {
        if (action == Add) AddLineComment(editor, line, end, column, prefix, padded);
        return;
    }
    if (action == Delete) {
        auto commentStart = indent;
        auto commentEnd = indent + prefixLength;
        if (spaceAfterComment && length > prefixLength && bytes[prefixLength] == ' ') ++commentEnd;
        if (commentEnd == end) commentStart = editor.Send(PositionFromLine, line);
        removeMarker(commentStart, commentEnd);
        return;
    }
    const auto position = editor.Send(FindColumn, line, column.value_or(0));
    if (position != indent) editor.Send(InsertText, position, reinterpret_cast<intptr_t>(padded.c_str()));
}
} // namespace

bool EditorControl::ToggleLineComments(const char* prefix, bool spaceAfterComment) {
    using Scintilla::Message;
    if (IsRectangularSelection(*this)) return false;

    // Adapted from Notepad4 89b8b36 Edit.cpp::EditToggleLineComments.
    // A trailing space in the original prefix requests a mandatory pad (m4).
    std::string marker(prefix);
    const bool requireBoundary = marker.ends_with(' ');
    if (requireBoundary) {
        marker.pop_back();
        spaceAfterComment = true;
    }
    prefix = marker.c_str();
    const auto selectionStart = Send(Message::GetSelectionStart);
    const auto selectionEnd = Send(Message::GetSelectionEnd);
    const auto current = Send(Message::GetCurrentPos);
    const auto prefixLength = static_cast<intptr_t>(std::strlen(prefix));
    const auto firstLine = Send(Message::LineFromPosition, selectionStart);
    auto lastLine = Send(Message::LineFromPosition, selectionEnd);
    if (lastLine > firstLine && IsExclusiveLineStart(*this, selectionEnd, lastLine)) --lastLine;

    constexpr intptr_t OriginalCommentBufferBytes = 1024;
    const auto maxColumn = OriginalCommentBufferBytes - 1 - prefixLength;
    std::optional<intptr_t> commentColumn;
    for (auto line = firstLine; line <= lastLine; ++line) {
        const auto indent = Send(Message::GetLineIndentPosition, line);
        if (indent != Send(Message::GetLineEndPosition, line))
            commentColumn = std::min(commentColumn.value_or(maxColumn), Send(Message::GetColumn, indent, line));
    }

    auto action = CommentAction::None;
    const std::string padded = std::string(prefix) + (spaceAfterComment ? " " : "");
    // A marker-only line between CR and LF disappears when uncommented.
    // Count from the end so the next edit and final selection stay in scope.
    const auto lines = Send(Message::GetLineCount);
    const auto revision = DocumentRevision();
    const auto linesAfter = lines - lastLine - 1;
    bool skipped = false;
    const auto removeMarker = [&](intptr_t start, intptr_t end) {
        if (core_->RangeContainsProtected(start, end))
            skipped = true;
        else
            Send(Message::DeleteRange, start, end - start);
    };
    // Pinned EditToggleLineComments records Redo before expanding the
    // visible selection to whole lines.
    {
        constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
        Send(Message::SetStatus, ok);
        const TargetEditGroup group(*this);
        for (auto remaining = lastLine - firstLine + 1; remaining > 0; --remaining) {
            const auto line = Send(Message::GetLineCount) - linesAfter - remaining;
            ToggleLineComment(*this, line, commentColumn, prefix, prefixLength, padded, spaceAfterComment,
                              requireBoundary, action, removeMarker);
            if (Send(Message::GetStatus) != ok) return true;
        }
        RepairLineEditSelections(*this, revision, Send(Message::GetLineCount) < lines);
    }
    if (skipped && DocumentRevision() == revision) return true;
    if (selectionStart != selectionEnd) {
        const auto start = Send(Message::PositionFromLine, firstLine);
        const auto end = Send(Message::PositionFromLine, Send(Message::GetLineCount) - linesAfter);
        Send(Message::SetSel, current == selectionStart ? end : start, current == selectionStart ? start : end);
    }
    return true;
}
