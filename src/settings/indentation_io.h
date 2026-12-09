#pragma once

#include "settings/indentation_preferences.h"

class IniDocument;

namespace IndentationIO {
void Read(const IniDocument& document, IndentationPreferences& preferences);
void Write(IniDocument& document, const IndentationPreferences& preferences, const IndentationPreferences& defaults);
void WriteScheme(IniDocument& document, const IndentationPreferences& preferences, SyntaxLanguage language);
} // namespace IndentationIO
