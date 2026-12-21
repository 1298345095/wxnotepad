#include "diagnostics/print.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/euc_jp_codec.h"
#include "document/encoding/wx_conversion.h"
#include "file_helpers.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
} // namespace

int main() {
    try {
#ifdef __WXMSW__
        using namespace EncodingConversion;
        constexpr unsigned invalidPage = 0xffffffffu;
        const auto fails = [](auto convert) {
            try {
                convert();
            } catch (const ConversionFailure&) {
                return true;
            }
            return false;
        };
        Require(fails([] { EncodeWindowsNoBestFit("x", invalidPage); }), "failed DBCS conversion aborts saving");
        Require(fails([] { EncodeWindowsZeroFlags("x", invalidPage); }), "failed sizing aborts saving");
        // GB18030 rejects no-best-fit flags but succeeds with zero flags.
        Require(fails([] { EncodeWindowsNoBestFit("x", 54936); }), "failed preflight must not fall back");
        Require(EncodeWindowsNoBestFit({}, 950).bytes.empty() && EncodeWindowsZeroFlags({}, 54936).empty(),
                "empty documents still encode successfully");
#endif
        const auto source = MatchSourceEncoding("EUC-JP");
        Require(source.encoding.has_value() && !source.unsupportedCodePage.has_value(),
                "original EUC-JP alias resolves to delivered CP20932");
        const auto choice = EncodingChoice(*source.encoding);
        Require(FindFileEncodingInfo(*source.encoding).codePage == 20932 && EncodingSetting(choice) == 20932 &&
                    DefaultEncodingChoice(20932) == choice && OriginalEncodingIdentifier(choice) == "euc-jp",
                "EUC-JP preserves original numeric setting and identifier");
        const std::filesystem::path fixtures(EUC_JP_FIXTURES);
        const auto decoded = DecodeEucJp(TestFiles::Bytes(fixtures / "all-sequences.bin"));
        const auto expectedText = TestFiles::Bytes(fixtures / "cp20932.utf8");
        if (decoded && *decoded != expectedText) {
            const auto mismatch =
                std::mismatch(decoded->begin(), decoded->end(), expectedText.begin(), expectedText.end());
            DiagnosticPrint::Print(stderr,
                                   "CP20932 fixture first difference at UTF-8 byte {} (actual {}, expected {})\n",
                                   mismatch.first - decoded->begin(), decoded->size(), expectedText.size());
            TestFiles::WriteBytes("cp20932.actual.utf8", *decoded);
        }
        Require(decoded == expectedText, "every single, pair and SS3 triple matches the actual original Open buffer");
        const auto saved = EncodeEucJp(*decoded);
        Require(saved.loss && saved.bytes == TestFiles::Bytes(fixtures / "cp20932.saved.bin"),
                "complete original Open buffer saves the actual original canonical and replacement bytes");
        const auto bmp = EncodeEucJp(TestFiles::Bytes(fixtures / "cp20932.bmp.utf8"));
        Require(bmp.loss && bmp.bytes == TestFiles::Bytes(fixtures / "cp20932.bmp.bin"),
                "every BMP non-surrogate scalar saves the independently captured original file bytes");
        Require(DecodeEucJp(TestFiles::Unhex("8fa1a1"), true) == "\u008f　" &&
                    !DecodeEucJp(TestFiles::Unhex("8fa2af"), true) && !DecodeEucJp(TestFiles::Unhex("8e"), true) &&
                    !DecodeEucJp(TestFiles::Unhex("a0"), true) && DecodeEucJp(TestFiles::Unhex("8eb6"), true) == "ｶ",
                "strict CP20932 keeps original SS2, SS3 and undefined-byte validation");
        Require(EncodeEucJp("˘丂").bytes == TestFiles::Unhex("a22fb021") && !EncodeEucJp("˘丂").loss,
                "original JIS X 0212 Save uses its distinct two-byte output without reporting loss");
        std::puts("PASS: original CP20932 public identity");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
