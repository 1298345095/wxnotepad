#include "diagnostics/print.h"
#include "single_byte_codec_helpers.h"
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
            TestSingleByteCodec::CheckCapturedPage(fixtures, allBytes, page);
        }
        std::puts("PASS: six original EBCDIC public codecs, exact all-byte mappings and loss");
    } catch (const std::exception& error) {
        DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
        return 1;
    }
}
