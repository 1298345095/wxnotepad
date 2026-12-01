#include "document/encoding/mac_cjk_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <wx/strconv.h>
#include <algorithm>
#include <cstdint>
#include <span>

namespace {
struct MacCjkEntry {
    uint16_t source;
    uint16_t target;
};
#include "mac_cjk_mappings.h"
struct MacCjkData {
    std::span<const uint16_t, 256> single;
    std::span<const uint16_t, 256> strictSingle;
    std::span<const uint16_t, 256> lead;
    std::span<const MacCjkEntry> decode;
    std::span<const MacCjkEntry> encode;
    wchar_t replacement;
};
MacCjkData Mapping(FileEncoding encoding) {
    switch (encoding) {
    case FileEncoding::MacChineseSimplified:
        return {mac10008Single, mac10008StrictSingle, mac10008Lead, mac10008Decode, mac10008Encode, L'?'};
    case FileEncoding::MacChineseTraditional:
        return {mac10002Single, mac10002StrictSingle, mac10002Lead, mac10002Decode, mac10002Encode, L'?'};
    case FileEncoding::MacJapanese:
        return {mac10001Single, mac10001StrictSingle, mac10001Lead, mac10001Decode, mac10001Encode, L'\u30fb'};
    default:
        return {mac10003Single, mac10003StrictSingle, mac10003Lead, mac10003Decode, mac10003Encode, L'?'};
    }
}
std::optional<uint16_t> Find(std::span<const MacCjkEntry> mapping, unsigned source) {
    const auto found = std::lower_bound(mapping.begin(), mapping.end(), source,
                                        [](const auto& item, unsigned value) { return item.source < value; });
    if (found == mapping.end() || found->source != source) return std::nullopt;
    return found->target;
}
} // namespace

bool IsMacCjkEncoding(FileEncoding encoding) {
    using enum FileEncoding;
    return encoding == MacChineseSimplified || encoding == MacChineseTraditional || encoding == MacJapanese ||
           encoding == MacKorean;
}

std::optional<std::string> DecodeMacCjk(std::string_view bytes, FileEncoding encoding, bool strict) {
    const auto mapping = Mapping(encoding);
    std::wstring text;
    text.reserve(bytes.size());
    for (size_t offset = 0; offset < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[offset++]);
        // The original NLS conversion consumes a malformed pair together,
        // except that a NUL remains a separate character after a lead byte.
        if (mapping.lead[lead] && offset < bytes.size() && bytes[offset] != '\0') {
            const auto trail = static_cast<unsigned char>(bytes[offset++]);
            const auto scalar = Find(mapping.decode, (unsigned{lead} << 8) | trail);
            if (!scalar.has_value() && strict) return std::nullopt;
            text += scalar.has_value() ? static_cast<wchar_t>(*scalar) : mapping.replacement;
        } else {
            if (strict && !mapping.strictSingle[lead]) return std::nullopt;
            text += static_cast<wchar_t>(mapping.single[lead]);
        }
    }
    return EncodingConversion::FromWide(wxMBConvUTF8(), text);
}

LegacyEncoded EncodeMacCjk(std::string_view utf8, FileEncoding encoding) {
    const auto mapping = Mapping(encoding);
    LegacyEncoded result{{}, false};
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        if (const auto encoded = Find(mapping.encode, scalar); encoded.has_value()) {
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
