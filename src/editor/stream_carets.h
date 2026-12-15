#pragma once

#include "editor/platform/core_headers.h"

inline void RemoveDuplicateCarets(Scintilla::Internal::Selection& selection) noexcept {
    if (selection.selType != Scintilla::Internal::Selection::SelTypes::stream) {
        selection.RemoveDuplicates();
        return;
    }
    // Ordered stream carets can meet after navigation or editing. Equal
    // neighbors are contiguous in either direction of creation.
    const auto count = selection.Count();
    if (count < 2) return;
    const bool descending = selection.Range(count - 1).caret < selection.Range(0).caret;
    auto previous = selection.Range(0).caret;
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (!range.Empty() || (descending ? previous < range.caret : range.caret < previous)) {
            selection.RemoveDuplicates();
            return;
        }
        previous = range.caret;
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
