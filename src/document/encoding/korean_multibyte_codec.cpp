// Exact CP51949/1361 conversion observations from Notepad4 89b8b36.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/korean_multibyte_codec.h"
#include "UniConversion.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace {
#include "korean_multibyte_mappings.h"
constexpr uint32_t ScalarMask = 0xffff;
constexpr uint32_t StrictSingle = 1 << 16;
constexpr uint32_t LeadSingle = 1 << 17;
struct KoreanMappings {
    std::span<const uint32_t> singles;
    std::span<const uint32_t> pairs;
    std::span<const uint32_t> reverse;
};
KoreanMappings Mappings(FileEncoding encoding) {
    if (encoding == FileEncoding::EucKr) return {cp51949Singles, cp51949Pairs, cp51949Reverse};
    return {cp1361Singles, cp1361Pairs, cp1361Reverse};
}
std::optional<unsigned> Lookup(std::span<const uint32_t> table, unsigned key) {
    const auto found = std::lower_bound(table.begin(), table.end(), key << 16);
    if (found == table.end() || (*found >> 16) != key) return std::nullopt;
    return *found & ScalarMask;
}
void AppendScalar(std::string& text, unsigned scalar) {
    char bytes[4]{};
    Scintilla::Internal::UTF8FromUTF32Character(static_cast<int>(scalar), bytes);
    const size_t width = scalar < 0x80 ? 1 : scalar < 0x800 ? 2 : 3;
    text.append(bytes, width);
}
} // namespace

std::optional<std::string> DecodeKoreanMultibyte(std::string_view bytes, FileEncoding encoding, bool strict) {
    const auto mappings = Mappings(encoding);
    std::string text;
    for (size_t offset = 0; offset < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[offset++]);
        const auto single = mappings.singles[lead];
        unsigned scalar = single & ScalarMask;
        bool valid = (single & StrictSingle) != 0;
        // Original Windows DBCS conversion consumes malformed pairs together,
        // except NUL: the truncated lead is replaced and NUL remains a code unit.
        if ((single & LeadSingle) && offset < bytes.size() && bytes[offset] != '\0') {
            const auto trail = static_cast<unsigned char>(bytes[offset++]);
            const auto mapped = Lookup(mappings.pairs, (lead << 8) | trail);
            valid = mapped.has_value();
            scalar = mapped.value_or('?');
        }
        if (strict && !valid) return std::nullopt;
        AppendScalar(text, scalar);
    }
    return text;
}

LegacyEncoded EncodeKoreanMultibyte(std::string_view utf8, FileEncoding encoding) {
    const auto mappings = Mappings(encoding);
    LegacyEncoded result{{}, false};
    // DocumentSession validates UTF-8 before calling legacy encoders.
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        const auto encoded = scalar <= ScalarMask ? Lookup(mappings.reverse, scalar) : std::nullopt;
        if (encoded.has_value()) {
            if (*encoded > 0xff) result.bytes += static_cast<char>(*encoded >> 8);
            result.bytes += static_cast<char>(*encoded);
        } else {
            result.loss = true;
            result.bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
        }
        offset += width;
    }
    return result;
}
