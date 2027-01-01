#include "support.h"
#include "document/encoding/document_codec.h"
#include "document/encoding/encoding_detection.h"
#include <algorithm>
#include <array>
#include <limits>

namespace {
constexpr size_t HeaderBytes = 6;
constexpr size_t AliasMaxBytes = 64;
enum WeakFlags : uint8_t { WeakBom = 1, WeakNativeDefault = 2, WeakNativeOem = 4 };
enum DetectionFlags : uint8_t {
    SkipUnicode = 1,
    AnsiAsUtf8 = 2,
    AsciiAsUtf8 = 4,
    NfoAsOem = 8,
    NoEncodingTags = 16,
    NoFileVariables = 32
};
constexpr std::array extraDefaults = {-2,
                                      -1,
                                      0,
                                      1,
                                      2,
                                      3,
                                      4,
                                      5,
                                      6,
                                      7,
                                      8,
                                      37,
                                      437,
                                      500,
                                      720,
                                      737,
                                      775,
                                      850,
                                      852,
                                      855,
                                      857,
                                      858,
                                      860,
                                      861,
                                      862,
                                      863,
                                      864,
                                      865,
                                      866,
                                      869,
                                      870,
                                      874,
                                      875,
                                      932,
                                      936,
                                      949,
                                      950,
                                      1026,
                                      1140,
                                      1200,
                                      1201,
                                      1250,
                                      1251,
                                      1252,
                                      1253,
                                      1254,
                                      1255,
                                      1256,
                                      1257,
                                      1258,
                                      1361,
                                      10000,
                                      10001,
                                      10002,
                                      10003,
                                      10004,
                                      10005,
                                      10006,
                                      10007,
                                      10008,
                                      10010,
                                      10017,
                                      10021,
                                      10029,
                                      10079,
                                      10081,
                                      10082,
                                      20000,
                                      20866,
                                      20932,
                                      21866,
                                      28591,
                                      28592,
                                      28593,
                                      28594,
                                      28595,
                                      28596,
                                      28597,
                                      28598,
                                      28599,
                                      28600,
                                      28603,
                                      28604,
                                      28605,
                                      28606,
                                      38596,
                                      38598,
                                      50220,
                                      50221,
                                      50222,
                                      50225,
                                      50227,
                                      50229,
                                      51949,
                                      52936,
                                      54936,
                                      65000,
                                      65001,
                                      std::numeric_limits<int>::min(),
                                      std::numeric_limits<int>::max()};
constexpr std::array paths = {"sample.txt",  "sample.nfo", "sample.DIZ",  "sample.bat", "sample.cmd",
                              "sample.sh",   "sample.vhd", "sample.VHDL", "sample.xml", "sample.py",
                              "sample.html", "sample.htm", "sample.css",  "sample.sql", "sample.rb"};
constexpr std::array nativeProfiles = {
    NativeSourceCodePages{65001, 1252, 437},  NativeSourceCodePages{65001, 936, 936},
    NativeSourceCodePages{65001, 932, 932},   NativeSourceCodePages{1252, 1252, 437},
    NativeSourceCodePages{936, 936, 936},     NativeSourceCodePages{950, 950, 950},
    NativeSourceCodePages{932, 932, 932},     NativeSourceCodePages{949, 949, 949},
    NativeSourceCodePages{54936, 54936, 936}, NativeSourceCodePages{1251, 1251, 866},
    NativeSourceCodePages{1250, 1250, 852},   NativeSourceCodePages{1254, 1254, 857},
};

bool Same(const DetectedEncoding& first, const DetectedEncoding& second) {
    return first.encoding == second.encoding && first.bom == second.bom &&
           first.unsupportedCodePage == second.unsupportedCodePage && first.systemDefault == second.systemDefault &&
           first.systemOem == second.systemOem && first.nativeAnsiCodePage == second.nativeAnsiCodePage &&
           first.utf8Validated == second.utf8Validated;
}

std::optional<FileEncoding> SelectEncoding(uint8_t byte) {
    const auto all = ReloadEncodings();
    const auto index = static_cast<size_t>(byte) % (all.size() + 1);
    if (index == 0) return std::nullopt;
    return all[index - 1].encoding;
}

int SelectDefaultEncoding(uint8_t byte) {
    if (byte < extraDefaults.size()) return extraDefaults[byte];
    return static_cast<int>(byte - extraDefaults.size()) - 2;
}

void CheckDetectedInvariants(const DetectedEncoding& detected, std::string_view bytes) {
    Fuzz::Check(!(detected.encoding.has_value() && detected.unsupportedCodePage.has_value()),
                "a detection result cannot report both a supported encoding and an unsupported code page");
    if (detected.utf8Validated)
        Fuzz::Check(IsUtf8(bytes), "utf8Validated is only set when the input bytes are valid UTF-8");
    if (detected.encoding) {
        const EncodingChoice choice(*detected.encoding, detected.bom, detected.systemDefault, detected.systemOem);
        Fuzz::Check(!OriginalEncodingIdentifier(choice).empty(), "detected encodings retain an original identifier");
    }
}

void CheckRawRanges(std::string_view text, const NativeByteRanges& raw) {
    size_t offset = 0;
    const auto limit = static_cast<intptr_t>(text.size());
    for (const auto& range : raw) {
        Fuzz::Check(range.start >= static_cast<intptr_t>(offset) && range.start < range.end && range.end <= limit,
                    "decoded native byte ranges remain sorted, non-empty, disjoint and within bounds");
        const auto start = static_cast<size_t>(range.start);
        Fuzz::Check(IsUtf8(text.substr(offset, start - offset)),
                    "decoded spans outside native byte ranges remain valid UTF-8");
        offset = static_cast<size_t>(range.end);
    }
    Fuzz::Check(IsUtf8(text.substr(offset)), "trailing decoded span outside native byte ranges remains valid UTF-8");
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < HeaderBytes) return 0;
    Fuzz::InitializeWx();
    const EncodingOptions options{.defaultEncoding = SelectDefaultEncoding(data[1]),
                                  .skipUnicodeDetection = (data[0] & SkipUnicode) != 0,
                                  .loadANSIasUTF8 = (data[0] & AnsiAsUtf8) != 0,
                                  .loadASCIIasUTF8 = (data[0] & AsciiAsUtf8) != 0,
                                  .loadNFOasOEM = (data[0] & NfoAsOem) != 0,
                                  .noEncodingTags = (data[0] & NoEncodingTags) != 0,
                                  .noFileVariables = (data[0] & NoFileVariables) != 0};
    const auto strong = SelectEncoding(data[2]);
    std::optional<EncodingChoice> weak;
    if (const auto codec = SelectEncoding(data[3])) weak = EncodingChoice(*codec, (data[5] & WeakBom) != 0);
    if (data[5] & WeakNativeDefault)
        weak = NativeEncodingChoice();
    else if (data[5] & WeakNativeOem)
        weak = NativeOemEncodingChoice();
    const auto path = wxString::FromUTF8(paths[data[4] % paths.size()]);
    const auto bytes = Fuzz::Bytes(data + HeaderBytes, size - HeaderBytes);

    const auto detected = DetectEncoding(path, bytes, strong, options, weak);
    Fuzz::Check(Same(detected, DetectEncoding(path, bytes, strong, options, weak)),
                "detection is deterministic for the same bytes, choices and native locale");
    if (strong) Fuzz::Check(detected.encoding == strong, "an explicit supported encoding takes precedence");
    CheckDetectedInvariants(detected, bytes);

    if (detected.encoding && !detected.systemDefault) {
        LoadedDocument loaded{.text = std::string(bytes),
                              .raw = {},
                              .encoding = *detected.encoding,
                              .bom = detected.bom,
                              .systemDefault = false,
                              .systemOem = detected.systemOem,
                              .variables = {}};
        if (DecodeLoadedDocument(loaded, options, detected.nativeAnsiCodePage, detected.utf8Validated).empty())
            CheckRawRanges(loaded.text, loaded.raw);
    }

    const auto ansi = DetectAnsiSourceEncoding(bytes);
    Fuzz::Check(Same(ansi, DetectAnsiSourceEncoding(bytes)), "ANSI source detection is deterministic");
    CheckDetectedInvariants(ansi, bytes);

    const auto pages = nativeProfiles[(data[5] >> 3U) % nativeProfiles.size()];
    for (const auto source : {QuickReloadEncoding::Ansi, QuickReloadEncoding::Oem, QuickReloadEncoding::Default}) {
        const auto reloaded = DetectQuickReloadEncoding(bytes, source, options, pages);
        Fuzz::Check(Same(reloaded, DetectQuickReloadEncoding(bytes, source, options, pages)),
                    "quick reload detection is deterministic");
        CheckDetectedInvariants(reloaded, bytes);
    }

    const auto alias = bytes.substr(0, std::min(bytes.size(), AliasMaxBytes));
    const auto matched = MatchSourceEncoding(alias);
    Fuzz::Check(Same(matched, MatchSourceEncoding(alias)), "source encoding alias matching is deterministic");
    Fuzz::Check(!(matched.encoding.has_value() && matched.unsupportedCodePage.has_value()),
                "alias matching cannot report both supported and unsupported encodings");

    const auto normalized = NormalizeEncodingSetting(options.defaultEncoding);
    Fuzz::Check(NormalizeEncodingSetting(normalized) == normalized, "persisted encoding normalization is idempotent");
    if (const auto choice = DefaultEncodingChoice(normalized)) {
        Fuzz::Check(!OriginalEncodingIdentifier(*choice).empty(),
                    "normalized default encodings retain an original identifier");
        const auto persisted = EncodingSetting(*choice);
        Fuzz::Check(NormalizeEncodingSetting(persisted) == persisted,
                    "persisted encoding setting roundtrips normalization");
    }
    return 0;
}
