#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <wx/string.h>

enum class FileEncoding {
    Utf8,
    Utf16Le,
    Gbk,
    Utf16Be,
    Gb18030,
    Big5,
    Windows1252,
    Dos437,
    Windows932,
    Windows949,
    Windows1250,
    Windows1251,
    Iso8859_1,
    Iso8859_15,
    Windows1253,
    Windows1254,
    Windows1255,
    Windows1256,
    Windows1257,
    Windows1258,
    Windows874,
    Dos850,
    Dos858,
    Dos852,
    Dos720,
    Dos864,
    Dos775,
    Dos855,
    Dos866,
    Dos863,
    Dos737,
    Dos869,
    Dos862,
    Dos861,
    Dos865,
    Dos860,
    Dos857,
    Iso8859_2,
    Iso8859_3,
    Iso8859_4,
    Iso8859_5,
    Iso8859_6,
    Iso8859_7,
    Iso8859_8,
    Iso8859_9,
    Iso8859_10,
    Iso8859_13,
    Iso8859_14,
    Iso8859_16,
    Iso8859_6I,
    Iso8859_8I,
    Koi8R,
    Koi8U,
    MacRoman,
    MacLatin2,
    MacArabic,
    MacCroatian,
    MacCyrillic,
    MacGreek,
    MacHebrew,
    MacIcelandic,
    MacThai,
    MacTurkish,
    MacRomanian,
    MacUkrainian,
    Ebcdic37,
    Ebcdic1140,
    Ebcdic500,
    Ebcdic870,
    Ebcdic875,
    Ebcdic1026,
    MacChineseSimplified,
    MacChineseTraditional,
    MacJapanese,
    MacKorean,
    EucKr,
    Johab,
    EucJp,
    Iso2022Kr,
    Iso2022CnSimplified,
    Iso2022CnTraditional,
    ChineseCns,
    Utf7,
    Hz,
    Iso2022Jp,
    CsIso2022Jp,
    Iso2022JpSosi,
    Count
};
enum class CodecFamily : std::uint8_t {
    Unicode,
    Gbk,
    Chinese,
    JapaneseKorean,
    EucJp,
    Utf7,
    Hz,
    MacCjk,
    Iso2022Jp,
    Iso2022KrCn,
    SingleByte
};
struct FileEncodingInfo {
    FileEncoding encoding;
    CodecFamily family;
    unsigned codePage;
    const char* displayName;
    const char* observationName;
};
std::span<const FileEncodingInfo> ReloadEncodings();
const FileEncodingInfo& FindFileEncodingInfo(FileEncoding encoding);
bool IsSevenBitFileEncoding(FileEncoding encoding);

enum class QuickReloadEncoding : std::uint8_t { Ansi, Oem, Default };
struct EncodingChoice {
    FileEncoding encoding;
    bool bom;
    bool systemDefault;
    bool systemOem;
    explicit EncodingChoice(FileEncoding value, bool hasBom = false, bool nativeDefault = false, bool nativeOem = false)
        : encoding(value), bom(hasBom), systemDefault(nativeDefault), systemOem(nativeOem) {}
    bool operator==(const EncodingChoice&) const = default;
};
// Original Settings fields, not a second configuration source.
struct EncodingOptions {
    int defaultEncoding = -1;
    bool skipUnicodeDetection = true;
    bool loadANSIasUTF8 = true;
    bool loadASCIIasUTF8 = true;
    bool loadNFOasOEM = true;
    bool noEncodingTags = false;
    bool noFileVariables = false;
    bool operator==(const EncodingOptions&) const = default;
};
struct DetectedEncoding {
    std::optional<FileEncoding> encoding;
    bool bom = false;
    std::optional<unsigned> unsupportedCodePage = std::nullopt;
    bool systemDefault = false;
    bool systemOem = false;
    std::optional<unsigned> nativeAnsiCodePage = std::nullopt;
    // Applies only to the bytes passed to this detection call.
    bool utf8Validated = false;
};
struct NativeSourceCodePages {
    unsigned ansi;
    unsigned legacyAnsi;
    unsigned oem;
};
bool IsUtf8(std::string_view bytes);
int NormalizeEncodingSetting(int value);
std::optional<EncodingChoice> DefaultEncodingChoice(int setting);
int EncodingSetting(EncodingChoice choice);
std::string_view OriginalEncodingIdentifier(const EncodingChoice& encoding);
std::optional<EncodingChoice> NativeEncodingChoice();
std::optional<EncodingChoice> NativeOemEncodingChoice();
// Original command-line aliases. An unknown alias leaves automatic detection;
// a known unavailable codec carries its code page for explicit feedback.
DetectedEncoding MatchSourceEncoding(std::string_view name);
DetectedEncoding DetectAnsiSourceEncoding(std::string_view bytes);
DetectedEncoding DetectEncoding(const wxString& path, std::string_view bytes,
                                std::optional<FileEncoding> explicitEncoding, const EncodingOptions& options = {},
                                std::optional<EncodingChoice> weakEncoding = std::nullopt);
DetectedEncoding DetectQuickReloadEncoding(std::string_view bytes, QuickReloadEncoding source,
                                           const EncodingOptions& options);
DetectedEncoding DetectQuickReloadEncoding(std::string_view bytes, QuickReloadEncoding source,
                                           const EncodingOptions& options, NativeSourceCodePages pages);
