#pragma once

#include "support.h"
#include "document/encoding/document_codec.h"
#include "document/encoding/encoding_detection.h"
#include <string_view>

namespace Fuzz {
inline void CheckRawRanges(std::string_view text, const NativeByteRanges& raw) {
    size_t offset = 0;
    const auto limit = static_cast<intptr_t>(text.size());
    for (const auto& range : raw) {
        Check(range.start >= static_cast<intptr_t>(offset) && range.start < range.end && range.end <= limit,
              "native byte ranges remain sorted, non-empty, disjoint and within bounds");
        const auto start = static_cast<size_t>(range.start);
        Check(IsUtf8(text.substr(offset, start - offset)),
              "decoded spans outside native byte ranges remain valid UTF-8");
        offset = static_cast<size_t>(range.end);
    }
    Check(IsUtf8(text.substr(offset)), "trailing decoded span outside native byte ranges remains valid UTF-8");
}
} // namespace Fuzz
