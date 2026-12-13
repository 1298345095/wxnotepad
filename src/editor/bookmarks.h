#pragma once

#include <cstdint>

class EditorControl;

namespace EditorBookmarks {
void Add(EditorControl& editor, intptr_t line);
bool Remove(EditorControl& editor, intptr_t line);
void Toggle(EditorControl& editor, intptr_t line);
} // namespace EditorBookmarks
