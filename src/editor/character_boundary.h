#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"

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
