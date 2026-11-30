#include "diagnostics/print.h"
#include "single_byte_codec_helpers.h"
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
            TestSingleByteCodec::CheckCapturedPage(fixtures, allBytes, page);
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
