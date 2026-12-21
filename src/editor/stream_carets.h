#pragma once

#include "editor/platform/core_headers.h"
#include <vector>

enum class SelectionOrder { Caret, Start };
std::vector<const Scintilla::Internal::SelectionRange*>
OrderedSelectionRanges(const Scintilla::Internal::Selection& selection, SelectionOrder order);

void RemoveDuplicateCarets(Scintilla::Internal::Selection& selection) noexcept;
