#pragma once
#include <string>
#include <optional>

class EditorControl;

// Returns false for the original unsupported rectangular selection.
bool ShowHexCode(EditorControl& editor, std::optional<unsigned> nativeCodePage);
std::string CharacterInformation(EditorControl& editor, std::optional<unsigned> nativeCodePage = {});
