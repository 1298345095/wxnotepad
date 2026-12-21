#pragma once

#include <cstdint>

class wxWindow;
class EditorControl;
enum class SyntaxLanguage : uint8_t;

void ShowInsertTagDialog(wxWindow* parent, EditorControl& editor, SyntaxLanguage language);
