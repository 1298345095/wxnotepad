#include "document/encoding/single_byte_codec.h"
#include "UniConversion.h"
#include <wx/strconv.h>
#include <wx/string.h>
#include <array>
#include <algorithm>
#include <optional>

namespace {
#include "iso_byte_mappings.h"
// Pinned original all-256 file captures preserve Windows' otherwise undefined
// positions. Linux iconv rejects these positions; use the observed mappings.
std::optional<char32_t> OriginalWindowsByte(unsigned page, unsigned value) {
    if (const auto iso = OriginalIsoByte(page, value)) return iso;
    switch (page) {
    case 1253:
        if (value == 0xaa) return 0xf8f9;
        if (value == 0xd2) return 0xf8fa;
        if (value == 0xff) return 0xf8fb;
        break;
    case 1255:
        if (value == 0xca) return 0x05ba;
        if (value >= 0xd9 && value <= 0xdf) return 0xf88d + value - 0xd9;
        if (value == 0xfb || value == 0xfc) return 0xf894 + value - 0xfb;
        if (value == 0xff) return 0xf896;
        break;
    case 1257:
        if (value == 0xa1) return 0xf8fc;
        if (value == 0xa5) return 0xf8fd;
        break;
    case 874:
        if (value >= 0xdb && value <= 0xde) return 0xf8c1 + value - 0xdb;
        if (value >= 0xfc && value <= 0xff) return 0xf8c5 + value - 0xfc;
        break;
    }
    return std::nullopt;
}
std::array<std::string, 256> MakeByteMappings(unsigned page) {
    std::array<std::string, 256> mappings;
    const wxCSConv converter(page >= 28591 && page <= 28606 ? wxString::Format("ISO-8859-%u", page - 28590)
                             : page == 20866                ? wxString("KOI8-R")
                             : page == 21866                ? wxString("KOI8-U")
                                                            : wxString::Format("CP%u", page));
    for (size_t value = 0; value < mappings.size(); ++value) {
        // Original all-256 application captures establish these nominally
        // undefined Windows bytes as same-valued C1 controls. Unix iconv
        // rejects them (encoding_175 and encoding_303 fixtures).
        if ((page == 1252 && (value == 0x81 || value == 0x8d || value == 0x8f || value == 0x90 || value == 0x9d)) ||
            (page == 1250 && (value == 0x81 || value == 0x83 || value == 0x88 || value == 0x90 || value == 0x98)) ||
            (page == 1251 && value == 0x98))
            mappings[value] = wxString(static_cast<wxUniChar>(value)).utf8_string();
        else if (const auto extended = IsoExtensionByte(page, value))
            mappings[value] = wxString(static_cast<wxUniChar>(*extended)).utf8_string();
        else if (const auto original = OriginalWindowsByte(page, value))
            mappings[value] = wxString(static_cast<wxUniChar>(*original)).utf8_string();
        else {
            // iconv can buffer a CP1255 base character until the next input.
            // Include a NUL sentinel in both wxString conversion passes, then
            // remove only that sentinel (an original NUL remains intact).
            const char terminated[] = {static_cast<char>(value), '\0'};
            auto decoded = wxString(terminated, converter, sizeof(terminated));
            if (!decoded.empty()) decoded.RemoveLast();
            mappings[value] = decoded.utf8_string();
            if (mappings[value].empty() && value >= 0x80 && value <= 0x9f &&
                ((page >= 1253 && page <= 1258) || page == 874))
                mappings[value] = wxString(static_cast<wxUniChar>(value)).utf8_string();
        }
    }
    return mappings;
}
const std::array<std::string, 256>& ByteMappings(FileEncoding encoding) {
    static const auto windows1252 = MakeByteMappings(1252);
    static const auto dos437 = MakeByteMappings(437);
    static const auto windows1250 = MakeByteMappings(1250);
    static const auto windows1251 = MakeByteMappings(1251);
    static const auto windows1253 = MakeByteMappings(1253);
    static const auto windows1254 = MakeByteMappings(1254);
    static const auto windows1255 = MakeByteMappings(1255);
    static const auto windows1256 = MakeByteMappings(1256);
    static const auto windows1257 = MakeByteMappings(1257);
    static const auto windows1258 = MakeByteMappings(1258);
    static const auto windows874 = MakeByteMappings(874);
    static const auto iso8859_2 = MakeByteMappings(28592);
    static const auto iso8859_3 = MakeByteMappings(28593);
    static const auto iso8859_4 = MakeByteMappings(28594);
    static const auto iso8859_5 = MakeByteMappings(28595);
    static const auto iso8859_6 = MakeByteMappings(28596);
    static const auto iso8859_7 = MakeByteMappings(28597);
    static const auto iso8859_8 = MakeByteMappings(28598);
    static const auto iso8859_9 = MakeByteMappings(28599);
    static const auto iso8859_10 = MakeByteMappings(28600);
    static const auto iso8859_13 = MakeByteMappings(28603);
    static const auto iso8859_14 = MakeByteMappings(28604);
    static const auto iso8859_16 = MakeByteMappings(28606);
    static const auto koi8r = MakeByteMappings(20866);
    static const auto koi8u = MakeByteMappings(21866);
    static const auto iso8859_1 = MakeByteMappings(28591);
    static const auto iso8859_15 = MakeByteMappings(28605);
    using enum FileEncoding;
    switch (encoding) {
    case Windows1250:
        return windows1250;
    case Windows1251:
        return windows1251;
    case Windows1253:
        return windows1253;
    case Windows1254:
        return windows1254;
    case Windows1255:
        return windows1255;
    case Windows1256:
        return windows1256;
    case Windows1257:
        return windows1257;
    case Windows1258:
        return windows1258;
    case Windows874:
        return windows874;
    case Iso8859_2:
        return iso8859_2;
    case Iso8859_3:
        return iso8859_3;
    case Iso8859_4:
        return iso8859_4;
    case Iso8859_5:
        return iso8859_5;
    case Iso8859_6:
    case Iso8859_6I:
        return iso8859_6;
    case Iso8859_7:
        return iso8859_7;
    case Iso8859_8:
    case Iso8859_8I:
        return iso8859_8;
    case Iso8859_9:
        return iso8859_9;
    case Iso8859_10:
        return iso8859_10;
    case Iso8859_13:
        return iso8859_13;
    case Iso8859_14:
        return iso8859_14;
    case Iso8859_16:
        return iso8859_16;
    case Koi8R:
        return koi8r;
    case Koi8U:
        return koi8u;
    case Iso8859_1:
        return iso8859_1;
    case Iso8859_15:
        return iso8859_15;
    case Windows1252:
        return windows1252;
    default:
        return dos437;
    }
}
} // namespace

bool IsSingleByteEncoding(FileEncoding encoding) {
    using enum FileEncoding;
    return encoding == Windows1250 || encoding == Windows1251 || encoding == Windows1252 || encoding == Dos437 ||
           encoding == Iso8859_1 || encoding == Iso8859_15 || encoding == Windows1253 || encoding == Windows1254 ||
           encoding == Windows1255 || encoding == Windows1256 || encoding == Windows1257 || encoding == Windows1258 ||
           encoding == Windows874 || encoding == Iso8859_2 || encoding == Iso8859_3 || encoding == Iso8859_4 ||
           encoding == Iso8859_5 || encoding == Iso8859_6 || encoding == Iso8859_7 || encoding == Iso8859_8 ||
           encoding == Iso8859_9 || encoding == Iso8859_10 || encoding == Iso8859_13 || encoding == Iso8859_14 ||
           encoding == Iso8859_16 || encoding == Iso8859_6I || encoding == Iso8859_8I || encoding == Koi8R ||
           encoding == Koi8U;
}

std::string DecodeSingleByte(std::string_view bytes, FileEncoding encoding) {
    const auto& mappings = ByteMappings(encoding);
    std::string result;
    for (const unsigned char byte : bytes)
        result += mappings[byte];
    return result;
}

LegacyEncoded EncodeSingleByte(std::string_view utf8, FileEncoding encoding) {
    // Adapt original EditSaveFile's WC_NO_BEST_FIT_CHARS and substitution per
    // UTF-16 code unit. wx/iconv best-fit and undefined-byte behavior differ;
    // inverting the measured decode mapping preserves the original repertoire.
    const auto& mappings = ByteMappings(encoding);
    LegacyEncoded result{{}, false};
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto length = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto found = std::find(mappings.begin(), mappings.end(), utf8.substr(offset, length));
        if (found != mappings.end())
            result.bytes += static_cast<char>(found - mappings.begin());
        else {
            result.loss = true;
            result.bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(length), '?');
        }
        offset += length;
    }
    return result;
}
