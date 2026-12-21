#pragma once

#include <cstdint>

// The view may scroll or reflow while the source renders the text.
struct TextDropPosition {
    uint64_t revision;
    intptr_t offset;
    intptr_t virtualSpace;
};
