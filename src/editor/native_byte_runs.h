#pragma once

#include "editor/native_byte_ranges.h"
#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <UniConversion.h>

namespace NativeByteRuns {
// Append the provenance of a copied source span at its new offset in the output.
inline void CopyRanges(NativeByteRanges& output, std::span<const NativeByteRange> ranges, intptr_t first, intptr_t last,
                       intptr_t destination) {
    if (ranges.empty() || first == last) return;
    const auto shift = destination - first;
    auto range = std::ranges::upper_bound(ranges, first, {}, &NativeByteRange::end);
    for (; range != ranges.end() && range->start < last; ++range)
        output.push_back({std::max(first, range->start) + shift, std::min(last, range->end) + shift});
}

// Malformed bytes in unmarked text also retain their original native value.
inline void AppendUnmarked(std::string& result, std::string_view text, const auto& encodeText) {
    using namespace Scintilla::Internal;
    size_t run = 0;
    for (size_t offset = 0; offset < text.size();) {
        const auto status = UTF8Classify(text.substr(offset));
        if (status & UTF8MaskInvalid) {
            if (run != offset) result += encodeText(text.substr(run, offset - run));
            result += text[offset++];
            run = offset;
        } else {
            offset += static_cast<size_t>(status & UTF8MaskWidth);
        }
    }
    if (run != text.size()) result += encodeText(text.substr(run));
}

// Provenance ranges are sorted, disjoint, absolute core-byte offsets.
inline std::string Encode(std::string_view text, intptr_t start, std::span<const NativeByteRange> ranges,
                          const auto& encodeText) {
    std::string result;
    const auto end = start + static_cast<intptr_t>(text.size());
    auto position = start;
    auto range = std::ranges::upper_bound(ranges, start, {}, &NativeByteRange::end);
    for (; range != ranges.end() && range->start < end; ++range) {
        const auto first = std::max(start, range->start);
        const auto last = std::min(end, range->end);
        if (position < first) AppendUnmarked(result, text.substr(position - start, first - position), encodeText);
        result += text.substr(first - start, last - first);
        position = last;
    }
    if (position < end) AppendUnmarked(result, text.substr(position - start), encodeText);
    return result;
}
} // namespace NativeByteRuns
