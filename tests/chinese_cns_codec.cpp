#include "document/encoding/encoding_detection.h"
#include "document/encoding/chinese_codec.h"
#include "file_helpers.h"
#include <cstdio>
#include <filesystem>
#include <stdexcept>
int main() {
    try {
        const auto choice = DefaultEncodingChoice(20000);
        if (!choice || EncodingSetting(*choice) != 20000 ||
            MatchSourceEncoding("x-Chinese-CNS").encoding != choice->encoding) {
            std::fputs("FAIL: original Chinese CNS code page 20000 is independently selectable\n", stderr);
            return 1;
        }
        const auto encoding = choice->encoding;
        const std::filesystem::path fixtures(CHINESE_CNS_FIXTURES);
        if (DecodeChinese(TestFiles::Unhex("a121c4a1c4a38ea2a1a1"), encoding) != "乂一丁\u008e㊣?")
            throw std::runtime_error("CNS low-trail plane 2 differs from EUC-TW SS2 and Big5");
        if (DecodeChinese(TestFiles::Bytes(fixtures / "all-sequences.bin"), encoding) !=
            TestFiles::Bytes(fixtures / "cp20000.utf8"))
            throw std::runtime_error("Every original CNS byte sequence has its captured Open result");
        for (const auto* name : {"cp20000", "cp20000.bmp", "cp20000.controls"}) {
            const auto original = TestFiles::Bytes(fixtures / (std::string(name) + ".utf8"));
            const auto encoded = EncodeChinese(original, encoding);
            const auto suffix = std::string(name) == "cp20000.bmp" ? ".bin" : ".saved.bin";
            if (encoded.bytes != TestFiles::Bytes(fixtures / (std::string(name) + suffix)))
                throw std::runtime_error("Original CNS Save bytes match exhaustive mapping and boundaries");
        }
        const auto loss = EncodeChinese("一丁€∞Ā中😀\ue000\r\n", encoding);
        if (!loss.loss || loss.bytes != TestFiles::Bytes(fixtures / "cp20000.loss.bin"))
            throw std::runtime_error("Original CNS substitution and per-UTF16-unit loss are preserved");
        const auto strict = TestFiles::Bytes(fixtures / "cp20000.strict.bin");
        size_t index = 0;
        for (unsigned value = 0; value < 256; ++value) {
            const std::string input(1, static_cast<char>(value));
            if (DecodeChinese(input, encoding, true).has_value() != (strict.at(index++) != 0))
                throw std::runtime_error("CNS strict single-byte validity matches independent NLS");
        }
        for (unsigned value = 0; value < 65536; ++value) {
            const std::string input{static_cast<char>(value >> 8), static_cast<char>(value)};
            if (DecodeChinese(input, encoding, true).has_value() != (strict.at(index++) != 0))
                throw std::runtime_error("CNS strict two-byte validity matches independent NLS");
        }
        if (!DecodeChinese({}, encoding).has_value() || EncodeChinese({}, encoding).loss)
            throw std::runtime_error("Empty CNS conversion is lossless");
        std::puts("PASS: CNS identity, original mappings, canonical Save/loss, NUL and exhaustive strict validity");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
