// Original Notepad4 89b8b36 CP20932 EditLoadFile/EditSaveFile boundaries.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/euc_jp_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <algorithm>
#include <array>
#include <wx/strconv.h>
#include <wx/string.h>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
#ifndef __WXMSW__
#include "euc_jp_mappings.h"
constexpr unsigned JisRowLength = 94;
constexpr unsigned PrivateUseRowCount = 10;
constexpr unsigned PrivateUsePlaneSize = JisRowLength * PrivateUseRowCount;

template <size_t Size>
std::optional<unsigned> MappedValue(const std::array<EucJpMapping, Size>& mappings, unsigned from) {
    const auto found = std::lower_bound(mappings.begin(), mappings.end(), from,
                                        [](const EucJpMapping& item, unsigned value) { return item.from < value; });
    return found != mappings.end() && found->from == from ? std::optional(found->to) : std::nullopt;
}
std::string PackedBytes(unsigned value) {
    return {static_cast<char>(value >> 8), static_cast<char>(value)};
}
bool IsEucJpLead(unsigned lead) {
    return lead == 0x8e || (lead >= 0xa1 && lead <= 0xfe);
}
size_t EucJpSequenceWidth(std::string_view bytes) {
    // CP20932 treats 8F as a control byte, not an SS3 prefix. Malformed
    // pairs consume their non-NUL trail together, exactly like the original.
    return IsEucJpLead(static_cast<unsigned char>(bytes[0])) && bytes.size() > 1 && bytes[1] != '\0' ? 2 : 1;
}
std::optional<wchar_t> DecodeEucJpSingle(unsigned lead, bool strict) {
    if (lead < 0xa0) return static_cast<wchar_t>(lead);
    if (strict) return std::nullopt;
    return lead == 0xa0 ? wchar_t{0xf8f0} : wchar_t{0xf8f3};
}
std::optional<wchar_t> DecodeEucJpPair(const wxMBConv& converter, unsigned lead, unsigned trail) {
    const bool jis0212 = trail >= 0x21 && trail <= 0x7e;
    if (lead >= 0xf5 && (jis0212 || (trail >= 0xa1 && trail <= 0xfe)))
        return static_cast<wchar_t>(0xe000 + (jis0212 ? PrivateUsePlaneSize : 0) + (lead - 0xf5) * JisRowLength +
                                    (trail & 0x7f) - 0x21);
    if (const auto mapped = MappedValue(eucJpDecodeMappings, (lead << 8) | trail); mapped.has_value())
        return static_cast<wchar_t>(*mapped);
    // CP20932 leaves these two JIS X 0212 positions undefined, while
    // GNU EUC-JP assigns the fullwidth tilde and numero sign.
    if (lead == 0xa2 && (trail == 0x37 || trail == 0x71)) return std::nullopt;
    const auto input = lead != 0x8e && jis0212
                           ? std::string{'\x8f', static_cast<char>(lead), static_cast<char>(trail | 0x80)}
                           : PackedBytes((lead << 8) | trail);
    const auto converted = EncodingConversion::ToWide(converter, input);
    if (!converted.has_value()) return std::nullopt;
    return converted->front();
}
std::optional<wchar_t> DecodeEucJpSequence(const wxMBConv& converter, std::string_view piece, bool strict) {
    const auto lead = static_cast<unsigned char>(piece[0]);
    if (!IsEucJpLead(lead)) return DecodeEucJpSingle(lead, strict);
    if (piece.size() != 2) return std::nullopt;
    return DecodeEucJpPair(converter, lead, static_cast<unsigned char>(piece[1]));
}
#endif
} // namespace

std::optional<std::string> DecodeEucJp(std::string_view bytes, bool strict) {
    using namespace EncodingConversion;
    if (bytes.empty()) return std::string{};
#ifdef __WXMSW__
    const int count = static_cast<int>(bytes.size());
    const DWORD flags = strict ? MB_ERR_INVALID_CHARS : 0;
    const int size = MultiByteToWideChar(20932, flags, bytes.data(), count, nullptr, 0);
    if (!size) return std::nullopt;
    std::wstring text(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(20932, flags, bytes.data(), count, text.data(), size);
#else
    const wxCSConv converter("EUC-JP");
    std::wstring text;
    for (size_t offset = 0; offset < bytes.size();) {
        const auto width = EucJpSequenceWidth(bytes.substr(offset));
        const auto piece = bytes.substr(offset, width);
        const auto scalar = DecodeEucJpSequence(converter, piece, strict);
        if (scalar.has_value())
            text += *scalar;
        else if (strict)
            return std::nullopt;
        else
            text += L'\u30fb';
        offset += width;
    }
#endif
    return FromWide(wxMBConvUTF8(), text);
}

LegacyEncoded EncodeEucJp(std::string_view utf8) {
    using namespace EncodingConversion;
    const auto text = ToWide(wxMBConvUTF8(), utf8).value();
    if (text.empty()) return {{}, false};
#ifdef __WXMSW__
    BOOL loss = FALSE;
    constexpr size_t MaximumEncodedBytesPerUtf8Byte = 2;
    std::string bytes(utf8.size() * MaximumEncodedBytesPerUtf8Byte, '\0');
    const int capacity = static_cast<int>(bytes.size());
    const int count = static_cast<int>(text.size());
    int written =
        WideCharToMultiByte(20932, WC_NO_BEST_FIT_CHARS, text.data(), count, bytes.data(), capacity, nullptr, &loss);
    if (!loss) written = WideCharToMultiByte(20932, 0, text.data(), count, bytes.data(), capacity, nullptr, nullptr);
    bytes.resize(static_cast<size_t>(written));
    return {bytes, loss != FALSE};
#else
    const wxCSConv converter("EUC-JP");
    LegacyEncoded result{{}, false};
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead));
        std::optional<std::string> converted;
        if (scalar >= 0xe000 && scalar < 0xe000 + 2 * PrivateUsePlaneSize) {
            const auto index = (scalar - 0xe000) % PrivateUsePlaneSize;
            const auto trail = (scalar - 0xe000) < PrivateUsePlaneSize ? 0xa1 : 0x21;
            converted = PackedBytes(((0xf5 + index / JisRowLength) << 8) | (trail + index % JisRowLength));
        } else if (const auto mapped = MappedValue(eucJpEncodeMappings, scalar); mapped.has_value())
            converted = PackedBytes(*mapped);
        else if (!(scalar >= 0x80 && scalar <= 0x9f) && scalar != 0xa5 && scalar != 0x203e && scalar != 0xff5e) {
            converted = FromWide(converter, ToWide(wxMBConvUTF8(), utf8.substr(offset, width)).value());
            // Preserve the original CP20932 JIS X 0212 output: no SS3 byte,
            // and a seven-bit trail. Generic EUC-JP writes an 8F-prefixed triple.
            if (converted.has_value() && converted->size() == 3 && (*converted)[0] == '\x8f') {
                converted->erase(0, 1);
                (*converted)[1] &= 0x7f;
            }
        }
        if (converted.has_value())
            result.bytes += *converted;
        else {
            result.loss = true;
            result.bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(width), '?');
        }
        offset += width;
    }
    return result;
#endif
}
