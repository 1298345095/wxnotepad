#pragma once

#include "editor/native_byte_ranges.h"
#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <UniConversion.h>

namespace NativeByteRuns {
inline bool Intersects(std::span<const NativeByteRange> ranges, intptr_t first, intptr_t last) {
    const auto range = std::ranges::upper_bound(ranges, first, {}, &NativeByteRange::end);
    return first < last && range != ranges.end() && range->start < last;
}

// Append the provenance of a copied source span at its new offset in the output.
inline void CopyRanges(NativeByteRanges& output, std::span<const NativeByteRange> ranges, intptr_t first, intptr_t last,
                       intptr_t destination) {
    if (ranges.empty() || first == last) return;
    const auto shift = destination - first;
    auto range = std::ranges::upper_bound(ranges, first, {}, &NativeByteRange::end);
    for (; range != ranges.end() && range->start < last; ++range) {
        const auto start = std::max(first, range->start) + shift;
        const auto end = std::min(last, range->end) + shift;
        if (!output.empty() && output.back().end == start)
            output.back().end = end;
        else
            output.push_back({start, end});
    }
}

// Formatters emit source spans in order, interleaved with generated text.
// Walk the native ranges once, merging adjacent bytes in the new output.
class OrderedCopy {
public:
    explicit OrderedCopy(std::span<const NativeByteRange> ranges, intptr_t base = 0)
        : remaining_(ranges), base_(base) {}

    void Copy(size_t source, size_t destination, size_t length = 1) {
        if (remaining_.empty()) return;
        const auto first = base_ + static_cast<intptr_t>(source);
        const auto last = first + static_cast<intptr_t>(length);
        const auto shift = static_cast<intptr_t>(destination) - first;
        while (!remaining_.empty() && remaining_.front().start < last) {
            const auto range = remaining_.front();
            if (range.end > first) {
                const auto start = std::max(first, range.start) + shift;
                const auto end = std::min(last, range.end) + shift;
                if (!output.empty() && output.back().end == start)
                    output.back().end = end;
                else
                    output.push_back({start, end});
            }
            if (range.end > last) break;
            remaining_ = remaining_.subspan(1);
        }
    }

    NativeByteRanges output;

private:
    std::span<const NativeByteRange> remaining_;
    intptr_t base_;
};

// Scintilla also flags Unicode noncharacters, but reports their full width.
inline bool IsMalformedByte(int status) {
    return status == (Scintilla::Internal::UTF8MaskInvalid | 1);
}

// Malformed bytes in unmarked text also retain their original native value.
inline void AppendUnmarked(std::string& result, std::string_view text, const auto& encodeText, size_t blockBytes) {
    using namespace Scintilla::Internal;
    size_t run = 0;
    for (size_t offset = 0; offset < text.size();) {
        const auto status = UTF8Classify(text.substr(offset));
        if (IsMalformedByte(status)) {
            if (run != offset) result += encodeText(text.substr(run, offset - run));
            result += text[offset++];
            run = offset;
        } else {
            offset += static_cast<size_t>(status & UTF8MaskWidth);
            // Finish the scalar before flushing a block to the encoder.
            if (offset - run >= blockBytes) {
                result += encodeText(text.substr(run, offset - run));
                run = offset;
            }
        }
    }
    if (run != text.size()) result += encodeText(text.substr(run));
}

// Provenance ranges are sorted, disjoint, absolute core-byte offsets.
inline std::string Encode(std::string_view text, intptr_t start, std::span<const NativeByteRange> ranges,
                          const auto& encodeText, size_t blockBytes = std::string_view::npos) {
    std::string result;
    const auto end = start + static_cast<intptr_t>(text.size());
    auto position = start;
    auto range = std::ranges::upper_bound(ranges, start, {}, &NativeByteRange::end);
    for (; range != ranges.end() && range->start < end; ++range) {
        const auto first = std::max(start, range->start);
        const auto last = std::min(end, range->end);
        if (position < first)
            AppendUnmarked(result, text.substr(position - start, first - position), encodeText, blockBytes);
        result += text.substr(first - start, last - first);
        position = last;
    }
    if (position < end) AppendUnmarked(result, text.substr(position - start), encodeText, blockBytes);
    return result;
}
} // namespace NativeByteRuns
