#include "diagnostics/print.h"
#include "iso2022_expected.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/iso2022_jp_codec.h"
#include "document/encoding/iso2022_decode.h"
#include "file_helpers.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
} // namespace

int main() {
    try {
        constexpr std::array pages = {50220, 50221, 50222};
        constexpr std::array names = {"iso2022jp", "csiso2022jp", "iso2022jpsio"};
        constexpr std::array identifiers = {"ISO-2022-JP", "csISO2022JP", "_iso-2022-jp$SIO"};
        const std::filesystem::path fixtures(ISO2022_JP_FIXTURES);
        for (size_t index = 0; index < pages.size(); ++index) {
            const auto source = MatchSourceEncoding(names[index]);
            Require(source.encoding.has_value() && !source.unsupportedCodePage.has_value(),
                    "original Japanese ISO-2022 alias resolves to its delivered codec");
            const auto choice = EncodingChoice(*source.encoding);
            Require(FindFileEncodingInfo(*source.encoding).codePage == static_cast<unsigned>(pages[index]) &&
                        EncodingSetting(choice) == pages[index] && DefaultEncodingChoice(pages[index]) == choice &&
                        OriginalEncodingIdentifier(choice) == identifiers[index],
                    "each original Japanese ISO-2022 variant preserves numeric setting and identifier");
            const auto stem = "cp" + std::to_string(pages[index]);
#ifdef __WXMSW__
            constexpr auto explicitCases = ".explicit.txt";
#else
            constexpr auto explicitCases = ".linux-explicit.txt";
#endif
            for (const auto* suffix : {".cases.txt", explicitCases}) {
                std::ifstream input(fixtures / (stem + suffix));
                Require(input.good(), "independent original/NLS decoding fixture exists");
                for (std::string row; std::getline(input, row);) {
                    if (!row.empty() && row.back() == '\r') row.pop_back();
                    const auto first = row.find('\t');
                    const auto second = row.find('\t', first + 1);
                    const auto bytes = TestFiles::Unhex(row.substr(0, first));
                    if (std::string_view(suffix) == ".cases.txt" &&
                        std::ranges::any_of(bytes, [](unsigned char ch) { return ch >= 128; }))
                        continue;
                    const auto expected =
                        Iso2022Fixtures::ForHost(static_cast<unsigned>(pages[index]), bytes,
                                                 TestFiles::Unhex(row.substr(first + 1, second - first - 1)),
                                                 TestFiles::Unhex(row.substr(second + 1)));
                    const auto& text = expected.text;
                    const auto& saved = expected.saved;
                    NativeByteRanges raw;
                    const auto decoded = DecodeIso2022(bytes, static_cast<unsigned>(pages[index]), &raw);
                    if (decoded != text)
                        DiagnosticPrint::Print(stderr, "CP{} decode input={} actual bytes={} expected bytes={}\n",
                                               pages[index], row.substr(0, first), decoded ? decoded->size() : 0,
                                               text.size());
                    Require(decoded == text, "numeric source decoder matches independent original and NLS state bytes");
                    Require(EncodeIso2022Jp(text, *source.encoding, raw).bytes == saved,
                            "each decoded state saves independently captured original/NLS canonical bytes");
                }
            }
            for (const auto* suffix : {".bmp", ".loss"}) {
                const auto encoded =
                    EncodeIso2022Jp(TestFiles::Bytes(fixtures / (stem + suffix + ".utf8")), *source.encoding);
                Require(!encoded.loss && encoded.bytes == TestFiles::Bytes(fixtures / (stem + suffix + ".bin")),
                        "each variant saves independently captured original BMP and silent-loss bytes");
            }
            EncodingOptions options;
            options.defaultEncoding = pages[index];
            options.loadASCIIasUTF8 = false;
            Require(DetectEncoding("sample.txt", "\x1b$BF|\x1b(B", std::nullopt, options).encoding == source.encoding,
                    "original numeric seven-bit default decodes ASCII bytes when ASCII-as-UTF8 is disabled");
            options.loadASCIIasUTF8 = true;
            Require(DetectEncoding("sample.txt", "\x1b$BF|\x1b(B", std::nullopt, options).encoding ==
                        FileEncoding::Utf8,
                    "original ASCII-as-UTF8 preference wins over stateful numeric default");
        }
        std::puts("PASS: original ISO-2022-JP variant identities");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
