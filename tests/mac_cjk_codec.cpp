#include "diagnostics/print.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/mac_cjk_codec.h"
#include "file_helpers.h"
#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

int main() {
    try {
        for (const int page : std::array{10008, 10002, 10001, 10003}) {
            const auto choice = DefaultEncodingChoice(page);
            if (!choice || choice->systemDefault || choice->systemOem || EncodingSetting(*choice) != page)
                throw std::runtime_error("Mac CJK numeric identity resolves distinctly: " + std::to_string(page));
            const std::filesystem::path fixtures(MAC_CJK_FIXTURES);
            const auto prefix = "cp" + std::to_string(page);
            const auto original = TestFiles::Bytes(fixtures / (prefix + ".utf8"));
            if (DecodeMacCjk(TestFiles::Bytes(fixtures / "all-single-pairs.bin"), choice->encoding) != original)
                throw std::runtime_error("All single/pair Open bytes match pinned original CP" + std::to_string(page));
            const auto encoded = EncodeMacCjk(original, choice->encoding);
            if (encoded.loss || encoded.bytes != TestFiles::Bytes(fixtures / (prefix + ".saved.bin")))
                throw std::runtime_error("Canonical original Save bytes match CP" + std::to_string(page));
            const auto loss = EncodeMacCjk("A€∞Ā中😀\ue000\r\n", choice->encoding);
            if (!loss.loss || loss.bytes != TestFiles::Bytes(fixtures / (prefix + ".loss.bin")))
                throw std::runtime_error("Original no-best-fit loss matches CP" + std::to_string(page));
            const auto strict = TestFiles::Bytes(fixtures / (prefix + ".strict.bin"));
            size_t index = 0;
            for (unsigned value = 0; value < 256; ++value) {
                const std::string input(1, static_cast<char>(value));
                if (DecodeMacCjk(input, choice->encoding, true).has_value() != (strict.at(index++) != 0))
                    throw std::runtime_error("Original strict single-byte validity matches CP" + std::to_string(page));
            }
            for (unsigned value = 0; value < 65536; ++value) {
                const std::string input{static_cast<char>(value >> 8), static_cast<char>(value)};
                if (DecodeMacCjk(input, choice->encoding, true).has_value() != (strict.at(index++) != 0))
                    throw std::runtime_error("Original strict two-byte validity matches CP" + std::to_string(page));
            }
        }
        const auto iso2022CnChoice = DefaultEncodingChoice(50229);
        if (MatchSourceEncoding("x-mac-japanese").encoding != DefaultEncodingChoice(10001)->encoding ||
            !iso2022CnChoice.has_value() || MatchSourceEncoding("ISO-2022-CN").encoding != iso2022CnChoice->encoding)
            throw std::runtime_error("Mac Japanese and ISO-2022-CN retain their distinct supported identities");
        std::puts("PASS: four original Mac CJK mappings, canonical Save/loss, exhaustive strict validity, "
                  "supported x-mac-japanese CP10001 and ISO-2022-CN CP50229");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
