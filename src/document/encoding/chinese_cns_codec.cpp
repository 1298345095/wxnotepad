#include "document/encoding/mapped_encoding.h"
// Original CP20000 NLS conversion and framing from Notepad4 89b8b36.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/chinese_cns_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <wx/strconv.h>
#include <algorithm>
#include <cstdint>
#include <span>

namespace {
#ifdef __WXMSW__
constexpr unsigned ChineseCnsCodePage = 20000;
#else
struct CnsEntry {
    uint16_t source;
    uint16_t target;
};
#include "chinese_cns_mappings.h"
std::optional<uint16_t> Find(std::span<const CnsEntry> mapping, unsigned source) {
    const auto found = std::lower_bound(mapping.begin(), mapping.end(), source,
                                        [](const auto& item, unsigned value) { return item.source < value; });
    if (found == mapping.end() || found->source != source) return std::nullopt;
    return found->target;
}
#endif
} // namespace

std::optional<std::string> DecodeChineseCns(std::string_view bytes, bool strict) {
#ifdef __WXMSW__
    return EncodingConversion::DecodeWindowsCodePage(bytes, ChineseCnsCodePage, strict);
#else
    std::wstring text;
    text.reserve(bytes.size());
    for (size_t offset = 0; offset < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[offset++]);
        // NLS consumes invalid pairs together, retaining a following NUL as
        // a separate scalar. Plane 2 uses low trails, unlike EUC-TW's SS2.
        if (cnsLead[lead] && offset < bytes.size() && bytes[offset] != '\0') {
            const auto trail = static_cast<unsigned char>(bytes[offset++]);
            const auto scalar = Find(cnsDecode, (unsigned{lead} << 8) | trail);
            if (!scalar.has_value() && strict) return std::nullopt;
            text += scalar.has_value() ? static_cast<wchar_t>(*scalar) : L'?';
        } else {
            if (strict && !cnsStrictSingle[lead]) return std::nullopt;
            text += static_cast<wchar_t>(cnsSingle[lead]);
        }
    }
    return EncodingConversion::FromWide(wxMBConvUTF8(), text);
#endif
}

LegacyEncoded EncodeChineseCns(std::string_view utf8) {
#ifdef __WXMSW__
    return EncodingConversion::EncodeWindowsNoBestFit(utf8, ChineseCnsCodePage);
#else
    return EncodeMappedCharacters(utf8, [&](unsigned scalar) { return Find(cnsEncode, scalar); });
#endif
}
