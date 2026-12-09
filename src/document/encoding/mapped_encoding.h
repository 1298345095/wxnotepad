#pragma once
#include "document/encoding/legacy_encoded.h"
#include "UniConversion.h"
#include <string_view>

// The caller supplies validated UTF-8 and the codec's reverse mapping.
template <typename Lookup> LegacyEncoded EncodeMappedCharacters(std::string_view utf8, Lookup lookup) {
    LegacyEncoded result{{}, false};
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        if (const auto encoded = lookup(scalar); encoded.has_value()) {
            if (*encoded > 0xff) result.bytes += static_cast<char>(*encoded >> 8);
            result.bytes += static_cast<char>(*encoded);
        } else {
            // The original WC_NO_BEST_FIT_CHARS save substitutes per UTF-16
            // unit, including two question marks for supplementary characters.
            result.loss = true;
            result.bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
        }
        offset += width;
    }
    return result;
}
