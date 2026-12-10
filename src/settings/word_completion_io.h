#pragma once

#include "editor/word_completion.h"

class IniDocument;

namespace WordCompletionIO {
WordCompletionSettings Read(const IniDocument& document);
void Write(IniDocument& document, const WordCompletionSettings& completion, const WordCompletionSettings* previous);
} // namespace WordCompletionIO
