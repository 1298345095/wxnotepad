#include "diagnostics/print.h"
#include "document/encoding/encoding_detection.h"
#include "document/encoding/utf7_hz_codec.h"
#include "file_helpers.h"
#include <cstdio>
#include <fstream>
#include <string_view>
#include <stdexcept>

namespace {
void DecodeFixtures(const std::filesystem::path& fixtures, int page) {
    const auto prefix = "cp" + std::to_string(page);
    std::ifstream stream(fixtures / (prefix + ".decode.tsv"));
    if (!stream) throw std::runtime_error("independent original/native decode fixture opens");
    std::string row;
    while (std::getline(stream, row)) {
        const auto separator = row.find('\t');
        const auto input = row.substr(0, separator);
        const auto expected = TestFiles::Unhex(std::string_view(row).substr(separator + 1));
        const auto actual = page == 65000 ? DecodeUtf7(TestFiles::Unhex(input)) : DecodeHz(TestFiles::Unhex(input));
        if (actual != expected) throw std::runtime_error(prefix + " native/original decoding differs at " + input);
    }
}
} // namespace

int main() {
    try {
        for (const auto* alias : {"utf7", "hz"}) {
            const auto source = MatchSourceEncoding(alias);
            if (!source.encoding || source.unsupportedCodePage.has_value())
                throw std::runtime_error("original UTF7/HZ alias selects its true delivered codec");
        }
        const std::filesystem::path fixtures(UTF7_HZ_FIXTURES);
        for (const auto page : {65000, 52936}) {
            const auto choice = DefaultEncodingChoice(page);
            if (!choice || EncodingSetting(*choice) != (page == 65000 ? 8 : page))
                throw std::runtime_error("UTF7/HZ preserve original persisted settings 8/52936");
            const auto prefix = "cp" + std::to_string(page);
            DecodeFixtures(fixtures, page);
            const auto bmp = TestFiles::Bytes(fixtures / (prefix + ".bmp.utf8"));
            const auto encoded = page == 65000 ? EncodeUtf7(bmp) : EncodeHz(bmp);
            if (encoded.bytes != TestFiles::Bytes(fixtures / (prefix + ".bmp.bin")) ||
                encoded.loss != (page == 52936)) {
                TestFiles::WriteBytes(prefix + ".actual.bmp.bin", encoded.bytes);
                throw std::runtime_error(prefix + " independently captured full BMP Save differs");
            }
        }
        std::ifstream stream(fixtures / "hz.encode.tsv");
        if (!stream) throw std::runtime_error("native HZ state/NUL/mixed EOL encode fixture opens");
        std::string row;
        while (std::getline(stream, row)) {
            const auto separator = row.find('\t');
            const auto text = TestFiles::Unhex(std::string_view(row).substr(0, separator));
            const auto expected = TestFiles::Unhex(std::string_view(row).substr(separator + 1));
            if (EncodeHz(text).bytes != expected)
                throw std::runtime_error("native HZ state/NUL/mixed EOL encoding differs at " +
                                         row.substr(0, separator));
        }
        std::puts("PASS: UTF7/HZ original public codec identities");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
