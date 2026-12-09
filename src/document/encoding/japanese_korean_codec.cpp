// Original Notepad4 89b8b36 EditLoadFile/EditSaveFile conversion boundaries.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "document/encoding/japanese_korean_codec.h"
#include "document/encoding/korean_multibyte_codec.h"
#include "document/encoding/wx_conversion.h"
#include "UniConversion.h"
#include <wx/strconv.h>

namespace {
#ifndef __WXMSW__
const wxCSConv& JapaneseKoreanConverter(bool japanese) {
    // Decode is also used by each encoded scalar's roundtrip check.
    static thread_local const wxCSConv cp932("CP932");
    static thread_local const wxCSConv cp949("CP949");
    return japanese ? cp932 : cp949;
}
constexpr unsigned KoreanPuaRowLength = 94;
// Differences measured against Windows' pinned-original conversion APIs for
// every single/two-byte input and every BMP scalar. See docs/encoding.md.
std::optional<wchar_t> CompatibilityDecode(std::string_view bytes, bool japanese, bool strict) {
    const auto lead = static_cast<unsigned char>(bytes[0]);
    if (bytes.size() == 1) {
        if (lead == 0x80) return wchar_t{0x80};
        if (!strict) {
            if (japanese && lead == 0xa0) return wchar_t{0xf8f0};
            if (japanese && lead >= 0xfd) return static_cast<wchar_t>(0xf8f1 + lead - 0xfd);
            if (!japanese && lead == 0xff) return wchar_t{0xf8f7};
        }
    } else if (!japanese) {
        const auto trail = static_cast<unsigned char>(bytes[1]);
        if ((lead == 0xc9 || lead == 0xfe) && trail >= 0xa1 && trail <= 0xfe)
            return static_cast<wchar_t>(0xe000 + (lead == 0xfe ? KoreanPuaRowLength : 0) + trail - 0xa1);
    }
    return std::nullopt;
}
std::optional<std::string> CompatibilityEncode(unsigned scalar, bool japanese) {
    if (scalar == 0x80) return std::string(1, '\x80');
    if (japanese) {
        if (scalar == 0xf8f0) return std::string(1, '\xa0');
        if (scalar >= 0xf8f1 && scalar <= 0xf8f3) return std::string(1, static_cast<char>(0xfd + scalar - 0xf8f1));
    } else {
        if (scalar == 0xf8f7) return std::string(1, '\xff');
        if (scalar >= 0xe000 && scalar < 0xe000 + 2 * KoreanPuaRowLength) {
            const auto offset = scalar - 0xe000;
            return std::string{static_cast<char>(offset < KoreanPuaRowLength ? 0xc9 : 0xfe),
                               static_cast<char>(0xa1 + offset % KoreanPuaRowLength)};
        }
    }
    return std::nullopt;
}
#endif
} // namespace

std::optional<std::string> DecodeJapaneseKorean(std::string_view bytes, FileEncoding encoding, bool strict) {
    if (encoding == FileEncoding::EucKr || encoding == FileEncoding::Johab)
        return DecodeKoreanMultibyte(bytes, encoding, strict);
    using namespace EncodingConversion;
    const bool japanese = encoding == FileEncoding::Windows932;
#ifdef __WXMSW__
    return DecodeWindowsCodePage(bytes, japanese ? 932 : 949, strict);
#else
    const auto& converter = JapaneseKoreanConverter(japanese);
    std::wstring text;
    for (size_t offset = 0; offset < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[offset]);
        const bool dbcs = japanese ? ((lead >= 0x81 && lead <= 0x9f) || (lead >= 0xe0 && lead <= 0xfc))
                                   : (lead >= 0x81 && lead <= 0xfe);
        // Windows consumes malformed DBCS pairs together, retaining a NUL.
        const size_t width = dbcs && offset + 1 < bytes.size() && bytes[offset + 1] != '\0' ? 2 : 1;
        const auto piece = bytes.substr(offset, width);
        if (const auto compatible = CompatibilityDecode(piece, japanese, strict); compatible.has_value())
            text += *compatible;
        else if (const auto converted = ToWide(converter, piece))
            text += *converted;
        else if (strict)
            return std::nullopt;
        else
            text += japanese ? L'\u30fb' : L'?';
        offset += width;
    }
    return FromWide(wxMBConvUTF8(), text);
#endif
}

LegacyEncoded EncodeJapaneseKorean(std::string_view utf8, FileEncoding encoding) {
    if (encoding == FileEncoding::EucKr || encoding == FileEncoding::Johab)
        return EncodeKoreanMultibyte(utf8, encoding);
    using namespace EncodingConversion;
    const bool japanese = encoding == FileEncoding::Windows932;
#ifdef __WXMSW__
    return EncodeWindowsNoBestFit(utf8, japanese ? 932 : 949);
#else
    // DocumentSession validates UTF-8 before reaching legacy encoders.
    if (ToWide(wxMBConvUTF8(), utf8).value().empty()) return {{}, false};
    const auto& converter = JapaneseKoreanConverter(japanese);
    LegacyEncoded result{{}, false};
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto width = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto scalar = utf8.substr(offset, width);
        auto converted =
            CompatibilityEncode(static_cast<unsigned>(Scintilla::Internal::UnicodeFromUTF8(lead)), japanese);
        if (!converted) converted = FromWide(converter, ToWide(wxMBConvUTF8(), scalar).value());
        if (converted && DecodeJapaneseKorean(*converted, encoding) == scalar)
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
