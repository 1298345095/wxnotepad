// Decision order, catalog and file-variable rules adapted from Notepad4
// 89b8b36, src/EditEncoding.cpp and src/Edit.cpp. See licenses/Notepad4.txt.
#include <array>
#include "document/encoding/encoding_detection.h"
#include "document/file_variables.h"
#include "document/encoding/gbk_codec.h"
#include "document/encoding/chinese_codec.h"
#include "document/encoding/japanese_korean_codec.h"
#include "document/encoding/euc_jp_codec.h"
#include "document/encoding/mac_cjk_codec.h"
#include "document/encoding/utf16_codec.h"
#include "editor/ascii_character.h"
#include <wx/filename.h>
#include <wx/intl.h>
#include <wx/strconv.h>
#include <algorithm>
#include <bit>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
#include "iso_byte_mappings.h"
#include "mac_byte_mappings.h"
// Original Edit.h catalog indices. These differ from the persisted INI order.
enum OriginalEncodingIndex {
    CPI_NONE = -1,
    CPI_DEFAULT = 0,
    CPI_OEM = 1,
    CPI_UNICODEBOM = 2,
    CPI_UNICODEBEBOM = 3,
    CPI_UNICODE = 4,
    CPI_UNICODEBE = 5,
    CPI_UTF8 = 6,
    CPI_UTF8SIGN = 7,
    CPI_UTF7 = 8,
};

constexpr bool IsUnicodeIndex(int index) {
    return index >= CPI_UNICODEBOM && index <= CPI_UNICODEBE;
}

struct OriginalEncoding {
    unsigned codePage;
    bool legacy;
    std::string_view names;
};
#include "original_encoding_catalog.h"

// Supported codecs share identity and names; the full original catalog above
// also retains aliases and persisted values for unsupported codecs.
// Retain the original positions in the Reload With Encoding list.
constexpr auto reloadEncodings = std::to_array<FileEncodingInfo>({
    {FileEncoding::Utf8, CodecFamily::Unicode, 65001, "UTF-8", "UTF-8"},
    {FileEncoding::Utf16Le, CodecFamily::Unicode, 1200, "UTF-16LE", "UTF-16LE"},
    {FileEncoding::Gbk, CodecFamily::Gbk, 936, "GBK (CP936)", "CP936"},
    {FileEncoding::Utf16Be, CodecFamily::Unicode, 1201, "UTF-16BE", "UTF-16BE"},
    {FileEncoding::Gb18030, CodecFamily::Chinese, 54936, "GB18030 (CP54936)", "CP54936"},
    {FileEncoding::Big5, CodecFamily::Chinese, 950, "Big5 (CP950)", "CP950"},
    {FileEncoding::Windows1252, CodecFamily::SingleByte, 1252, "Windows-1252", "CP1252"},
    {FileEncoding::Dos437, CodecFamily::SingleByte, 437, "DOS-437", "CP437"},
    {FileEncoding::Windows932, CodecFamily::JapaneseKorean, 932, "Shift-JIS (CP932)", "CP932"},
    {FileEncoding::EucJp, CodecFamily::EucJp, 20932, "EUC-JP (CP20932)", "CP20932"},
    {FileEncoding::Windows949, CodecFamily::JapaneseKorean, 949, "Windows-949 (UHC)", "CP949"},
    {FileEncoding::Johab, CodecFamily::JapaneseKorean, 1361, "Johab", "CP1361"},
    {FileEncoding::EucKr, CodecFamily::JapaneseKorean, 51949, "EUC-KR", "CP51949"},
    {FileEncoding::Windows1250, CodecFamily::SingleByte, 1250, "Windows-1250", "CP1250"},
    {FileEncoding::Windows1251, CodecFamily::SingleByte, 1251, "Windows-1251", "CP1251"},
    {FileEncoding::Iso8859_1, CodecFamily::SingleByte, 28591, "ISO 8859-1", "CP28591"},
    {FileEncoding::Iso8859_15, CodecFamily::SingleByte, 28605, "ISO 8859-15", "CP28605"},
    {FileEncoding::Windows1253, CodecFamily::SingleByte, 1253, "Windows-1253", "CP1253"},
    {FileEncoding::Windows1254, CodecFamily::SingleByte, 1254, "Windows-1254", "CP1254"},
    {FileEncoding::Windows1255, CodecFamily::SingleByte, 1255, "Windows-1255", "CP1255"},
    {FileEncoding::Windows1256, CodecFamily::SingleByte, 1256, "Windows-1256", "CP1256"},
    {FileEncoding::Windows1257, CodecFamily::SingleByte, 1257, "Windows-1257", "CP1257"},
    {FileEncoding::Windows1258, CodecFamily::SingleByte, 1258, "Windows-1258", "CP1258"},
    {FileEncoding::Windows874, CodecFamily::SingleByte, 874, "TIS-620", "CP874"},
    {FileEncoding::Dos850, CodecFamily::SingleByte, 850, "DOS-850", "CP850"},
    {FileEncoding::Dos858, CodecFamily::SingleByte, 858, "DOS-858", "CP858"},
    {FileEncoding::Dos852, CodecFamily::SingleByte, 852, "DOS-852", "CP852"},
    {FileEncoding::Dos720, CodecFamily::SingleByte, 720, "DOS-720", "CP720"},
    {FileEncoding::Dos864, CodecFamily::SingleByte, 864, "OEM Arabic", "CP864"},
    {FileEncoding::Dos775, CodecFamily::SingleByte, 775, "DOS-775", "CP775"},
    {FileEncoding::Dos855, CodecFamily::SingleByte, 855, "OEM Cyrillic", "CP855"},
    {FileEncoding::Dos866, CodecFamily::SingleByte, 866, "DOS-866", "CP866"},
    {FileEncoding::Dos863, CodecFamily::SingleByte, 863, "DOS-863", "CP863"},
    {FileEncoding::Dos737, CodecFamily::SingleByte, 737, "DOS-737", "CP737"},
    {FileEncoding::Dos869, CodecFamily::SingleByte, 869, "DOS-869", "CP869"},
    {FileEncoding::Dos862, CodecFamily::SingleByte, 862, "DOS-862", "CP862"},
    {FileEncoding::Dos861, CodecFamily::SingleByte, 861, "DOS-861", "CP861"},
    {FileEncoding::Dos865, CodecFamily::SingleByte, 865, "DOS-865", "CP865"},
    {FileEncoding::Dos860, CodecFamily::SingleByte, 860, "DOS-860", "CP860"},
    {FileEncoding::Dos857, CodecFamily::SingleByte, 857, "DOS-857", "CP857"},
    {FileEncoding::Iso8859_2, CodecFamily::SingleByte, 28592, "ISO 8859-2", "CP28592"},
    {FileEncoding::Iso8859_3, CodecFamily::SingleByte, 28593, "ISO 8859-3", "CP28593"},
    {FileEncoding::Iso8859_4, CodecFamily::SingleByte, 28594, "ISO 8859-4", "CP28594"},
    {FileEncoding::Iso8859_5, CodecFamily::SingleByte, 28595, "ISO 8859-5", "CP28595"},
    {FileEncoding::Iso8859_6, CodecFamily::SingleByte, 28596, "ISO 8859-6", "CP28596"},
    {FileEncoding::Iso8859_7, CodecFamily::SingleByte, 28597, "ISO 8859-7", "CP28597"},
    {FileEncoding::Iso8859_8, CodecFamily::SingleByte, 28598, "ISO 8859-8", "CP28598"},
    {FileEncoding::Iso8859_9, CodecFamily::SingleByte, 28599, "ISO 8859-9", "CP28599"},
    {FileEncoding::Iso8859_10, CodecFamily::SingleByte, 28600, "ISO 8859-10", "CP28600"},
    {FileEncoding::Iso8859_13, CodecFamily::SingleByte, 28603, "ISO 8859-13", "CP28603"},
    {FileEncoding::Iso8859_14, CodecFamily::SingleByte, 28604, "ISO 8859-14", "CP28604"},
    {FileEncoding::Iso8859_16, CodecFamily::SingleByte, 28606, "ISO 8859-16", "CP28606"},
    {FileEncoding::Iso8859_6I, CodecFamily::SingleByte, 38596, "ISO 8859-6-I", "CP38596"},
    {FileEncoding::Iso8859_8I, CodecFamily::SingleByte, 38598, "ISO 8859-8-I", "CP38598"},
    {FileEncoding::Koi8R, CodecFamily::SingleByte, 20866, "KOI8-R", "CP20866"},
    {FileEncoding::Koi8U, CodecFamily::SingleByte, 21866, "KOI8-U", "CP21866"},
    {FileEncoding::MacRoman, CodecFamily::SingleByte, 10000, "Mac Roman", "CP10000"},
    {FileEncoding::MacLatin2, CodecFamily::SingleByte, 10029, "Mac Latin-2", "CP10029"},
    {FileEncoding::MacArabic, CodecFamily::SingleByte, 10004, "Mac Arabic", "CP10004"},
    {FileEncoding::MacCroatian, CodecFamily::SingleByte, 10082, "Mac Croatian", "CP10082"},
    {FileEncoding::MacCyrillic, CodecFamily::SingleByte, 10007, "Mac Cyrillic", "CP10007"},
    {FileEncoding::MacGreek, CodecFamily::SingleByte, 10006, "Mac Greek", "CP10006"},
    {FileEncoding::MacHebrew, CodecFamily::SingleByte, 10005, "Mac Hebrew", "CP10005"},
    {FileEncoding::MacIcelandic, CodecFamily::SingleByte, 10079, "Mac Icelandic", "CP10079"},
    {FileEncoding::MacThai, CodecFamily::SingleByte, 10021, "Mac Thai", "CP10021"},
    {FileEncoding::MacTurkish, CodecFamily::SingleByte, 10081, "Mac Turkish", "CP10081"},
    {FileEncoding::MacRomanian, CodecFamily::SingleByte, 10010, "Mac Romanian", "CP10010"},
    {FileEncoding::MacUkrainian, CodecFamily::SingleByte, 10017, "Mac Ukrainian", "CP10017"},
    {FileEncoding::Ebcdic37, CodecFamily::SingleByte, 37, "EBCDIC (US-Canada)", "CP37"},
    {FileEncoding::Ebcdic1140, CodecFamily::SingleByte, 1140, "EBCDIC (US-Canada Euro)", "CP1140"},
    {FileEncoding::Ebcdic500, CodecFamily::SingleByte, 500, "EBCDIC (Intl.)", "CP500"},
    {FileEncoding::Ebcdic870, CodecFamily::SingleByte, 870, "EBCDIC (Latin-2)", "CP870"},
    {FileEncoding::Ebcdic875, CodecFamily::SingleByte, 875, "EBCDIC (Greek)", "CP875"},
    {FileEncoding::Ebcdic1026, CodecFamily::SingleByte, 1026, "EBCDIC (Latin-5)", "CP1026"},
    {FileEncoding::MacChineseSimplified, CodecFamily::MacCjk, 10008, "Mac GB-2312", "CP10008"},
    {FileEncoding::MacChineseTraditional, CodecFamily::MacCjk, 10002, "Mac Big5", "CP10002"},
    {FileEncoding::MacJapanese, CodecFamily::MacCjk, 10001, "Mac Japanese", "CP10001"},
    {FileEncoding::MacKorean, CodecFamily::MacCjk, 10003, "Mac Korean", "CP10003"},
    {FileEncoding::ChineseCns, CodecFamily::Chinese, 20000, "CNS (CP20000)", "CP20000"},
    {FileEncoding::Utf7, CodecFamily::Utf7, 65000, "UTF-7", "CP65000"},
    {FileEncoding::Hz, CodecFamily::Hz, 52936, "HZ-GB2312", "CP52936"},
    {FileEncoding::Iso2022Jp, CodecFamily::Iso2022Jp, 50220, "ISO-2022-JP", "CP50220"},
    {FileEncoding::CsIso2022Jp, CodecFamily::Iso2022Jp, 50221, "CS ISO-2022-JP", "CP50221"},
    {FileEncoding::Iso2022JpSosi, CodecFamily::Iso2022Jp, 50222, "ISO-2022-JP SO/SI", "CP50222"},
    {FileEncoding::Iso2022Kr, CodecFamily::Iso2022KrCn, 50225, "ISO-2022-KR", "CP50225"},
    {FileEncoding::Iso2022CnSimplified, CodecFamily::Iso2022KrCn, 50227, "ISO-2022-CN(S)", "CP50227"},
    {FileEncoding::Iso2022CnTraditional, CodecFamily::Iso2022KrCn, 50229, "ISO-2022-CN(T)", "CP50229"},
});
static_assert(reloadEncodings.size() == static_cast<size_t>(FileEncoding::Count));
constexpr auto encodingIndex = [] {
    std::array<size_t, reloadEncodings.size()> index{};
    for (size_t i = 0; i < reloadEncodings.size(); ++i)
        index[static_cast<size_t>(reloadEncodings[i].encoding)] = i;
    return index;
}();
static_assert([] {
    for (size_t id = 0; id < encodingIndex.size(); ++id) {
        if (static_cast<size_t>(reloadEncodings[encodingIndex[id]].encoding) != id) return false;
    }
    return true;
}());

int CodePageIndex(unsigned page) {
    for (size_t index = CPI_UTF8; index < std::size(catalog); ++index) {
        if (catalog[index].codePage == page) return static_cast<int>(index);
    }
    return CPI_NONE;
}

int MatchEncoding(std::string_view name) {
    std::string normalized = ",";
    for (const unsigned char ch : name) {
        if (ch != '-' && ch != '_') normalized += static_cast<char>(Ascii::Lower(ch));
    }
    normalized += ',';
    for (size_t index = 0; index < std::size(catalog); ++index) {
        if (catalog[index].names.find(normalized) != std::string_view::npos) return static_cast<int>(index);
    }
    return CPI_NONE;
}

unsigned NativeCodePage() {
#ifdef __WXMSW__
    return GetACP();
#else
    const auto name = wxLocale::GetSystemEncodingName().utf8_string();
    const int index = MatchEncoding(name);
    return index >= 0 ? catalog[index].codePage : 0;
#endif
}

unsigned OemCodePage(unsigned native) {
#ifdef __WXMSW__
    (void)native;
    UINT page = GetOEMCP();
    if (page == CP_UTF8) {
        // Same numeric locale input as original GetLegacyOEMCP.
        constexpr LCTYPE legacyOem = 0x00000999;
        GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, legacyOem | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&page),
                        sizeof(page) / sizeof(WCHAR));
    }
    return page;
#else
    return native;
#endif
}

unsigned LegacyCodePage(unsigned native) {
#ifdef __WXMSW__
    UINT page = native;
    if (page == CP_UTF8) {
        // LOCALE_IUSEUTF8LEGACYACP, used by pinned GetLegacyACP.
        constexpr LCTYPE legacyAnsi = 0x00000666;
        GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, legacyAnsi | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&page),
                        sizeof(page) / sizeof(WCHAR));
    }
    return page;
#else
    return native;
#endif
}

int DefaultEncoding(int value) {
    constexpr auto mapping = std::to_array<int>({CPI_DEFAULT, CPI_UNICODEBOM, CPI_UNICODEBEBOM, CPI_UTF8, CPI_UTF8SIGN,
                                                 CPI_OEM, CPI_UNICODE, CPI_UNICODEBE, CPI_UTF7});
    if (value < 0) return CPI_UTF8;
    if (value < static_cast<int>(std::size(mapping))) return mapping[value];
    const int index = CodePageIndex(static_cast<unsigned>(value));
    return index < 0 ? CPI_DEFAULT : index;
}

int EncodingIndex(FileEncoding encoding) {
    if (encoding == FileEncoding::Utf16Le) return CPI_UNICODE;
    if (encoding == FileEncoding::Utf16Be) return CPI_UNICODEBE;
    return CodePageIndex(FindFileEncodingInfo(encoding).codePage);
}

int EncodingIndex(const EncodingChoice& choice) {
    using enum FileEncoding;
    if (choice.systemDefault) return CPI_DEFAULT;
    if (choice.systemOem) return CPI_OEM;
    if (choice.bom && choice.encoding == Utf16Le) return CPI_UNICODEBOM;
    if (choice.bom && choice.encoding == Utf16Be) return CPI_UNICODEBEBOM;
    if (choice.bom && choice.encoding == Utf8) return CPI_UTF8SIGN;
    return EncodingIndex(choice.encoding);
}

int PersistedEncodingSetting(int index) {
    if (index == CPI_UTF8) return CPI_NONE; // Original global UTF-8 default is omitted on Save.
    // Persisted INI values, indexed by the original catalog order.
    constexpr auto mapping = std::to_array<int>({0, 5, 1, 2, 6, 7, 3, 4, 8});
    return index < static_cast<int>(std::size(mapping)) ? mapping[index] : static_cast<int>(catalog[index].codePage);
}

bool ValidMacSingleByte(unsigned page, std::string_view bytes) {
    constexpr char32_t PrivateUseStart = 0xe000;
    constexpr char32_t PrivateUseEnd = 0xf8ff;
    return std::none_of(bytes.begin(), bytes.end(), [page](unsigned char value) {
        const auto mapped = *OriginalMacByte(page, value);
        return mapped >= PrivateUseStart && mapped <= PrivateUseEnd;
    });
}
bool AcceptsEveryLegacyByte(unsigned page) {
    constexpr std::array pages = {874U, 437U, 20866U, 21866U, 850U, 858U, 852U, 720U, 864U,  775U, 855U, 866U, 863U,
                                  737U, 869U, 862U,   861U,   865U, 860U, 857U, 37U,  1140U, 500U, 870U, 875U, 1026U};
    return (page >= 1250 && page <= 1258) || std::ranges::find(pages, page) != pages.end();
}
std::optional<FileEncoding> MacCjkEncoding(unsigned page) {
    for (const auto encoding : {FileEncoding::MacChineseSimplified, FileEncoding::MacChineseTraditional,
                                FileEncoding::MacJapanese, FileEncoding::MacKorean}) {
        if (FindFileEncodingInfo(encoding).codePage == page) return encoding;
    }
    return std::nullopt;
}
bool ValidLegacy(unsigned page, std::string_view bytes) {
    // Original strict weak/default/declaration validation rejects Macintosh
    // private-use slots, while explicit Open retains the captured mappings.
    if (OriginalMacByte(page, 0).has_value()) return ValidMacSingleByte(page, bytes);
    // Explicit ISO decoding retains undefined positions, but original strict
    // weak/default/declaration validation rejects those positions.
    if ((page >= 28591 && page <= 28606) || page == 38596 || page == 38598) {
        return std::none_of(bytes.begin(), bytes.end(),
                            [page](unsigned char value) { return OriginalIsoUndefinedByte(page, value).has_value(); });
    }
    if (AcceptsEveryLegacyByte(page)) return true;
    if (page == 936) return DecodeGbk(bytes).has_value();
    if (page == 20932) return DecodeEucJp(bytes, true).has_value();
    if (const auto encoding = MacCjkEncoding(page)) return DecodeMacCjk(bytes, *encoding, true).has_value();
    if (page == 932 || page == 949)
        return DecodeJapaneseKorean(bytes, page == 932 ? FileEncoding::Windows932 : FileEncoding::Windows949, true)
            .has_value();
    if (page == 51949 || page == 1361)
        return DecodeJapaneseKorean(bytes, page == 51949 ? FileEncoding::EucKr : FileEncoding::Johab, true).has_value();
    if (page == 54936 || page == 950)
        return DecodeChinese(bytes, page == 54936 ? FileEncoding::Gb18030 : FileEncoding::Big5, true).has_value();
    if (page == 20000) return DecodeChinese(bytes, FileEncoding::ChineseCns, true).has_value();
    if (page == 65001) return IsUtf8(bytes);
    if (page == 0) return false;
#ifdef __WXMSW__
    return bytes.size() <= INT_MAX && MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, bytes.data(),
                                                          static_cast<int>(bytes.size()), nullptr, 0) != 0;
#else
    const wxCSConv converter(wxString::Format("CP%u", page));
    return converter.IsOk() && converter.ToWChar(nullptr, 0, bytes.data(), bytes.size()) != wxCONV_FAILED;
#endif
}

struct FileVariables {
    int encoding = CPI_NONE;
    bool any = false;
};

FileVariables ReadFileVariables(std::string_view bytes, const EncodingOptions& options) {
    const auto parsed = ReadOriginalFileVariables(bytes, options.noFileVariables, options.noEncodingTags);
    const int encoding = parsed.encodingName ? MatchEncoding(*parsed.encodingName) : CPI_NONE;
    return {IsUnicodeIndex(encoding) ? CPI_NONE : encoding, parsed.any};
}

DetectedEncoding Choice(int index, unsigned native, unsigned oem, bool systemDefault = false) {
    using enum FileEncoding;
    if (index == CPI_UNICODEBOM || index == CPI_UNICODE) return {Utf16Le, index == CPI_UNICODEBOM, {}};
    if (index == CPI_UNICODEBEBOM || index == CPI_UNICODEBE) return {Utf16Be, index == CPI_UNICODEBEBOM, {}};
    if (index == CPI_UTF8 || index == CPI_UTF8SIGN) return {Utf8, index == CPI_UTF8SIGN, {}};
    const unsigned page = index == CPI_DEFAULT ? native
                          : index == CPI_OEM   ? oem
                          : index >= 0         ? catalog[index].codePage
                                               : 0;
    for (const auto& info : reloadEncodings) {
        // UTF-16 is selected by its catalog identity, never as a native code page.
        if (info.codePage == page && info.encoding != Utf16Le && info.encoding != Utf16Be)
            return {info.encoding, false, {}, systemDefault, index == CPI_OEM};
    }
    return {std::nullopt, false, page};
}

int LatinUtf16(std::string_view bytes) {
    // Scalar equivalent of original DetectUTF16LatinExt: every code unit is < 0x800.
    for (const unsigned order : {1U, 0U}) {
        bool latin = true;
        for (size_t offset = order; offset < bytes.size(); offset += 2) {
            if (static_cast<unsigned char>(bytes[offset]) >= 8) {
                latin = false;
                break;
            }
        }
        if (latin) return order == 1 ? CPI_UNICODE : CPI_UNICODEBE;
    }
    return 0;
}

bool MaybeBinary(std::string_view bytes, bool& binary) {
    // Original MaybeBinaryFile: eight C0 controls or two adjacent controls,
    // excluding the whitespace range TAB..CR, in the first 1024 bytes.
    const auto control = [](unsigned char ch) { return ch < 32 && (ch < 9 || ch > 13); };
    unsigned count = 0;
    unsigned mask = 0;
    bool adjacent = false;
    for (size_t offset = 0; offset < std::min<size_t>(bytes.size(), 1024); ++offset) {
        if (control(static_cast<unsigned char>(bytes[offset]))) {
            mask |= 1U << static_cast<unsigned char>(bytes[offset]);
            adjacent |= ++count >= 8 || (offset + 1 < std::min<size_t>(bytes.size(), 1024) &&
                                         control(static_cast<unsigned char>(bytes[offset + 1])));
            binary = adjacent && !std::has_single_bit(mask);
            if (binary) break;
        }
    }
    return adjacent;
}

#ifndef __WXMSW__
struct Utf16Statistics {
    bool controls = false;
    bool reverseControls = false;
    int lowVariation = 0;
    int highVariation = 0;
};

std::optional<Utf16Statistics> ExamineUtf16Bytes(std::string_view bytes) {
    // The original consumes the result flags, even when IsTextUnicode returns
    // false. Test its Unicode control characters rather than an encoding label
    // guessed by a converter. Check the same leading 256 UTF-16 code units.
    Utf16Statistics statistics;
    int previousLow = 0;
    int previousHigh = 0;
    unsigned crossLineEndings = 0;
    size_t examined = std::min<size_t>(bytes.size(), 512);
    if (bytes.size() <= 512 && bytes.size() > 2 && bytes.back() == '\0') examined -= 2;
    for (size_t offset = 0; offset < examined; offset += 2) {
        const unsigned unit =
            static_cast<unsigned char>(bytes[offset]) | (static_cast<unsigned char>(bytes[offset + 1]) << 8);
        if (unit == 0 || unit == 0xffff || unit == 0xfffe || unit == 0xa0d) return std::nullopt;
        statistics.controls |= unit == 9 || unit == 10 || unit == 13 || unit == 32 || unit == 0x3000;
        statistics.reverseControls |= unit == 0x900 || unit == 0xa00 || unit == 0xd00 || unit == 0x2000;
        const int low = static_cast<int>(unit & 0xff);
        const int high = static_cast<int>(unit >> 8);
        if ((previousHigh == 10 && low == 13) || (previousHigh == 13 && low == 10)) ++crossLineEndings;
        statistics.lowVariation += std::abs(low - previousLow);
        statistics.highVariation += std::abs(high - previousHigh);
        previousLow = low;
        previousHigh = high;
    }
    if ((previousHigh == 10 && previousLow == 13) || (previousHigh == 13 && previousLow == 10)) ++crossLineEndings;
    if (crossLineEndings && crossLineEndings >= std::min<size_t>(bytes.size(), 512) / 40) return std::nullopt;
    return statistics;
}

bool IsDbcsLead(unsigned char ch, unsigned native) {
    if (native == 936 || native == 949 || native == 950) return ch >= 0x81 && ch <= 0xfe;
    if (native == 932) return (ch >= 0x81 && ch <= 0x9f) || (ch >= 0xe0 && ch <= 0xfc);
    if (native == 1361) return (ch >= 0x84 && ch <= 0xd3) || (ch >= 0xd8 && ch <= 0xde) || (ch >= 0xe0 && ch <= 0xf9);
    return false;
}

int DbcsVariationFactor(std::string_view bytes, unsigned native) {
    unsigned leadCount = 0;
    for (size_t offset = 0; offset < std::min<size_t>(bytes.size(), 512); ++offset) {
        if (IsDbcsLead(static_cast<unsigned char>(bytes[offset]), native)) {
            ++leadCount;
            ++offset;
        }
    }
    // Native RtlIsTextUnicode compares byte variation with this DBCS-adjusted
    // factor. Previous bytes start at zero; UTF-8/native SBCS uses factor three.
    int factor = 3;
    if (leadCount) {
        const auto base = static_cast<uint32_t>(std::min<size_t>(bytes.size() / 2, 256) / 2) - 1;
        factor = leadCount < base / 3 ? 3 : leadCount < 2 * base / 3 ? 2 : 1;
    }
    return factor;
}
#endif

int UnicodeFallback(std::string_view bytes, bool skipWithoutNull, unsigned native) {
    if (skipWithoutNull && bytes.substr(0, 4096).find('\0') == std::string_view::npos &&
        (bytes.size() <= 4096 || bytes.substr(bytes.size() - 4096).find('\0') == std::string_view::npos))
        return 0;
#ifdef __WXMSW__
    (void)native;
    int flags = 0xffff;
    IsTextUnicode(bytes.data(), static_cast<int>(bytes.size()), &flags);
    if (flags == 0xffff || (flags & IS_TEXT_UNICODE_ILLEGAL_CHARS)) return 0;
    if ((flags & IS_TEXT_UNICODE_UNICODE_MASK) && DecodeUtf16Le(bytes)) return CPI_UNICODE;
    if (flags & IS_TEXT_UNICODE_REVERSE_MASK) return CPI_UNICODEBE;
#else
    const auto statistics = ExamineUtf16Bytes(bytes);
    if (!statistics.has_value()) return 0;
    const auto factor = DbcsVariationFactor(bytes, native);
    if ((statistics->controls || factor * statistics->highVariation < statistics->lowVariation) && DecodeUtf16Le(bytes))
        return CPI_UNICODE;
    if (statistics->reverseControls || factor * statistics->lowVariation < statistics->highVariation)
        return CPI_UNICODEBE;
#endif
    return 0;
}
int PreferredEncoding(const wxString& path, std::string_view bytes, const EncodingOptions& options) {
    const auto extension = wxFileName(path).GetExt();
    if (options.loadNFOasOEM && (extension.CmpNoCase("nfo") == 0 || extension.CmpNoCase("diz") == 0))
        return CodePageIndex(437);
    if (extension.CmpNoCase("bat") == 0 || extension.CmpNoCase("cmd") == 0) return CPI_DEFAULT;
    if (extension == "sh" || bytes.starts_with("#!/")) return CPI_UTF8;
    if (extension.CmpNoCase("vhd") == 0 || extension.CmpNoCase("vhdl") == 0) return CodePageIndex(1252);
    return CPI_NONE;
}

struct EncodingCandidates {
    int strong;
    int weak;
    int fallback;
    int preferred;
    int declared = CPI_NONE;
};

int EmptyFileEncoding(const EncodingCandidates& candidates, bool loadAsciiAsUtf8) {
    if (candidates.strong >= 0) return candidates.strong;
    if (candidates.weak >= 0) return candidates.weak;
    if (candidates.preferred >= 0) return candidates.preferred;
    return loadAsciiAsUtf8 ? CPI_UTF8 : candidates.fallback;
}

int AsciiFileEncoding(const EncodingCandidates& candidates, bool loadAsciiAsUtf8) {
    int index;
    if (candidates.weak >= 0 && !IsUnicodeIndex(candidates.weak))
        index = candidates.weak;
    else if (candidates.preferred >= 0)
        index = candidates.preferred;
    else if (candidates.declared >= 0)
        index = candidates.declared;
    else if (loadAsciiAsUtf8)
        index = CPI_UTF8;
    else
        index = IsUnicodeIndex(candidates.fallback) ? CPI_DEFAULT : candidates.fallback;
    if (index == candidates.declared && index > CPI_DEFAULT &&
        (catalog[index].codePage == 28591 || catalog[index].codePage == 28599))
        index = CodePageIndex(catalog[index].codePage == 28591 ? 1252 : 1254);
    return index;
}

int LegacyFileEncoding(std::string_view bytes, const EncodingCandidates& candidates, unsigned oem) {
    for (const int index : {candidates.weak, candidates.preferred, candidates.declared, candidates.fallback}) {
        if (index > CPI_DEFAULT && catalog[index].legacy &&
            ValidLegacy(index == CPI_OEM ? oem : catalog[index].codePage, bytes)) {
            unsigned page = index == CPI_OEM ? oem : catalog[index].codePage;
            // Original prefers Windows aliases for sniffed ISO-8859 declarations.
            if (index == candidates.declared && (page == 28591 || page == 28599)) page = page == 28591 ? 1252 : 1254;
            return index == CPI_OEM ? CPI_OEM : CodePageIndex(page);
        }
    }
    return CPI_NONE;
}

DetectedEncoding AsciiChoice(int index, bool empty, const EncodingOptions& options, unsigned native, unsigned legacy,
                             unsigned oem) {
    if (!empty && index == CPI_UTF8SIGN) index = CPI_UTF8;
    if (index == CPI_DEFAULT && (options.loadANSIasUTF8 || options.loadASCIIasUTF8 || native == 65001))
        index = CodePageIndex(native);
    auto choice = Choice(index, legacy, oem, index == CPI_DEFAULT);
    choice.utf8Validated = true;
    return choice;
}

constexpr DetectedEncoding validatedUtf8Encoding{.encoding = FileEncoding::Utf8, .utf8Validated = true};

std::optional<DetectedEncoding> DetectSignatureEncoding(std::string_view bytes,
                                                        std::optional<FileEncoding> explicitEncoding, unsigned legacy,
                                                        unsigned oem) {
    using enum FileEncoding;
    constexpr size_t maxConvertedSize = (1U << 30) - 16;
    if (explicitEncoding && (bytes.size() < maxConvertedSize || *explicitEncoding == Utf8)) {
        bool bom = false;
        if (*explicitEncoding == Utf16Le)
            bom = bytes.starts_with("\x{ff}\x{fe}");
        else if (*explicitEncoding == Utf16Be)
            bom = bytes.starts_with("\x{fe}\x{ff}");
        else if (*explicitEncoding == Utf8)
            bom = bytes.starts_with("\x{ef}\x{bb}\x{bf}");
        return DetectedEncoding{explicitEncoding, bom, {}};
    }
    if (bytes.size() < maxConvertedSize && bytes.size() % 2 == 0) {
        if (bytes.starts_with("\x{ff}\x{fe}")) return Choice(CPI_UNICODEBOM, legacy, oem);
        if (bytes.starts_with("\x{fe}\x{ff}")) return Choice(CPI_UNICODEBEBOM, legacy, oem);
    }
    if (bytes.starts_with("\x{ef}\x{bb}\x{bf}")) return Choice(CPI_UTF8SIGN, legacy, oem);
    if (bytes.size() >= maxConvertedSize)
        return IsUtf8(bytes) ? validatedUtf8Encoding : Choice(CPI_DEFAULT, legacy, oem);
    return std::nullopt;
}
} // namespace

std::span<const FileEncodingInfo> ReloadEncodings() {
    return reloadEncodings;
}

const FileEncodingInfo& FindFileEncodingInfo(FileEncoding encoding) {
    return reloadEncodings[encodingIndex[static_cast<size_t>(encoding)]];
}

bool IsSevenBitFileEncoding(FileEncoding encoding) {
    constexpr std::array pages = {65000U, 52936U, 50220U, 50221U, 50222U, 50225U, 50227U, 50229U};
    return std::ranges::find(pages, FindFileEncodingInfo(encoding).codePage) != pages.end();
}

std::string_view OriginalEncodingIdentifier(const EncodingChoice& encoding) {
    const auto names = catalog[EncodingIndex(encoding)].names;
    const auto separator = names.find(',');
    if (separator != std::string_view::npos) return names.substr(0, separator);
    // The original falls back to the status item's short display name for the
    // BOM UTF-16 catalog entries, whose parse-name lists are empty.
    return encoding.encoding == FileEncoding::Utf16Be ? "UTF-16BE BOM" : "UTF-16LE BOM";
}

std::optional<EncodingChoice> NativeEncodingChoice() {
    const auto native = NativeCodePage();
    const auto choice = Choice(CPI_DEFAULT, native, OemCodePage(native), true);
    if (!choice.encoding) return std::nullopt;
    return EncodingChoice(*choice.encoding, false, true);
}

std::optional<EncodingChoice> NativeOemEncodingChoice() {
    const auto native = NativeCodePage();
    const auto choice = Choice(CPI_OEM, native, OemCodePage(native));
    if (!choice.encoding) return std::nullopt;
    return EncodingChoice(*choice.encoding, false, false, true);
}

DetectedEncoding MatchSourceEncoding(std::string_view name) {
    const int index = MatchEncoding(name);
    if (index == CPI_NONE) return {};
    const auto native = NativeCodePage();
    return Choice(index, native, OemCodePage(native), index == CPI_DEFAULT);
}

DetectedEncoding DetectAnsiSourceEncoding(std::string_view bytes) {
    // Share the original native-UTF8/legacy recode rule with Quick Reload.
    // EditLoadFile also promotes its ASCII/UTF7 analysis result to the
    // explicit system codec, independent of ASCII/ANSI preferences.
    auto detected = DetectQuickReloadEncoding(bytes, QuickReloadEncoding::Ansi, {});
    if (std::ranges::all_of(bytes, [](unsigned char ch) { return ch < 128; })) detected.systemDefault = false;
    if (detected.systemDefault && !detected.nativeAnsiCodePage.has_value())
        detected.nativeAnsiCodePage = NativeCodePage();
    return detected;
}

int NormalizeEncodingSetting(int value) {
    return PersistedEncodingSetting(DefaultEncoding(value));
}

std::optional<EncodingChoice> DefaultEncodingChoice(int setting) {
    const int index = DefaultEncoding(setting);
    const auto native = NativeCodePage();
    const auto choice = Choice(index, native, OemCodePage(native), index == CPI_DEFAULT);
    if (!choice.encoding) return std::nullopt;
    return EncodingChoice(*choice.encoding, choice.bom, choice.systemDefault, choice.systemOem);
}

int EncodingSetting(EncodingChoice choice) {
    return PersistedEncodingSetting(EncodingIndex(choice));
}

bool IsUtf8(std::string_view bytes) {
    for (size_t i = 0; i < bytes.size();) {
        const auto lead = static_cast<unsigned char>(bytes[i++]);
        if (lead < 0x80) continue;
        unsigned int value;
        size_t remaining;
        unsigned int minimum;
        if (lead >= 0xc2 && lead <= 0xdf) {
            value = lead & 0x1f;
            remaining = 1;
            minimum = 0x80;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            value = lead & 0x0f;
            remaining = 2;
            minimum = 0x800;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            value = lead & 7;
            remaining = 3;
            minimum = 0x10000;
        } else
            return false;
        if (remaining > bytes.size() - i) return false;
        while (remaining--) {
            const auto next = static_cast<unsigned char>(bytes[i++]);
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}

DetectedEncoding DetectQuickReloadEncoding(std::string_view bytes, QuickReloadEncoding source,
                                           const EncodingOptions& options) {
    const auto native = NativeCodePage();
    return DetectQuickReloadEncoding(bytes, source, options, {native, LegacyCodePage(native), OemCodePage(native)});
}

DetectedEncoding DetectQuickReloadEncoding(std::string_view bytes, QuickReloadEncoding source,
                                           const EncodingOptions& options, NativeSourceCodePages pages) {
    using enum QuickReloadEncoding;
    const int index = source == Ansi ? CPI_DEFAULT : source == Oem ? CPI_OEM : DefaultEncoding(options.defaultEncoding);
    const bool ansi = index == CPI_DEFAULT;
    auto detected = Choice(index, pages.ansi, pages.oem, ansi);
    if (detected.encoding && !ansi && index != CPI_OEM)
        return DetectSignatureEncoding(bytes, detected.encoding, pages.legacyAnsi, pages.oem).value_or(detected);
    const bool utf8Ansi = pages.ansi == catalog[CPI_UTF8].codePage;
    const bool ascii = ansi && std::ranges::all_of(bytes, [](unsigned char ch) { return ch < 128; });
    detected.utf8Validated = ascii;
    constexpr size_t legacyRecodeLimit = (size_t{1} << 30) - 16;
    if (ansi && !ascii && utf8Ansi && pages.legacyAnsi != pages.ansi && bytes.size() < legacyRecodeLimit) {
        auto legacy = Choice(CPI_DEFAULT, pages.legacyAnsi, pages.oem);
        if (legacy.encoding && !ValidLegacy(pages.legacyAnsi, bytes)) {
            legacy.systemDefault = true;
            legacy.nativeAnsiCodePage = pages.legacyAnsi;
        }
        return legacy;
    }
    if (ascii && (utf8Ansi || options.loadANSIasUTF8 || options.loadASCIIasUTF8)) detected.systemDefault = false;
    return detected;
}

DetectedEncoding DetectEncoding(const wxString& path, std::string_view bytes,
                                std::optional<FileEncoding> explicitEncoding, const EncodingOptions& options,
                                std::optional<EncodingChoice> weakEncoding) {
    const auto native = NativeCodePage();
    const auto legacy = LegacyCodePage(native);
    const auto oem = OemCodePage(native);
    const auto choose = [legacy, oem](int index, bool systemDefault = false) {
        return Choice(index, legacy, oem, systemDefault);
    };
    EncodingCandidates candidates{.strong = explicitEncoding ? EncodingIndex(*explicitEncoding) : CPI_NONE,
                                  .weak = weakEncoding ? EncodingIndex(*weakEncoding) : CPI_NONE,
                                  .fallback = DefaultEncoding(options.defaultEncoding),
                                  .preferred = PreferredEncoding(path, bytes, options)};

    if (bytes.empty())
        return AsciiChoice(EmptyFileEncoding(candidates, options.loadASCIIasUTF8), true, options, native, legacy, oem);
    if (const auto signature = DetectSignatureEncoding(bytes, explicitEncoding, legacy, oem)) return *signature;
    const auto variables = ReadFileVariables(bytes, options);
    candidates.declared = variables.encoding;
    if (bytes.size() % 2 == 0 && !variables.any) {
        const int latin = LatinUtf16(bytes);
        if (latin) return choose(latin);
    }
    const bool ascii = std::all_of(bytes.begin(), bytes.end(), [](unsigned char ch) { return ch < 128; });
    if (ascii) {
        return AsciiChoice(AsciiFileEncoding(candidates, options.loadASCIIasUTF8), false, options, native, legacy, oem);
    }
    if (IsUtf8(bytes)) return validatedUtf8Encoding;
    const int legacyChoice = LegacyFileEncoding(bytes, candidates, oem);
    if (legacyChoice >= 0) return choose(legacyChoice);
    const bool nativeValid = native != 65001 && ValidLegacy(native, bytes);
    bool binary = false;
    const bool maybeBinary = MaybeBinary(bytes, binary);
    if ((!nativeValid || maybeBinary) && bytes.size() % 2 == 0 && !variables.any) {
        const int unicode = UnicodeFallback(bytes, options.skipUnicodeDetection, native);
        if (unicode) return choose(unicode);
    }
    return choose(CPI_DEFAULT, !nativeValid || binary || !options.loadANSIasUTF8 || candidates.weak == CPI_DEFAULT);
}
