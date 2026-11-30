#include "document/encoding/single_byte_codec.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

int main() {
    try {
        const std::filesystem::path fixtures(MAC_SINGLE_BYTE_FIXTURES);
        constexpr std::array pages = {10000, 10029, 10004, 10082, 10007, 10006,
                                      10005, 10079, 10021, 10081, 10010, 10017};
        const auto allBytes = TestFiles::Bytes(fixtures / "all256.bin");
        for (const int page : pages) {
            const auto require = [page](bool value, const char* message) {
                if (!value) throw std::runtime_error(std::to_string(page) + ": " + message);
            };
            const auto choice = DefaultEncodingChoice(page);
            require(choice.has_value(), "original Macintosh numeric identity resolves");
            require(!choice->systemDefault && !choice->systemOem && EncodingSetting(*choice) == page,
                    "explicit Macintosh identity stays distinct from native ANSI/OEM");
            require(IsSingleByteEncoding(choice->encoding), "Macintosh identity has a single-byte codec");
            const auto prefix = "cp" + std::to_string(page);
            const auto original = TestFiles::Bytes(fixtures / (prefix + ".utf8"));
            require(DecodeSingleByte(allBytes, choice->encoding) == original,
                    "every byte including NUL and undefined positions matches pinned original Open");
            const auto encoded = EncodeSingleByte(original, choice->encoding);
            require(!encoded.loss && encoded.bytes == TestFiles::Bytes(fixtures / (prefix + ".saved.bin")),
                    "original Unicode saves using canonical original reverse mappings");
            const auto loss = EncodeSingleByte("A€∞Ā中😀\ue000\r\n", choice->encoding);
            require(loss.loss && loss.bytes == TestFiles::Bytes(fixtures / (prefix + ".loss.bin")),
                    "loss and per-UTF-16-unit substitution match pinned original Save");
        }
        EncodingOptions options;
        options.defaultEncoding = 1252;
        const auto declared =
            DetectEncoding("mac-arabic.txt", "# coding: x-mac-arabic\n\x80\xa4", std::nullopt, options);
        if (declared.encoding != FileEncoding::Windows1252)
            throw std::runtime_error("original strict declaration rejects Mac Arabic undefined byte A4");
        std::puts("PASS: twelve original Macintosh codecs, exact all-byte mappings, canonical Save and loss");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
