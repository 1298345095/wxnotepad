#pragma once

#include <cstddef>

// Distinct entries submitted since the last history save form a prefix
// of each list. An empty replacement updates the flag without adding text.
struct SearchHistoryEdits {
    std::size_t find = 0;
    std::size_t replace = 0;
    bool emptyReplacement = false;

    bool HasReplacement() const { return replace || emptyReplacement; }
    bool Any() const { return find || HasReplacement(); }
};
