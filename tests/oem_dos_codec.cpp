#include "document/encoding/single_byte_codec.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

int main() {
    try {
        const std::filesystem::path fixtures(OEM_DOS_FIXTURES);
        constexpr std::array pages = {850, 858, 852, 720, 864, 775, 855, 866, 863, 737, 869, 862, 861, 865, 860, 857};
        const auto allBytes = TestFiles::Bytes(fixtures / "all256.bin");
        for (const int page : pages) {
            const auto choice = DefaultEncodingChoice(page);
            const auto require = [page](bool value, const char* message) {
                if (!value) throw std::runtime_error(std::to_string(page) + ": " + message);
            };
            require(choice.has_value(), "original numeric identity resolves");
            require(!choice->systemDefault && !choice->systemOem && EncodingSetting(*choice) == page,
                    "explicit DOS identity remains distinct from native ANSI/OEM");
            require(IsSingleByteEncoding(choice->encoding), "explicit DOS identity has a single-byte codec");
            const auto oem = DetectQuickReloadEncoding("\x{da}\x{c4}\x{bf}\r\n", QuickReloadEncoding::Oem, {},
                                                       NativeSourceCodePages{1252, 1252, static_cast<unsigned>(page)});
            require(oem.encoding == choice->encoding && oem.systemOem && !oem.systemDefault,
                    "OEM quick reload resolves the native page while preserving its separate identity");
            EncodingOptions options;
            options.defaultEncoding = page;
            const auto nfo = DetectEncoding("art.nfo", "\x{da}\x{c4}\x{bf}\r\n", std::nullopt, options);
            const auto diz = DetectEncoding("art.DIZ", "\x{da}\x{c4}\x{bf}\r\n", std::nullopt, options);
            require(nfo.encoding == FileEncoding::Dos437 && diz.encoding == FileEncoding::Dos437 && !nfo.systemOem,
                    "NFO/DIZ original filename preference remains explicit DOS-437");
            const auto explicitNfo = DetectEncoding("art.nfo", "\x{da}\x{c4}\x{bf}\r\n", choice->encoding, options);
            require(explicitNfo.encoding == choice->encoding && !explicitNfo.systemOem,
                    "explicit DOS source overrides NFO preference without becoming native OEM");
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
        std::puts("PASS: sixteen original OEM/DOS public codecs, exact all-byte mappings and loss");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
