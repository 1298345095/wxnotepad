#include "document/encoding/single_byte_codec.h"
#include "UniConversion.h"
#include <wx/strconv.h>
#include <wx/string.h>
#include <array>
#include <algorithm>
#include <optional>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
#include "iso_byte_mappings.h"
#include "mac_byte_mappings.h"
// CP720 is absent from Linux iconv. This exact high-byte mapping is the
// pinned original application's all-256 Open capture (encoding_316), verified
// against Windows NLS. Low bytes retain their same-valued control/ASCII units.
constexpr std::array<char32_t, 128> dos720HighBytes = {{
    0x0080, 0x0081, 0x00e9, 0x00e2, 0x0084, 0x00e0, 0x0086, 0x00e7, 0x00ea, 0x00eb, 0x00e8, 0x00ef, 0x00ee,
    0x008d, 0x008e, 0x008f, 0x0090, 0x0651, 0x0652, 0x00f4, 0x00a4, 0x0640, 0x00fb, 0x00f9, 0x0621, 0x0622,
    0x0623, 0x0624, 0x00a3, 0x0625, 0x0626, 0x0627, 0x0628, 0x0629, 0x062a, 0x062b, 0x062c, 0x062d, 0x062e,
    0x062f, 0x0630, 0x0631, 0x0632, 0x0633, 0x0634, 0x0635, 0x00ab, 0x00bb, 0x2591, 0x2592, 0x2593, 0x2502,
    0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510, 0x2514,
    0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f, 0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550,
    0x256c, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c,
    0x2588, 0x2584, 0x258c, 0x2590, 0x2580, 0x0636, 0x0637, 0x0638, 0x0639, 0x063a, 0x0641, 0x00b5, 0x0642,
    0x0643, 0x0644, 0x0645, 0x0646, 0x0647, 0x0648, 0x0649, 0x064a, 0x2261, 0x064b, 0x064c, 0x064d, 0x064e,
    0x064f, 0x0650, 0x2248, 0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0,
}};
// Pinned original all-256 file captures preserve Windows' otherwise undefined
// positions. Linux iconv rejects these positions; use the observed mappings.
std::optional<char32_t> OriginalWindowsByte(unsigned page, unsigned value) {
    if (const auto mac = OriginalMacByte(page, value); mac.has_value()) return mac;
    if (const auto iso = OriginalIsoByte(page, value); iso.has_value()) return iso;
    if (page == 720) return value < 128 ? value : dos720HighBytes[value - 128];
    switch (page) {
    // Independently captured Windows EBCDIC positions differ from Linux iconv.
    case 870:
        if (value == 0xb0) return 0x02d9;
        break;
    case 875:
        if (value == 0x6a) return 0x007c;
        if (value == 0x74) return 0x00a0;
        if (value == 0xdd) return 0x0387;
        if (value == 0xdc || value == 0xe1 || value == 0xec || value == 0xed || value == 0xfc || value == 0xfd)
            return 0x001a;
        break;
    case 1026:
        if (value == 0x9d) return 0x00b8;
        if (value == 0xbc) return 0x00af;
        break;
    case 864:
        if (value == 0x25) return 0x25;
        if (value == 0x9b || value == 0x9c || value == 0x9f) return value;
        if (value == 0xa6 || value == 0xa7) return 0xf8be + value - 0xa6;
        if (value == 0xff) return 0xf8c0;
        break;
    case 869:
        if ((value >= 0x80 && value <= 0x85) || value == 0x87 || value == 0x93 || value == 0x94) return value;
        break;
    case 857:
        if (value == 0xd5) return 0xf8bb;
        if (value == 0xe7) return 0xf8bc;
        if (value == 0xf2) return 0xf8bd;
        break;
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
std::optional<char32_t> CapturedSingleByte(unsigned page, unsigned value) {
    // Original all-256 application captures establish these nominally
    // undefined Windows bytes as same-valued C1 controls. Unix iconv
    // rejects them (encoding_175 and encoding_303 fixtures).
    if ((page == 1252 && (value == 0x81 || value == 0x8d || value == 0x8f || value == 0x90 || value == 0x9d)) ||
        (page == 1250 && (value == 0x81 || value == 0x83 || value == 0x88 || value == 0x90 || value == 0x98)) ||
        (page == 1251 && value == 0x98))
        return value;
    if (const auto extended = IsoExtensionByte(page, value); extended.has_value()) return extended;
    return OriginalWindowsByte(page, value);
}
std::array<std::string, 256> MakeByteMappings(unsigned page) {
    std::array<std::string, 256> mappings;
#ifndef __WXMSW__
    const wxCSConv converter(page >= 28591 && page <= 28606 ? wxString::Format("ISO-8859-%u", page - 28590)
                             : page == 37                   ? wxString("IBM037")
                             : page == 20866                ? wxString("KOI8-R")
                             : page == 21866                ? wxString("KOI8-U")
                                                            : wxString::Format("CP%u", page));
#endif
    for (size_t value = 0; value < mappings.size(); ++value) {
        if (const auto original = CapturedSingleByte(page, static_cast<unsigned>(value)); original.has_value())
            mappings[value] = wxString(static_cast<wxUniChar>(*original)).utf8_string();
        else {
#ifdef __WXMSW__
            // wx's charset-name table omits most original DOS pages. Use the
            // pinned original's numeric NLS converter instead of an ANSI fallback.
            const char byte = static_cast<char>(value);
            wchar_t unit = 0;
            if (MultiByteToWideChar(page, 0, &byte, 1, &unit, 1) == 1)
                mappings[value] = wxString(static_cast<wxUniChar>(unit)).utf8_string();
#else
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
#endif
        }
    }
    return mappings;
}
const std::array<std::string, 256>& ByteMappings(FileEncoding encoding) {
    switch (encoding) {
    case FileEncoding::MacRoman: {
        static const auto mapping = MakeByteMappings(10000);
        return mapping;
    }
    case FileEncoding::MacLatin2: {
        static const auto mapping = MakeByteMappings(10029);
        return mapping;
    }
    case FileEncoding::MacArabic: {
        static const auto mapping = MakeByteMappings(10004);
        return mapping;
    }
    case FileEncoding::MacCroatian: {
        static const auto mapping = MakeByteMappings(10082);
        return mapping;
    }
    case FileEncoding::MacCyrillic: {
        static const auto mapping = MakeByteMappings(10007);
        return mapping;
    }
    case FileEncoding::MacGreek: {
        static const auto mapping = MakeByteMappings(10006);
        return mapping;
    }
    case FileEncoding::MacHebrew: {
        static const auto mapping = MakeByteMappings(10005);
        return mapping;
    }
    case FileEncoding::MacIcelandic: {
        static const auto mapping = MakeByteMappings(10079);
        return mapping;
    }
    case FileEncoding::MacThai: {
        static const auto mapping = MakeByteMappings(10021);
        return mapping;
    }
    case FileEncoding::MacTurkish: {
        static const auto mapping = MakeByteMappings(10081);
        return mapping;
    }
    case FileEncoding::MacRomanian: {
        static const auto mapping = MakeByteMappings(10010);
        return mapping;
    }
    case FileEncoding::MacUkrainian: {
        static const auto mapping = MakeByteMappings(10017);
        return mapping;
    }
    default:
        break;
    }
    static const auto windows1252 = MakeByteMappings(1252);
    static const auto dos437 = MakeByteMappings(437);
    static const auto dos850 = MakeByteMappings(850);
    static const auto dos858 = MakeByteMappings(858);
    static const auto dos852 = MakeByteMappings(852);
    static const auto dos720 = MakeByteMappings(720);
    static const auto dos864 = MakeByteMappings(864);
    static const auto dos775 = MakeByteMappings(775);
    static const auto dos855 = MakeByteMappings(855);
    static const auto dos866 = MakeByteMappings(866);
    static const auto dos863 = MakeByteMappings(863);
    static const auto dos737 = MakeByteMappings(737);
    static const auto dos869 = MakeByteMappings(869);
    static const auto dos862 = MakeByteMappings(862);
    static const auto dos861 = MakeByteMappings(861);
    static const auto dos865 = MakeByteMappings(865);
    static const auto dos860 = MakeByteMappings(860);
    static const auto dos857 = MakeByteMappings(857);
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
    static const auto ebcdic37 = MakeByteMappings(37);
    static const auto ebcdic1140 = MakeByteMappings(1140);
    static const auto ebcdic500 = MakeByteMappings(500);
    static const auto ebcdic870 = MakeByteMappings(870);
    static const auto ebcdic875 = MakeByteMappings(875);
    static const auto ebcdic1026 = MakeByteMappings(1026);
    static const auto iso8859_1 = MakeByteMappings(28591);
    static const auto iso8859_15 = MakeByteMappings(28605);
    using enum FileEncoding;
    switch (encoding) {
    case Dos850:
        return dos850;
    case Dos858:
        return dos858;
    case Dos852:
        return dos852;
    case Dos720:
        return dos720;
    case Dos864:
        return dos864;
    case Dos775:
        return dos775;
    case Dos855:
        return dos855;
    case Dos866:
        return dos866;
    case Dos863:
        return dos863;
    case Dos737:
        return dos737;
    case Dos869:
        return dos869;
    case Dos862:
        return dos862;
    case Dos861:
        return dos861;
    case Dos865:
        return dos865;
    case Dos860:
        return dos860;
    case Dos857:
        return dos857;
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
    case Ebcdic37:
        return ebcdic37;
    case Ebcdic1140:
        return ebcdic1140;
    case Ebcdic500:
        return ebcdic500;
    case Ebcdic870:
        return ebcdic870;
    case Ebcdic875:
        return ebcdic875;
    case Ebcdic1026:
        return ebcdic1026;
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
           encoding == Windows874 || encoding == Dos850 || encoding == Dos858 || encoding == Dos852 ||
           encoding == Dos720 || encoding == Dos864 || encoding == Dos775 || encoding == Dos855 || encoding == Dos866 ||
           encoding == Dos863 || encoding == Dos737 || encoding == Dos869 || encoding == Dos862 || encoding == Dos861 ||
           encoding == Dos865 || encoding == Dos860 || encoding == Dos857 || encoding == Iso8859_2 ||
           encoding == Iso8859_3 || encoding == Iso8859_4 || encoding == Iso8859_5 || encoding == Iso8859_6 ||
           encoding == Iso8859_7 || encoding == Iso8859_8 || encoding == Iso8859_9 || encoding == Iso8859_10 ||
           encoding == Iso8859_13 || encoding == Iso8859_14 || encoding == Iso8859_16 || encoding == Iso8859_6I ||
           encoding == Iso8859_8I || encoding == Koi8R || encoding == Koi8U || encoding == MacRoman ||
           encoding == MacLatin2 || encoding == MacArabic || encoding == MacCroatian || encoding == MacCyrillic ||
           encoding == MacGreek || encoding == MacHebrew || encoding == MacIcelandic || encoding == MacThai ||
           encoding == MacTurkish || encoding == MacRomanian || encoding == MacUkrainian || encoding == Ebcdic37 ||
           encoding == Ebcdic1140 || encoding == Ebcdic500 || encoding == Ebcdic870 || encoding == Ebcdic875 ||
           encoding == Ebcdic1026;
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
    // Original Save substitutes the destination's question-mark byte:
    // ASCII-compatible pages use 3F, while EBCDIC uses 6F.
    const auto replacement = static_cast<char>(std::find(mappings.begin(), mappings.end(), "?") - mappings.begin());
    LegacyEncoded result{{}, false};
    for (size_t offset = 0; offset < utf8.size();) {
        const auto* lead = reinterpret_cast<const unsigned char*>(utf8.data() + offset);
        const auto length = Scintilla::Internal::UTF8BytesOfLead(*lead);
        const auto found = std::find(mappings.begin(), mappings.end(), utf8.substr(offset, length));
        if (found != mappings.end())
            result.bytes +=
                static_cast<char>(OriginalMacSaveByte(encoding, static_cast<unsigned>(found - mappings.begin())));
        else {
            result.loss = true;
            result.bytes.append(Scintilla::Internal::UTF16LengthFromUTF8ByteCount(length), replacement);
        }
        offset += length;
    }
    return result;
}
