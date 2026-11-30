#ifndef WXNOTEPAD_TESTS_SINGLE_BYTE_CODEC_HELPERS_H
#define WXNOTEPAD_TESTS_SINGLE_BYTE_CODEC_HELPERS_H

#include "document/encoding/single_byte_codec.h"
#include "file_helpers.h"
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace TestSingleByteCodec {
inline void CheckCapturedPage(const std::filesystem::path& fixtures, std::string_view allBytes, int page) {
    const auto require = [page](bool value, const char* message) {
        if (!value) throw std::runtime_error(std::to_string(page) + ": " + message);
    };
    const auto choice = DefaultEncodingChoice(page);
    require(choice.has_value(), "original numeric identity resolves");
    require(!choice->systemDefault && !choice->systemOem && EncodingSetting(*choice) == page,
            "explicit identity remains distinct from native ANSI/OEM");
    require(IsSingleByteEncoding(choice->encoding), "explicit identity has a single-byte codec");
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
} // namespace TestSingleByteCodec

#endif // WXNOTEPAD_TESTS_SINGLE_BYTE_CODEC_HELPERS_H
