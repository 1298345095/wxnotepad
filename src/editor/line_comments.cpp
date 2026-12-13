#include "editor/target_edit.h"
#include <algorithm>
#include <cstring>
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

void AddLineComment(EditorControl& editor, intptr_t line, intptr_t indent, intptr_t end, intptr_t column,
                    bool singleLine, const char* prefix, const std::string& padded) {
    using enum Scintilla::Message;
    const auto position = editor.Send(FindColumn, line, column);
    if (column == 0 || singleLine || indent != end) {
        const char* comment = position == end ? prefix : padded.c_str();
        editor.Send(InsertText, position, reinterpret_cast<intptr_t>(comment));
        return;
    }
    intptr_t tabs = 0;
    auto spaces = column;
    if (editor.Send(GetUseTabs)) {
        const auto tabWidth = editor.Send(GetTabWidth);
        tabs = spaces / tabWidth;
        spaces %= tabWidth;
    }
    const std::string comment = std::string(tabs, '\t') + std::string(spaces, ' ') + prefix;
    editor.Send(InsertText, position, reinterpret_cast<intptr_t>(comment.c_str()));
}

void ToggleLineComment(EditorControl& editor, intptr_t line, intptr_t column, bool singleLine, const char* prefix,
                       intptr_t prefixLength, const std::string& padded, bool spaceAfterComment, bool requireBoundary,
                       CommentAction& action) {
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
        if (action == Add) AddLineComment(editor, line, indent, end, column, singleLine, prefix, padded);
        return;
    }
    if (action == Delete) {
        auto commentStart = indent;
        auto commentEnd = indent + prefixLength;
        if (spaceAfterComment && length > prefixLength && bytes[prefixLength] == ' ') ++commentEnd;
        if (commentEnd == end) commentStart = editor.Send(PositionFromLine, line);
        editor.Send(DeleteRange, commentStart, commentEnd - commentStart);
        return;
    }
    const auto position = editor.Send(FindColumn, line, column);
    if (position != indent) editor.Send(InsertText, position, reinterpret_cast<intptr_t>(padded.c_str()));
}
} // namespace

bool EditorControl::ToggleLineComments(const char* prefix, bool spaceAfterComment) {
    using Scintilla::Message;
    if (Send(Message::SelectionIsRectangle)) return false;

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
    if (selectionEnd <= Send(Message::PositionFromLine, lastLine) && lastLine > firstLine) --lastLine;

    intptr_t commentColumn = 1023 - prefixLength;
    for (auto line = firstLine; line <= lastLine; ++line) {
        const auto indent = Send(Message::GetLineIndentPosition, line);
        if (indent != Send(Message::GetLineEndPosition, line))
            commentColumn = std::min(commentColumn, Send(Message::GetColumn, indent, line));
    }

    auto action = CommentAction::None;
    const std::string padded = std::string(prefix) + (spaceAfterComment ? " " : "");
    // Pinned EditToggleLineComments records Redo before expanding the
    // visible selection to whole lines.
    {
        constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
        Send(Message::SetStatus, ok);
        const TargetEditGroup group(*this);
        for (auto line = firstLine; line <= lastLine; ++line) {
            ToggleLineComment(*this, line, commentColumn, firstLine == lastLine, prefix, prefixLength, padded,
                              spaceAfterComment, requireBoundary, action);
            if (Send(Message::GetStatus) != ok) return true;
        }
    }
    if (selectionStart != selectionEnd) {
        const auto start = Send(Message::PositionFromLine, firstLine);
        const auto end = Send(Message::PositionFromLine, lastLine + 1);
        Send(Message::SetSel, current == selectionStart ? end : start, current == selectionStart ? start : end);
    }
    return true;
}
