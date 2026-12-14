#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include <utility>

enum class BoundaryDirection { Backward, Forward };

void FixSelectionBoundaries(EditorControl& editor);

// Preserve valid byte positions. Only move when an offset splits a character or CRLF.
inline intptr_t SnapToCharacterBoundary(EditorControl& editor, intptr_t position, BoundaryDirection direction) {
    using enum Scintilla::Message;
    if (position <= 0 || position >= editor.Send(GetLength)) return position;
    const bool forward = direction == BoundaryDirection::Forward;
    // Adjacent native pairs can look like a single UTF-8 character.
    if (NativeByteRuns::Intersects(*editor.RawNativeBytes(), position, position + 1) &&
        editor.Send(GetCharAt, position) != '\n') {
        if (!editor.IsNativeTrailByte(position)) return position;
        return forward ? position + 1 : position - 1;
    }
    return forward ? editor.Send(PositionAfter, position - 1) : editor.Send(PositionBefore, position + 1);
}

// Formatting must measure and replace the same complete characters, while
// allowing an individual CR or LF to remain outside the selected text.
inline void AlignFormattingRange(EditorControl& editor, intptr_t& start, intptr_t& end) {
    using enum Scintilla::Message;
    if (start == end || editor.Send(GetReadOnly) ||
        editor.Send(GetSelectionMode) != std::to_underlying(Scintilla::SelectionMode::Stream))
        return;
    if (editor.Send(GetCharAt, start) != '\n')
        start = SnapToCharacterBoundary(editor, start, BoundaryDirection::Backward);
    if (editor.Send(GetCharAt, end) != '\n') end = SnapToCharacterBoundary(editor, end, BoundaryDirection::Forward);
}
