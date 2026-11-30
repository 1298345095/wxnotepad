#include "document/encoding/single_byte_codec.h"
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {
std::string Bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("missing independent codec fixture");
    return {std::istreambuf_iterator<char>(input), {}};
}
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
} // namespace
int main() {
    try {
        const std::filesystem::path fixtures(SINGLE_BYTE_FIXTURES);
        const auto all = Bytes(fixtures / "all256.bin");
        constexpr std::array pages = {28592, 28593, 28594, 28595, 28596, 28597, 28598, 28599,
                                      28600, 28603, 28604, 28606, 38596, 38598, 20866, 21866};
        for (const int page : pages) {
            const auto choice = DefaultEncodingChoice(page);
            Require(choice.has_value() && IsSingleByteEncoding(choice->encoding),
                    "original numeric identity resolves to a single-byte public codec");
            const auto prefix = "cp" + std::to_string(page);
            const auto text = Bytes(fixtures / (prefix + ".utf8"));
            Require(DecodeSingleByte(all, choice->encoding) == text,
                    "public decode matches independent all256 including NUL and undefined positions");
            const auto encoded = EncodeSingleByte(text, choice->encoding);
            Require(!encoded.loss && encoded.bytes == Bytes(fixtures / (prefix + ".saved.bin")),
                    "public encode preserves independently captured original reverse mapping");
            const auto loss = EncodeSingleByte("A€∞Ā中😀\ue000\r\n", choice->encoding);
            Require(loss.loss && loss.bytes == Bytes(fixtures / (prefix + ".loss.bin")),
                    "public encode flags loss and preserves independently captured UTF16-unit substitution");
            std::printf("PASS: public CP%d original decode, encode, loss and NUL\n", page);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
