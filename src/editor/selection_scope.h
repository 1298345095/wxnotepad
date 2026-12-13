#pragma once

#include "editor/editor_control.h"
#include <ScintillaTypes.h>
#include <utility>

// LineSelectionRange ends before the last line break. On an empty line
// both endpoints can coincide even though the line is explicitly selected.
inline bool IsWholeLineSelection(EditorControl& editor) {
    return editor.Send(Scintilla::Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Lines);
}
