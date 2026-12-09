#pragma once

#include "settings/indentation_preferences.h"

class IniDocument;

namespace IndentationIO {
void Read(const IniDocument& document, IndentationPreferences& preferences);
void Write(IniDocument& document, const IndentationPreferences& preferences, const IndentationPreferences& defaults,
           const IndentationPreferences* previous);
void WriteScheme(IniDocument& document, const IndentationPreferences& preferences, SyntaxLanguage language,
                 const IndentationPreferences* previous);
} // namespace IndentationIO
