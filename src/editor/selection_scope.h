#pragma once

#include "editor/editor_control.h"
#include <ScintillaTypes.h>
#include <utility>

// SelectionIsRectangle only reports Rectangle. After a column edit the
// core switches to Thin, whose limits still span multiple separate carets.
inline bool IsRectangularSelection(Scintilla::SelectionMode mode) {
    return mode == Scintilla::SelectionMode::Rectangle || mode == Scintilla::SelectionMode::Thin;
}

inline bool IsRectangularSelection(EditorControl& editor) {
    return IsRectangularSelection(
        static_cast<Scintilla::SelectionMode>(editor.Send(Scintilla::Message::GetSelectionMode)));
}

inline void RestoreRectangle(EditorControl& editor, Scintilla::SelectionMode mode, intptr_t anchor, intptr_t caret) {
    using enum Scintilla::Message;
    editor.Send(SetRectangularSelectionCaret, caret);
    editor.Send(SetRectangularSelectionAnchor, anchor);
    // Setting either corner switches Thin back to Rectangle.
    if (mode == Scintilla::SelectionMode::Thin) editor.Send(ChangeSelectionMode, std::to_underlying(mode));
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
