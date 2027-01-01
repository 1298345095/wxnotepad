#include "support.h"
#include "syntax/syntax_detection.h"
#include <algorithm>
#include <array>
#include <utility>

namespace {
constexpr size_t HeaderBytes = 4;
enum class SyntaxFlag : unsigned {
    AutoSelect = 1,
    NoCgiGuess = 2,
    NoHtmlGuess = 4,
    NoAutoDetection = 8,
    DosEncoding = 16,
    UseCustomExtension = 32,
    UseFavorites = 64,
    UseFileMode = 128
};

constexpr bool HasFlag(unsigned flags, SyntaxFlag flag) {
    return (flags & std::to_underlying(flag)) != 0;
}
constexpr std::array paths = {
    "sample.txt",  "sample.m",  "sample.r",    "sample.cgi",  "sample.fcgi",  "sample.xml",     "sample.asp",
    "sample.aspx", "sample.in", "sample.m.in", "sample.r.in", "sample.html",  "CMakeLists.txt", "CMakeCache.txt",
    "Makefile",    ".bashrc",   ".profile",    ".hidden",     "my.ini",       "my.cnf",         "httpd.conf",
    ".htaccess",   "Rakefile",  "Cakefile",    "noext",       "sample.custom"};
constexpr std::array markupDialects = {SyntaxLanguage::Html,  SyntaxLanguage::Xsd,    SyntaxLanguage::AspxCs,
                                       SyntaxLanguage::AspVb, SyntaxLanguage::AspxVb, SyntaxLanguage::AspJs,
                                       SyntaxLanguage::Jsp};

bool ValidLanguage(SyntaxLanguage language) {
    return std::to_underlying(language) < std::to_underlying(SyntaxLanguage::Count);
}

bool SameSyntax(const std::optional<DetectedSyntax>& first, const std::optional<DetectedSyntax>& second) {
    if (first.has_value() != second.has_value()) return false;
    if (!first) return true;
    return first->schemeLanguage == second->schemeLanguage && first->markupDialect == second->markupDialect;
}

wxString Utf8OrLatin1(std::string_view bytes) {
    auto text = wxString::FromUTF8(bytes.data(), bytes.size());
    if (text.empty() && !bytes.empty()) text = wxString(bytes.data(), wxConvISO8859_1, bytes.size());
    return text;
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < HeaderBytes) return 0;
    Fuzz::InitializeWx();

    const unsigned flags = data[0];
    const unsigned sliceBits = data[3];
    const auto languageCount = static_cast<size_t>(std::to_underlying(SyntaxLanguage::Count));
    const auto chosenLanguage = static_cast<SyntaxLanguage>(data[2] % languageCount);
    auto remaining = Fuzz::Bytes(data + HeaderBytes, size - HeaderBytes);

    const auto takeSlice = [&](size_t limit) {
        const auto length = std::min(limit, remaining.size());
        const auto slice = remaining.substr(0, length);
        remaining.remove_prefix(length);
        return slice;
    };

    wxString path;
    if (const auto index = data[1] % (paths.size() + 1); index < paths.size()) {
        path = wxString::FromUTF8(paths[index]);
    } else {
        path = Utf8OrLatin1(takeSlice(static_cast<size_t>(sliceBits & 31U)));
    }

    SyntaxDetectionOptions options;
    options.autoSelect = HasFlag(flags, SyntaxFlag::AutoSelect);
    options.noCgiGuess = HasFlag(flags, SyntaxFlag::NoCgiGuess);
    options.noHtmlGuess = HasFlag(flags, SyntaxFlag::NoHtmlGuess);
    options.noAutoDetection = HasFlag(flags, SyntaxFlag::NoAutoDetection);
    options.defaultLanguage = chosenLanguage;

    if (HasFlag(flags, SyntaxFlag::UseCustomExtension)) {
        options.extensions[chosenLanguage] = Utf8OrLatin1(takeSlice(static_cast<size_t>((sliceBits >> 2U) & 31U)));
    }
    if (HasFlag(flags, SyntaxFlag::UseFavorites)) {
        options.favoriteSchemes = Utf8OrLatin1(takeSlice(static_cast<size_t>((sliceBits >> 3U) & 31U)));
    }

    std::string_view fileMode;
    if (HasFlag(flags, SyntaxFlag::UseFileMode)) {
        fileMode = takeSlice(static_cast<size_t>(sliceBits & 31U));
    }

    const bool dosEncoding = HasFlag(flags, SyntaxFlag::DosEncoding);
    const auto prefix = remaining;

    const auto docType = DetectMarkupDocType(prefix);
    Fuzz::Check(docType == DetectMarkupDocType(prefix), "markup DOCTYPE sniffing is deterministic");
    if (docType) {
        Fuzz::Check(std::ranges::find(markupDialects, *docType) != markupDialects.end(),
                    "markup DOCTYPE sniffing only returns valid markup dialects");
    }

    const auto pathLanguage = LanguageForPath(path, options.extensions, options.favoriteSchemes);
    Fuzz::Check(pathLanguage == LanguageForPath(path, options.extensions, options.favoriteSchemes),
                "path language lookup is deterministic");
    Fuzz::Check(ValidLanguage(pathLanguage), "path language lookup returns a valid catalog entry");

    const auto detected = DetectLanguage(path, prefix, options, fileMode, dosEncoding);
    Fuzz::Check(SameSyntax(detected, DetectLanguage(path, prefix, options, fileMode, dosEncoding)),
                "syntax detection is deterministic");
    if (detected) {
        Fuzz::Check(ValidLanguage(detected->schemeLanguage), "detected scheme language is valid");
        if (detected->markupDialect)
            Fuzz::Check(ValidLanguage(*detected->markupDialect), "detected markup dialect is valid");
    }
    if (!options.autoSelect && fileMode.empty() && !dosEncoding && options.noAutoDetection) {
        Fuzz::Check(!detected.has_value(),
                    "disabling autoSelect, fileMode, dosEncoding and auto-detection yields no scheme");
    }
    return 0;
}
