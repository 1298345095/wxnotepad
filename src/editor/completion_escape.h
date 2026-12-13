#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"

// Deleting a lead byte preserves the remaining byte's native provenance.
// Only suppress ASCII syntax when a possible native lead still precedes it.
inline bool MayBeNativeTrail(EditorControl& editor, const NativeByteRanges& raw, intptr_t pos) {
    return pos > 0 && NativeByteRuns::Contains(raw, pos) && NativeByteRuns::Contains(raw, pos - 1) &&
           editor.Send(Scintilla::Message::GetCharAt, pos - 1) >= 0x80;
}

// The last byte of a native character can look like an ASCII escape.
// Only an odd run of literal escape characters escapes the next input.
inline bool HasOddEscapeRun(EditorControl& editor, intptr_t last, int escape) {
    const auto raw = editor.RawNativeBytes();
    bool odd = false;
    for (auto pos = last; pos >= 0 && editor.Send(Scintilla::Message::GetCharAt, pos) == escape; --pos) {
        if (MayBeNativeTrail(editor, *raw, pos)) break;
        odd = !odd;
    }
    return odd;
}
