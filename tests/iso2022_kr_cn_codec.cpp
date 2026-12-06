#include "diagnostics/print.h"
#include "iso2022_expected.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/iso2022_decode.h"
#include "document/encoding/iso2022_kr_cn_codec.h"
#include "file_helpers.h"
#include <array>
#include <fstream>
#include <string_view>
#include <stdexcept>

namespace {
#ifdef __WXMSW__
constexpr auto PlatformCases = ".converter-cases.txt";
#else
constexpr auto PlatformCases = ".linux-cases.txt";
#endif
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        const std::filesystem::path fixtures(ISO2022_KR_CN_FIXTURES);
        for (const auto& [alias, page] : std::array<std::pair<const char*, unsigned>, 3>{
                 {{"iso2022kr", 50225}, {"xcp50227", 50227}, {"iso2022cn", 50229}}}) {
            const auto source = MatchSourceEncoding(alias);
            Require(source.encoding && !source.unsupportedCodePage.has_value() &&
                        FindFileEncodingInfo(*source.encoding).codePage == page &&
                        EncodingSetting(EncodingChoice(*source.encoding)) == static_cast<int>(page) &&
                        DefaultEncodingChoice(static_cast<int>(page)) == EncodingChoice(*source.encoding),
                    "original Korean and Chinese ISO-2022 identities are delivered");
            const auto prefix = "cp" + std::to_string(page);
            std::ifstream cases(fixtures / (prefix + PlatformCases));
            Require(cases.good(), "independent original file cases are available");
            std::string line;
            while (std::getline(cases, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const auto first = line.find('\t');
                const auto second = line.find('\t', first + 1);
                const auto bytes = TestFiles::Unhex(std::string_view(line).substr(0, first));
                const auto expected = Iso2022Fixtures::ForHost(
                    page, bytes, TestFiles::Unhex(std::string_view(line).substr(first + 1, second - first - 1)),
                    TestFiles::Unhex(std::string_view(line).substr(second + 1)));
                const auto& text = expected.text;
                const auto& saved = expected.saved;
                NativeByteRanges raw;
                const auto decoded = DecodeIso2022(bytes, page, &raw);
                if (decoded != text)
                    DiagnosticPrint::Print(stderr, "CP{} input {} expected {}\n", page, line.substr(0, first),
                                           line.substr(first + 1, second - first - 1));
                Require(decoded == text, "original designation, shift, cross-line, NUL and malformed input conversion");
                const auto encoded = EncodeIso2022KrCn(text, *source.encoding, raw);
                Require(encoded.bytes == saved && !encoded.loss,
                        "public conversion writes original canonical bytes without a loss prompt");
            }
            const auto bmp = TestFiles::Bytes(fixtures / (prefix + ".bmp.utf8"));
            const auto encoded = EncodeIso2022KrCn(bmp, *source.encoding);
            if (encoded.bytes != TestFiles::Bytes(fixtures / (prefix + ".bmp.bin")))
                TestFiles::WriteBytes(prefix + ".actual.bmp.bin", encoded.bytes);
            Require(encoded.bytes == TestFiles::Bytes(fixtures / (prefix + ".bmp.bin")) && !encoded.loss,
                    "all BMP scalars produce independently captured actual original Save bytes");
            Require(EncodeIso2022KrCn(TestFiles::Bytes(fixtures / (prefix + ".loss.utf8")), *source.encoding).bytes ==
                        TestFiles::Bytes(fixtures / (prefix + ".loss.bin")),
                    "unrepresentable supplementary characters use original silent UTF-16-unit replacements");
        }
        std::puts("PASS: original CP50225/50227/50229 public conversion and identity");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
