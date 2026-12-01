// Original CP20000 NLS conversion and framing from Notepad4 89b8b36.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/chinese_cns_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <wx/strconv.h>
#include <algorithm>
#include <cstdint>
#include <span>
#ifdef __WXMSW__
#include <windows.h>
#endif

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
    if (bytes.empty()) return std::string{};
    std::wstring text;
#ifdef __WXMSW__
    const auto count = static_cast<int>(bytes.size());
    const DWORD flags = strict ? MB_ERR_INVALID_CHARS : 0;
    const int size = MultiByteToWideChar(ChineseCnsCodePage, flags, bytes.data(), count, nullptr, 0);
    if (!size) return std::nullopt;
    text.resize(static_cast<size_t>(size));
    MultiByteToWideChar(ChineseCnsCodePage, flags, bytes.data(), count, text.data(), size);
#else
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
#endif
    return EncodingConversion::FromWide(wxMBConvUTF8(), text);
}

LegacyEncoded EncodeChineseCns(std::string_view utf8) {
    LegacyEncoded result{{}, false};
    if (utf8.empty()) return result;
#ifdef __WXMSW__
    const auto text = EncodingConversion::ToWide(wxMBConvUTF8(), utf8);
    const auto count = static_cast<int>(text->size());
    BOOL loss = FALSE;
    constexpr size_t MaxCnsBytesPerUtf8Byte = 2;
    result.bytes.resize(utf8.size() * MaxCnsBytesPerUtf8Byte);
    const auto capacity = static_cast<int>(result.bytes.size());
    int written = WideCharToMultiByte(ChineseCnsCodePage, WC_NO_BEST_FIT_CHARS, text->data(), count,
                                      result.bytes.data(), capacity, nullptr, &loss);
    // Match original EditSaveFile's no-best-fit preflight then zero-flags Save.
    if (!loss)
        written = WideCharToMultiByte(ChineseCnsCodePage, 0, text->data(), count, result.bytes.data(), capacity,
                                      nullptr, nullptr);
    result.bytes.resize(static_cast<size_t>(written));
    result.loss = loss != FALSE;
#else
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        if (const auto encoded = Find(cnsEncode, scalar); encoded.has_value()) {
            if (*encoded > 0xff) result.bytes += static_cast<char>(*encoded >> 8);
            result.bytes += static_cast<char>(*encoded);
        } else {
            result.loss = true;
            result.bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
        }
        offset += width;
    }
#endif
    return result;
}
