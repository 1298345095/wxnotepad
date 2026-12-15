#pragma once

#include "editor/platform/core_headers.h"

inline void RemoveDuplicateCarets(Scintilla::Internal::Selection& selection) noexcept {
    if (selection.selType != Scintilla::Internal::Selection::SelTypes::stream) {
        selection.RemoveDuplicates();
        return;
    }
    // Only empty ranges can merge. Ignore text selections when checking
    // whether the carets are ordered in either direction.
    const auto count = selection.Count();
    if (count < 2) return;
    bool ascending = true;
    bool descending = true;
    bool duplicates = false;
    size_t previous = count;
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (!range.Empty()) continue;
        if (previous != count) {
            const auto before = selection.Range(previous).caret;
            if (range.caret < before)
                ascending = false;
            else if (before < range.caret)
                descending = false;
            else
                duplicates = true;
            if (!ascending && !descending) {
                selection.RemoveDuplicates();
                return;
            }
        }
        previous = i;
    }
    if (!duplicates) return;
    // Compact in creation order, transferring the main index to the
    // retained caret even when text selections lie between equal carets.
    previous = count;
    size_t kept = 0;
    auto main = selection.Main();
    for (size_t i = 0; i < count; ++i) {
        const auto& range = selection.Range(i);
        if (range.Empty()) {
            if (previous != count && range == selection.Range(previous)) {
                if (i == main) main = previous;
                continue;
            }
            previous = kept;
        }
        if (i == main) main = kept;
        if (kept != i) selection.Range(kept) = range;
        ++kept;
    }
    while (selection.Count() > kept)
        selection.DropSelection(selection.Count() - 1);
    selection.SetMain(main);
}
