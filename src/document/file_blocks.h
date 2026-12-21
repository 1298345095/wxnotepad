#pragma once

#include <algorithm>
#include <cstddef>

namespace DocumentFiles {
// A single CRT or kernel request can be smaller than a large document.
// Treat a short transfer as failure even when earlier blocks succeeded.
inline constexpr size_t FileBlockBytes = 1024 * 1024;

template <typename Transfer> bool TransferFileBlocks(size_t size, Transfer transfer) {
    size_t offset = 0;
    while (offset < size) {
        const auto count = std::min(size - offset, FileBlockBytes);
        if (!transfer(offset, count)) return false;
        offset += count;
    }
    return true;
}
} // namespace DocumentFiles
