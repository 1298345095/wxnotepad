#pragma once

#include "editor/editor_control.h"
#include <ScintillaTypes.h>
#include <utility>

// SelectionIsRectangle only reports Rectangle. After a column edit the
// core switches to Thin, whose limits still span multiple separate carets.
inline bool IsRectangularSelection(EditorControl& editor) {
    const auto mode = static_cast<Scintilla::SelectionMode>(editor.Send(Scintilla::Message::GetSelectionMode));
    return mode == Scintilla::SelectionMode::Rectangle || mode == Scintilla::SelectionMode::Thin;
}

// LineSelectionRange ends before the last line break. On an empty line
// both endpoints can coincide even though the line is explicitly selected.
inline bool IsWholeLineSelection(EditorControl& editor) {
    return editor.Send(Scintilla::Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines);
}

inline bool IsExclusiveLineStart(EditorControl& editor, intptr_t end, intptr_t line) {
    return end <= editor.Send(Scintilla::Message::PositionFromLine, line) &&
           editor.Send(Scintilla::Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream);
}

// Deleting complete rows between CR and an empty LF row would consume
// the retained row. Leave the last deleted LF to finish the CRLF instead.
inline intptr_t LineDeletionEnd(EditorControl& editor, intptr_t start, intptr_t end) {
    using enum Scintilla::Message;
    if (start > 0 && end > start && editor.Send(GetCharAt, start - 1) == '\r' && editor.Send(GetCharAt, end) == '\n' &&
        editor.Send(GetCharAt, end - 1) == '\n')
        return end - 1;
    return end;
}
