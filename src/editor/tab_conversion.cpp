#include "editor/whitespace_edit.h"

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
using Scintilla::Message;
bool IsTabOrSpace(char ch) {
    return ch == ' ' || ch == '\t';
}
} // namespace

bool EditorControl::TabsToSpaces(bool onlyIndent) {
    if (Send(Message::GetSelectionEmpty)) return true;
    if (Send(Message::SelectionIsRectangle)) return false;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditTabsToSpaces.
    WhitespaceEdit edit(*this);
    const auto input = edit.Bytes();
    const auto tabWidth = Send(Message::GetTabWidth);
    std::string spaces;
    bool lineStart = true;
    intptr_t column = 0;
    for (size_t index = 0; index < input.size();) {
        const char ch = input[index];
        if (ch == '\t' && (!onlyIndent || lineStart)) {
            spaces.resize(static_cast<size_t>(tabWidth - column % tabWidth), ' ');
            edit.Replace(index, index + 1, spaces);
            ++index;
            column = 0;
        } else {
            column += ConsumeUtf16Columns(input, index);
            if (ch == '\n' || ch == '\r') {
                column = 0;
                lineStart = true;
            } else if (ch != ' ') {
                lineStart = false;
            }
        }
    }
    edit.Apply();
    return true;
}

bool EditorControl::SpacesToTabs(bool onlyIndent) {
    if (Send(Message::GetSelectionEmpty)) return true;
    if (Send(Message::SelectionIsRectangle)) return false;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditSpacesToTabs.
    WhitespaceEdit edit(*this);
    const auto input = edit.Bytes();
    const auto tabWidth = Send(Message::GetTabWidth);
    bool lineStart = true;
    intptr_t column = 0;
    size_t pending = 0;
    for (size_t index = 0; index < input.size();) {
        const char ch = input[index];
        if (IsTabOrSpace(ch) && (!onlyIndent || lineStart)) {
            ++pending;
            ++index;
            if (pending == static_cast<size_t>(tabWidth - column % tabWidth) || ch == '\t') {
                if (pending > 1 || (index < input.size() && IsTabOrSpace(input[index])))
                    edit.Replace(index - pending, index, "\t");
                pending = 0;
                column = 0;
            }
        } else {
            column += static_cast<intptr_t>(pending) + ConsumeUtf16Columns(input, index);
            pending = 0;
            lineStart = ch == '\n' || ch == '\r';
            if (lineStart) column = 0;
        }
    }
    edit.Apply();
    return true;
}
