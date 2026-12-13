#pragma once

#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"

// The last byte of a native character can look like an ASCII escape.
// Only an odd run of literal escape characters escapes the next input.
inline bool HasOddEscapeRun(EditorControl& editor, intptr_t last, int escape) {
    const auto raw = editor.RawNativeBytes();
    bool odd = false;
    for (auto pos = last; pos >= 0 && editor.Send(Scintilla::Message::GetCharAt, pos) == escape; --pos) {
        if (NativeByteRuns::Contains(*raw, pos)) break;
        odd = !odd;
    }
    return odd;
}
