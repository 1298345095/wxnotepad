#include "editor/editor_control.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <string>
#include <string_view>
#include <utility>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.

namespace {
struct CompressedText {
    intptr_t length;
    bool modified;
};

CompressedText CompressSpaces(std::string& buffer, size_t count, char previous) {
    const char* const limit = buffer.data() + count;
    char* output = buffer.data();
    bool modified = false;
    for (const char* input = buffer.data(); input < limit;) {
        const char ch = *input++;
        if (ch != ' ' && ch != '\t') {
            previous = ch;
            *output++ = ch;
            continue;
        }
        if (previous == '\n' || previous == '\r') continue;
        while (input < limit && (*input == ' ' || *input == '\t'))
            ++input;
        if (*input == '\n' || *input == '\r') continue;
        previous = ' ';
        *output++ = ' ';
        if (ch == '\t') modified = true;
    }
    return {output - buffer.data(), modified || output < limit};
}

void StripTrailingLineBlanks(EditorControl& editor, intptr_t line, intptr_t start) {
    using enum Scintilla::Message;
    const auto end = editor.Send(GetLineEndPosition, line);
    auto position = end;
    while (position >= start) {
        const auto ch = editor.Send(GetCharAt, --position);
        if (ch != ' ' && ch != '\t') break;
    }
    if (++position < end) editor.Send(DeleteRange, position, end - position);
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
        const auto inserted = editor.Send(ReplaceTarget, 0, reinterpret_cast<intptr_t>(""));
        find.chrg.cpMin = find.chrgText.cpMin + inserted;
        find.chrg.cpMax += find.chrg.cpMin - find.chrgText.cpMax;
        if (leading && find.chrg.cpMin != find.chrg.cpMax) {
            if (const auto line = editor.Send(LineFromPosition, find.chrg.cpMin);
                editor.Send(PositionFromLine, line) == find.chrg.cpMin)
                find.chrg.cpMin = editor.Send(PositionFromLine, line + 1);
        }
        if (find.chrg.cpMin == find.chrg.cpMax) break;
    }
    if (editing) {
        editor.Send(EndUndoAction);
        const auto end = editor.Send(GetTargetEnd);
        if (editor.Send(GetSelectionEnd) < end) {
            const auto anchor = editor.Send(GetAnchor);
            const auto caret = editor.Send(GetCurrentPos);
            editor.Send(SetSel, anchor > caret ? end : anchor, anchor > caret ? caret : end);
        }
    }
}

void StripBlanks(EditorControl& editor, bool leading, bool wholeDocument = false) {
    using enum Scintilla::Message;
    // Notepad4 89b8b36 EditStripLeadingBlanks / EditStripTrailingBlanks.
    if (!wholeDocument && !editor.Send(GetSelectionEmpty) && !editor.Send(SelectionIsRectangle)) {
        StripSelectedBlanks(editor, leading);
        return;
    }
    editor.Send(BeginUndoAction);
    const auto lines = editor.Send(GetLineCount);
    for (intptr_t line = 0; line < lines; ++line) {
        const auto start = editor.Send(PositionFromLine, line);
        if (leading) {
            const auto end = editor.Send(GetLineIndentPosition, line);
            if (end > start) editor.Send(DeleteRange, start, end - start);
        } else {
            StripTrailingLineBlanks(editor, line, start);
        }
    }
    editor.Send(EndUndoAction);
}
} // namespace

bool EditorControl::RemoveBlankLines(bool merge) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditRemoveBlankLines.
    if (Send(Message::SelectionIsRectangle)) return false;

    auto selectionStart = Send(Message::GetSelectionStart);
    auto selectionEnd = Send(Message::GetSelectionEnd);
    if (selectionStart == selectionEnd) {
        selectionStart = 0;
        selectionEnd = Send(Message::GetLength);
    }
    auto firstLine = Send(Message::LineFromPosition, selectionStart);
    auto lastLine = Send(Message::LineFromPosition, selectionEnd);
    if (selectionStart > Send(Message::PositionFromLine, firstLine)) ++firstLine;
    if (selectionEnd <= Send(Message::PositionFromLine, lastLine) && lastLine != Send(Message::GetLineCount) - 1)
        --lastLine;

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
            const auto end = Send(Message::PositionFromLine, line + blanks);
            Send(Message::DeleteRange, start, end - start);
            if (merge) ++line;
            lastLine -= blanks;
        }
    }
    Send(Message::EndUndoAction);
    return true;
}

// Adapted from Notepad4 89b8b36 Edit.cpp::EditCompressSpaces and EditReplaceRange.
bool EditorControl::CompressWhitespace() {
    using Scintilla::Message;
    if (Send(Message::SelectionIsRectangle)) return false;

    auto start = Send(Message::GetSelectionStart);
    auto end = Send(Message::GetSelectionEnd);
    const auto length = Send(Message::GetLength);
    char previous = '\n';
    char next = '\n';
    const bool wholeDocument = start == end;
    if (wholeDocument) {
        start = 0;
        end = length;
    } else {
        if (start != 0) previous = static_cast<char>(Send(Message::GetCharAt, start - 1));
        if (end < length) next = static_cast<char>(Send(Message::GetCharAt, end));
    }

    const auto count = static_cast<size_t>(end - start);
    std::string buffer(count + 2, '\0');
    Send(wholeDocument ? Message::GetText : Message::GetSelText, wholeDocument ? count + 1 : 0,
         reinterpret_cast<intptr_t>(buffer.data()));
    buffer[count] = next;
    const auto result = CompressSpaces(buffer, count, previous);
    if (result.modified)
        ReplaceRangeAndSelect(start, end, std::string_view(buffer.data(), static_cast<size_t>(result.length)));
    return true;
}

void EditorControl::StripLeadingBlanks() {
    StripBlanks(*this, true);
}

void EditorControl::StripTrailingBlanks(bool wholeDocument) {
    StripBlanks(*this, false, wholeDocument);
}
