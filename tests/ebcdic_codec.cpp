#include "document/encoding/single_byte_codec.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

int main() {
    try {
        const std::filesystem::path fixtures(EBCDIC_FIXTURES);
        constexpr std::array pages = {37, 1140, 500, 870, 875, 1026};
        const auto allBytes = TestFiles::Bytes(fixtures / "all256.bin");
        for (const int page : pages) {
            const auto choice = DefaultEncodingChoice(page);
            const auto require = [page](bool value, const char* message) {
                if (!value) throw std::runtime_error(std::to_string(page) + ": " + message);
            };
            require(choice.has_value(), "original numeric identity resolves");
            require(!choice->systemDefault && !choice->systemOem && EncodingSetting(*choice) == page,
                    "explicit EBCDIC identity remains distinct from native ANSI/OEM");
            require(IsSingleByteEncoding(choice->encoding), "explicit EBCDIC identity has a single-byte codec");
            const auto prefix = "cp" + std::to_string(page);
            const auto original = TestFiles::Bytes(fixtures / (prefix + ".utf8"));
            require(DecodeSingleByte(allBytes, choice->encoding) == original,
                    "every byte, including NUL and undefined positions, matches pinned original Open");
            const auto encoded = EncodeSingleByte(original, choice->encoding);
            require(!encoded.loss && encoded.bytes == TestFiles::Bytes(fixtures / (prefix + ".saved.bin")),
                    "all-byte original Unicode saves with original reverse mappings");
            const auto loss = EncodeSingleByte("A€∞Ā中😀\ue000\r\n", choice->encoding);
            require(loss.loss && loss.bytes == TestFiles::Bytes(fixtures / (prefix + ".loss.bin")),
                    "loss flag and per-UTF-16-unit substitution match original Save");
        }
        std::puts("PASS: six original EBCDIC public codecs, exact all-byte mappings and loss");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
