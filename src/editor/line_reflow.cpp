#include "editor/editor_control.h"
#include "editor/whitespace_edit.h"
#include <ScintillaTypes.h>
#include <string>
#include <string_view>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
bool IsLineEnd(char ch) {
    return ch == '\r' || ch == '\n';
}

bool IsHorizontalSpace(char ch) {
    return ch == ' ' || ch == '\t';
}

bool IsWordEnd(char ch) {
    return ch == '\0' || ch == ' ' || (ch >= '\t' && ch <= '\r');
}

intptr_t NextWordLength(const auto& edit, size_t index) {
    const auto text = edit.Bytes();
    intptr_t length = 0;
    while (index < text.size()) {
        if (IsWordEnd(text[index])) break;
        length += edit.ConsumeColumns(index);
    }
    return length;
}

} // namespace

void EditorControl::JoinLines() {
    // Notepad4 89b8b36 Notepad4.cpp::IDM_EDIT_JOINLINES uses the main selection,
    // including rectangular mode, without expanding to whole lines.
    Send(Scintilla::Message::TargetFromSelection);
    Send(Scintilla::Message::LinesJoin);
}

bool EditorControl::JoinParagraphs() {
    using Scintilla::Message;
    if (Send(Message::GetSelectionEmpty)) return true;
    if (Send(Message::SelectionIsRectangle)) return false;

    // Adapted from Notepad4 89b8b36 Edit.cpp::EditJoinLinesEx.
    WhitespaceEdit edit(*this);
    const auto text = edit.Bytes();
    const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
    const std::string eol = mode == Scintilla::EndOfLine::CrLf ? "\r\n"
                            : mode == Scintilla::EndOfLine::Cr ? "\r"
                                                               : "\n";
    const auto paragraph = eol + eol;
    bool modified = false;
    for (size_t index = 0; (index = text.find_first_of("\r\n", index)) != text.npos;) {
        const auto first = index++;
        if (text[first] == '\r' && index < text.size() && text[index] == '\n') ++index;
        const auto firstEolEnd = index;
        while (index < text.size() && IsLineEnd(text[index]))
            ++index;
        const bool multiple = index != firstEolEnd;
        if (multiple || index < text.size()) modified = true;
        std::string_view boundary;
        if (index < text.size()) {
            boundary = " ";
            if (multiple) boundary = first ? paragraph : eol;
        }
        edit.Replace(first, index, boundary);
    }
    // EditJoinLinesEx creates an undo action even for an already normalized paragraph break.
    if (modified) edit.Apply(true);
    return true;
}

void EditorControl::SplitLines() {
    // Notepad4 89b8b36 Notepad4.cpp::IDM_EDIT_SPLITLINES. The core measures
    // the current rendered view and uses the main selection as its target.
    Send(Scintilla::Message::TargetFromSelection);
    Send(Scintilla::Message::LinesSplit, 0);
}

bool EditorControl::WrapToColumn(int column) {
    using Scintilla::Message;
    if (Send(Message::GetSelectionEmpty)) return true;
    if (Send(Message::SelectionIsRectangle)) return false;
    const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
    const char* eol = mode == Scintilla::EndOfLine::CrLf ? "\r\n" : mode == Scintilla::EndOfLine::Cr ? "\r" : "\n";
    WhitespaceEdit edit(*this);
    const auto text = edit.Bytes();
    intptr_t lineLength = 0;
    bool modified = false;
    for (size_t index = 0; index < text.size();) {
        const char ch = text[index];
        if (!IsHorizontalSpace(ch)) {
            lineLength += edit.ConsumeColumns(index);
            if (IsLineEnd(ch)) lineLength = 0;
            continue;
        }
        const auto first = index;
        do {
            ++index;
        } while (index < text.size() && IsHorizontalSpace(text[index]));
        if (index - first > 1) modified = true;
        const auto word = NextWordLength(edit, index);
        std::string_view boundary;
        if (word > 0) {
            if (lineLength + word + 1 > column) {
                boundary = eol;
                lineLength = 0;
                modified = true;
            } else if (lineLength > 0) {
                boundary = " ";
                ++lineLength;
            }
        } else if (index == text.size() && lineLength > 0 &&
                   !IsWordEnd(static_cast<char>(Send(Message::GetCharAt, Send(Message::GetSelectionEnd))))) {
            // Keep a separator without wrapping the unselected word.
            boundary = " ";
        }
        edit.Replace(first, index, boundary);
    }
    // The original normalizes single tabs and trailing blanks only when at
    // least one whitespace run was collapsed or a line break was inserted.
    if (modified) edit.Apply();
    return true;
}
