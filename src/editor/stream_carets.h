#pragma once

#include "editor/platform/core_headers.h"

inline void RemoveDuplicateCarets(Scintilla::Internal::Selection& selection) noexcept {
    if (selection.selType != Scintilla::Internal::Selection::SelTypes::stream) {
        selection.RemoveDuplicates();
        return;
    }
    // Ordered stream carets can meet after navigation or editing.
    // Compact equal neighbors in place instead of comparing every pair.
    const auto count = selection.Count();
    if (count < 2) return;
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (!range.Empty() || (i && range.caret < selection.Range(i - 1).caret)) {
            selection.RemoveDuplicates();
            return;
        }
    }
    size_t last = 0;
    auto main = selection.Main();
    for (size_t i = 1; i < count; ++i) {
        if (selection.Range(i) != selection.Range(last)) {
            ++last;
            if (last != i) selection.Range(last) = selection.Range(i);
        }
        if (i == main) main = last;
    }
    while (selection.Count() > last + 1)
        selection.DropSelection(selection.Count() - 1);
    selection.SetMain(main);
}
