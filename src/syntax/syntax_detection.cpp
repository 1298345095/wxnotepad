#include "syntax/syntax_detection.h"
#include "syntax/scheme_favorites.h"
#include <wx/filename.h>
#include <wx/tokenzr.h>
#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace {
#include "syntax/generated/detection_extensions.h"

bool Space(char ch) {
    return ch == ' ' || (ch >= '\t' && ch <= '\r');
}

wxString FileExtension(const wxString& path) {
    // PathFindExtension treats the leading dot in a dotfile as its extension.
    const auto name = wxFileName(path).GetFullName();
    return name.Contains('.') ? name.AfterLast('.') : wxString{};
}

std::string_view InterpreterToken(std::string_view text, size_t& position) {
    while (position < text.size() && (text[position] == ' ' || text[position] == '\t'))
        ++position;
    size_t name = position;
    while (position < text.size() && text[position] && !Space(text[position])) {
        if (text[position] == '/' || text[position] == '\\') name = position + 1;
        ++position;
    }
    return text.substr(name, position - name);
}

std::optional<SyntaxLanguage> InterpreterLanguage(std::string_view letters) {
    using enum SyntaxLanguage;
    if (letters.starts_with("py") || letters.starts_with("ipy")) return Python;
    if (letters.starts_with("tcsh") || letters.starts_with("csh")) return CShell;
    for (const auto* shell : {"bash", "dash", "ash", "zsh", "ksh", "sh"}) {
        if (letters.starts_with(shell)) return Bash;
    }
    if (letters.starts_with("groovy")) return Groovy;
    if (letters.starts_with("scala")) return Scala;
    if (letters.starts_with("escript")) return Erlang;
    if (letters.starts_with("awk") || letters.starts_with("gawk") || letters.starts_with("nawk")) return Awk;
    if (letters.starts_with("php")) return Php;
    // The pinned Rscript comparison follows lowercase conversion and uses an
    // uppercase R, so it cannot match. Preserve that original behavior.
    if (letters.starts_with("ruby")) return Ruby;
    if (letters.starts_with("perl")) return Perl;
    if (letters.starts_with("tcl") || letters.starts_with("wish")) return Tcl;
    if (letters.starts_with("node")) return JavaScript;
    if (letters.starts_with("lua") || letters.starts_with("wlua")) return Lua;
    return std::nullopt;
}

// Adapted from Notepad4 89b8b36 Styles.cpp::Style_SniffShebang.
// The original prefix/token rules accept py*/ipy* and do not parse env options or quotes.
std::optional<SyntaxLanguage> SniffInterpreter(std::string_view text) {
    text = text.substr(0, SyntaxDetectionLimits::PrefixBytes);
    if (!text.starts_with("#!")) return std::nullopt;
    size_t position = 2;
    auto name = InterpreterToken(text, position);
    if (name.starts_with("env") || name.starts_with("winpty")) name = InterpreterToken(text, position);
    std::string letters;
    for (const auto ch : name) {
        const char lower = static_cast<char>(ch | 0x20);
        if (lower < 'a' || lower > 'z') break;
        letters += lower;
    }
    return InterpreterLanguage(letters);
}

} // namespace

// Adapted from pinned Styles.cpp::Style_GetDocTypeLanguage. Its 4000-byte
// header lookup precedes the ASP language directive and does not parse XML.
std::optional<SyntaxLanguage> DetectMarkupDocType(std::string_view text) {
    using enum SyntaxLanguage;
    std::string lower(text.substr(0, SyntaxDetectionLimits::DocTypeBytes));
    for (auto& ch : lower) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    auto position = lower.find("<!doctype");
    if (position != std::string::npos) {
        auto type = std::string_view(lower).substr(position + 9);
        while (!type.empty() && Space(type.front()))
            type.remove_prefix(1);
        if (type.starts_with("html")) return Html;
        // The original schema check is case-sensitive.
        if (text.substr(lower.size() - type.size()).starts_with("schema")) return Xsd;
    }
    position = text.find("<%@");
    if (position == std::string_view::npos) return std::nullopt;
    position = lower.find("language", position + 3);
    if (position == std::string::npos) return std::nullopt;
    auto language = std::string_view(lower).substr(std::min(position + 9, lower.size()));
    while (!language.empty() && (language.front() == ' ' || language.front() == '=' || language.front() == '"'))
        language.remove_prefix(1);
    if (language.starts_with("c#")) return AspxCs;
    if (language.starts_with("vbscript")) return AspVb;
    if (language.starts_with("vb")) return AspxVb;
    if (language.starts_with("jscript") || language.starts_with("javascript")) return AspJs;
    if (language.starts_with("java")) return Jsp;
    return std::nullopt;
}

namespace {
enum class FilenameMatch : uint8_t { Unknown, Config };
constexpr size_t CppPreprocessorKeywords = 2;
constexpr size_t CppObjectiveCDirectives = 3;
bool OriginalCppKeyword(std::string_view text, size_t group = CppPreprocessorKeywords) {
    if (text.empty() || text.front() < 'a' || text.front() > 'z') return false;
    const auto length = text.find_first_not_of("abcdefghijklmnopqrstuvwxyz_");
    if (length < text.size()) {
        const auto next = text[length];
        if ((next >= 'A' && next <= 'Z') || (next >= '0' && next <= '9')) return false;
    }
    std::string keyword = " ";
    keyword.append(text.substr(0, length));
    keyword += ' ';
    // MatchCPPKeyword permits at most 28 letters/underscores after its leading space.
    if (std::min(length, text.size()) > 28) return false;
    const auto keywords = SyntaxFor(SyntaxLanguage::Cpp).keywords[group].text;
    return std::string_view(keywords).find(keyword) != std::string_view::npos;
}

struct ContentEvidence {
    int cppCount = 0;
    int sharpCount = 0;
    bool maybeIni = false;
    bool maybeJson = false;
    bool notJson = false;
    unsigned shellWord = 0;
};

char ContentCharacter(std::string_view text, size_t index) {
    return index < text.size() ? text[index] : char{};
}
void SkipContentIndentation(std::string_view text, size_t& position) {
    while (ContentCharacter(text, position) == ' ' || ContentCharacter(text, position) == '\t')
        ++position;
}
void CollectShellEvidence(std::string_view text, size_t position, ContentEvidence& evidence) {
    if (evidence.shellWord == 3) return;
    const auto tail = text.substr(position);
    if (!(tail.starts_with("if") || tail.starts_with("fi") || tail.starts_with("do"))) return;
    if (static_cast<unsigned char>(ContentCharacter(text, position + 2)) <= ' ')
        evidence.shellWord |= ContentCharacter(text, position) == 'f' ? 2U : 1U;
    else if (tail.starts_with("done") && static_cast<unsigned char>(ContentCharacter(text, position + 4)) <= ' ')
        evidence.shellWord |= 2U;
}

std::optional<SyntaxLanguage> CollectContentLine(std::string_view text, size_t& position, bool shebang,
                                                 ContentEvidence& evidence) {
    if (ContentCharacter(text, position) == '[') {
        evidence.maybeIni = true;
        return std::nullopt;
    }
    if (text.substr(position).starts_with("---") && Space(ContentCharacter(text, position + 3))) {
        position += 3;
        SkipContentIndentation(text, position);
        const char next = ContentCharacter(text, position);
        if (Space(next) || next == '#' || next == '%') return SyntaxLanguage::Yaml;
        return std::nullopt;
    }
    SkipContentIndentation(text, position);
    const char next = ContentCharacter(text, position);
    switch (next) {
    case '#':
        if (!(position == 0 && shebang)) {
            ++position;
            SkipContentIndentation(text, position);
            if (OriginalCppKeyword(text.substr(position)))
                ++evidence.cppCount;
            else
                ++evidence.sharpCount;
        }
        break;
    case '/':
        ++position;
        if (ContentCharacter(text, position) == '/' || ContentCharacter(text, position) == '*') {
            ++evidence.cppCount;
            if (!evidence.sharpCount) return SyntaxLanguage::Cpp;
        }
        break;
    case '{':
    case '}':
    case '[':
        evidence.maybeJson = true;
        break;
    case '"':
        evidence.maybeJson |= evidence.maybeIni;
        break;
    default:
        evidence.notJson |= next != char{};
        CollectShellEvidence(text, position, evidence);
        break;
    }
    return std::nullopt;
}

// Pinned Styles.cpp::Style_AutoDetect; use the original lexical priorities.
std::optional<SyntaxLanguage> SniffOriginalContent(std::string_view text, bool dotFile) {
    using enum SyntaxLanguage;
    text = text.substr(0, SyntaxDetectionLimits::DocTypeBytes);
    text = text.substr(0, text.find(char{}));
    const bool shebang = text.starts_with("#!");
    ContentEvidence evidence;
    size_t position = 0;
    while (position < text.size()) {
        if (const auto detected = CollectContentLine(text, position, shebang, evidence)) return detected;
        position = text.find_first_of("\r\n", position);
        if (position == std::string_view::npos) break;
        while (ContentCharacter(text, position) == '\r' || ContentCharacter(text, position) == '\n')
            ++position;
    }
    if (evidence.cppCount > evidence.sharpCount && !(shebang || dotFile)) return Cpp;
    if (evidence.sharpCount) return shebang || evidence.shellWord == 3 ? Bash : Config;
    if (evidence.maybeJson && !evidence.notJson) return Json;
    if (evidence.maybeIni) return Ini;
    if (dotFile) return Config;
    if (evidence.maybeJson) return Cpp;
    return std::nullopt;
}

std::optional<SyntaxLanguage> SniffRebol(std::string_view text) {
    const auto head = text.substr(0, 8);
    if (head.size() < 6 || !(head[5] == ' ' || head[5] == '\t' || head[5] == '[')) return std::nullopt;
    std::string word(head.substr(0, 5));
    for (char& ch : word)
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return word == "rebol" ? std::optional{SyntaxLanguage::Rebol} : std::nullopt;
}

std::optional<SyntaxLanguage> SniffMatlabLine(std::string_view text, bool first) {
    using enum SyntaxLanguage;
    switch (text.front()) {
    case '#': {
        if (first && text.starts_with("#!")) return std::nullopt;
        auto word = text.substr(1);
        while (!word.empty() && (word.front() == ' ' || word.front() == '\t'))
            word.remove_prefix(1);
        return OriginalCppKeyword(word) ? Cpp : Octave;
    }
    case '(':
        if (text.starts_with("(*")) return Mathematica;
        break;
    case '@':
        return OriginalCppKeyword(text.substr(1), CppObjectiveCDirectives) ? Cpp : Matlab;
    case '/':
        if (text.starts_with("//") || text.starts_with("/*")) return Cpp;
        break;
    case 'f':
        if (text.starts_with("function") && text.size() > 8 && (Space(text[8]) || text[8] == '[')) return Matlab;
        break;
    case 'c':
        if (text.starts_with("classdef") && text.size() > 8 && Space(text[8])) return Matlab;
        break;
    case '%':
        return Matlab;
    default:
        break;
    }
    return std::nullopt;
}

// Style_MatchLexer tests ambiguous one-letter suffixes before associations,
// including before configured favorites and extension overrides.
std::optional<SyntaxLanguage> SniffAmbiguousSuffix(const wxString& extension, std::string_view text) {
    if (extension == "r") return SniffRebol(text);
    if (extension != "m") return std::nullopt;
    text = text.substr(0, SyntaxDetectionLimits::DocTypeBytes);
    const auto* first = text.data();
    while (!text.empty()) {
        while (!text.empty() && Space(text.front()))
            text.remove_prefix(1);
        if (text.empty() || text.front() == char{}) break;
        if (const auto detected = SniffMatlabLine(text, text.data() == first)) return detected;
        const auto newline = text.find_first_of("\r\n");
        if (newline == std::string_view::npos) break;
        text.remove_prefix(newline + 1);
    }
    return std::nullopt;
}

bool MarkupNameStart(unsigned char ch) {
    return ch >= 128 || ch == '!' || ch == '?' || ch == '/' || ch == ':' || ch == '_' || ch == '-' || ch == '.' ||
           (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

std::optional<SyntaxLanguage> SniffMarkupFamily(std::string_view prefix, FilenameMatch match, bool noHtmlGuess) {
    using enum SyntaxLanguage;
    // Styles.cpp::Style_SetLexerFromFile: only unknown names and Config may
    // inspect markup, and Config only accepts the exact XML declaration.
    auto head = prefix.substr(0, SyntaxDetectionLimits::PrefixBytes);
    while (!head.empty() && Space(head.front()))
        head.remove_prefix(1);
    if (!head.starts_with("<")) return std::nullopt;
    if (head.starts_with("<?xml")) return Xml;
    if (match != FilenameMatch::Unknown) return std::nullopt;
    if (head.starts_with("<?php")) return Php;

    std::string lower(head);
    for (auto& ch : lower) {
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    if (lower.starts_with("<!doctype")) return Xml;
    if (lower.starts_with("<html")) return Html;
    if (noHtmlGuess || head.size() <= 1) return std::nullopt;
    if (lower.contains("<html")) return Html;
    if (MarkupNameStart(static_cast<unsigned char>(head[1]))) return Xml;
    return std::nullopt;
}
} // namespace

namespace {
SyntaxLanguage ExtensionDialect(SyntaxLanguage language, const wxString& extension) {
    using enum SyntaxLanguage;
    const auto catalog = SyntaxCatalog();
    if (language == Html && extension == "asp") return AspVb;
    if (language == Html && extension == "aspx") return AspxCs;
    if (language == VisualBasic && extension.length() == 3) return Vba;
    if (language == Matlab && extension == "m") return Matlab;
    // Keep delivered dialect identities when their canonical association
    // retains the suffix; custom suffixes use the canonical scheme.
    for (size_t index = catalog.size(); index-- > 0;) {
        const auto& definition = catalog[index];
        if (SyntaxSettingsLanguage(definition.language) != language) continue;
        for (const auto* candidate : definition.extensions)
            if (extension == candidate) return definition.language;
    }
    return language;
}

wxString AssociationExtensions(std::optional<SyntaxLanguage> language, std::string_view stockExtensions,
                               const SyntaxExtensions& extensions) {
    const auto catalog = SyntaxCatalog();
    auto effective = language ? SyntaxExtensionsFor(*language, extensions)
                              : wxString::FromUTF8(stockExtensions.data(), stockExtensions.size());
    if (language && !extensions.contains(*language)) {
        // Delivered dialects share the original canonical association slot.
        // An explicit replacement still replaces that whole scheme's list.
        for (const auto& definition : catalog) {
            if (definition.language == *language || SyntaxSettingsLanguage(definition.language) != *language) continue;
            for (const auto* candidate : definition.extensions)
                effective += ";" + wxString::FromUTF8(candidate);
        }
    }
    return effective;
}

std::optional<SyntaxLanguage> AssociatedLanguage(const wxString& extension, const SyntaxExtensions& extensions,
                                                 const wxString& favoriteSchemes, bool matchName = false) {
    auto associations = originalSyntaxAssociations;
    // Styles.cpp::Style_SetFavoriteSchemes keeps both text schemes fixed, then
    // moves each configured favorite ahead of the remaining original schemes.
    size_t favoriteIndex = 2;
    for (const int identity : OriginalFavoriteSchemeIds(favoriteSchemes)) {
        const auto first = associations.begin() + favoriteIndex;
        const auto found =
            std::find_if(first, associations.end(), [identity](const auto& item) { return item.first == identity; });
        if (found != associations.end()) {
            std::rotate(first, found, found + 1);
            ++favoriteIndex;
        }
    }
    for (const auto& [identity, stockExtensions] : associations) {
        const auto language = SyntaxFromOriginalSchemeId(identity);
        if (matchName) {
            if (language && wxString::FromUTF8(SyntaxSettingsSection(*language)).Lower().StartsWith(extension.Lower()))
                return language;
            continue;
        }
        const auto effective = AssociationExtensions(language, stockExtensions, extensions);
        wxStringTokenizer candidates(effective, "; \t\r\n", wxTOKEN_STRTOK);
        while (candidates.HasMoreTokens())
            if (extension.CmpNoCase(candidates.GetNextToken()) == 0)
                return language ? ExtensionDialect(*language, extension) : SyntaxLanguage::PlainText;
    }
    return std::nullopt;
}

} // namespace

namespace {
wxString AsciiFileExtension(const wxString& path) {
    auto extension = FileExtension(path);
    for (size_t index = 0; index < extension.length(); ++index) {
        const auto ch = extension[index].GetValue();
        if (ch >= 'A' && ch <= 'Z') extension[index] = ch + ('a' - 'A');
    }
    return extension;
}

std::optional<SyntaxLanguage> UnassociatedFilenameLanguage(const wxString& name, const wxString& lowerName) {
    using enum SyntaxLanguage;
    if (lowerName.StartsWith("readme")) return PlainText;
    if (lowerName.StartsWith("makefile") || lowerName.StartsWith("kbuild")) return Makefile;
    for (const auto* build : {"mozconfig", "apkbuild", "pkgbuild"}) {
        if (name.CmpNoCase(build) == 0) return Bash;
    }
    if (lowerName == "cakefile") return CoffeeScript;
    if (lowerName == "jamroot" || lowerName.StartsWith("jamfile")) return Jamfile;
    if (lowerName == "emakefile") return Erlang;
    if (lowerName.StartsWith("kconfig") || lowerName.StartsWith("doxyfile")) return Config;
    for (const auto* ruby : {"rakefile", "podfile", "steepfile"})
        if (name.CmpNoCase(ruby) == 0) return Ruby;
    return std::nullopt;
}

std::optional<SyntaxLanguage> AssociatedPathLanguage(const wxString& path, const SyntaxExtensions& extensions,
                                                     const wxString& favoriteSchemes) {
    using enum SyntaxLanguage;
    const auto name = wxFileName(path).GetFullName();
    // Pinned Styles.cpp::Style_GetLexerFromFile checks these .txt names first.
    if (name.CmpNoCase("CMakeLists.txt") == 0 || name.CmpNoCase("CMakeCache.txt") == 0) return CMake;
    if (const auto originalExtension = FileExtension(path);
        name.StartsWith(".") && (originalExtension.StartsWith("bash") || originalExtension == "profile"))
        return Bash;
    const auto extension = AsciiFileExtension(path);
    // Original MySQL settings use the generic Config scheme and remain eligible
    // for shebang/XML sniffing, rather than the Ini Config File association.
    const auto lowerName = name.Lower();
    if (lowerName.StartsWith("my") && (extension == "ini" || extension == "cnf")) return Config;
    if (const auto language = AssociatedLanguage(extension, extensions, favoriteSchemes)) {
        if (SyntaxSettingsLanguage(*language) == Config && (lowerName.StartsWith("httpd") || extension == "htaccess"))
            return ApacheConfig;
        return *language;
    }
    return UnassociatedFilenameLanguage(name, lowerName);
}
} // namespace

SyntaxLanguage LanguageForPath(const wxString& path, const SyntaxExtensions& extensions,
                               const wxString& favoriteSchemes) {
    return AssociatedPathLanguage(path, extensions, favoriteSchemes).value_or(SyntaxLanguage::PlainText);
}

namespace {
std::optional<SyntaxLanguage> FileModeLanguage(std::string_view mode, std::string_view prefix,
                                               const SyntaxDetectionOptions& options) {
    if (mode.empty()) return std::nullopt;
    const auto name = wxString::FromUTF8(mode.data(), mode.size());
    if (!options.noCgiGuess && (name.CmpNoCase("cgi") == 0 || name.CmpNoCase("fcgi") == 0)) {
        if (const auto interpreter = SniffInterpreter(prefix)) return interpreter;
    }
    if (options.autoSelect) {
        if (const auto ambiguous = SniffAmbiguousSuffix(name.Lower(), prefix)) return ambiguous;
    }
    if (const auto associated = AssociatedLanguage(name, options.extensions, options.favoriteSchemes))
        return SyntaxSettingsLanguage(*associated);
    if (name.length() >= 3) return AssociatedLanguage(name, options.extensions, options.favoriteSchemes, true);
    return std::nullopt;
}

std::optional<DetectedSyntax> DetectUnassociatedLanguage(const wxString& path, std::string_view prefix,
                                                         FilenameMatch match, const SyntaxDetectionOptions& options,
                                                         std::optional<SyntaxLanguage> interpreter,
                                                         std::optional<SyntaxLanguage> fileMode = {},
                                                         bool dosEncoding = false) {
    using enum SyntaxLanguage;
    if (auto markup = SniffMarkupFamily(prefix, match, options.noHtmlGuess)) {
        const auto dialect = DetectMarkupDocType(prefix);
        // Pinned Style_SetLexerFromFile promotes a prefix-selected XML
        // family only for WEB; other sniffed dialects retain that family.
        if (*markup == Xml && dialect == Html) markup = Html;
        return DetectedSyntax{*markup, dialect};
    }
    if (interpreter) return DetectedSyntax{*interpreter};
    if (match == FilenameMatch::Unknown) {
        if (fileMode) return DetectedSyntax{*fileMode};
        if (dosEncoding) return DetectedSyntax{AnsiArt};
        const bool dotFile = wxFileName(path).GetFullName().StartsWith(".");
        if (options.noAutoDetection) return dotFile ? std::optional{DetectedSyntax{Config}} : std::nullopt;
        if (const auto sniffed = SniffOriginalContent(prefix, dotFile)) return DetectedSyntax{*sniffed};
    }
    return match == FilenameMatch::Config ? std::optional{DetectedSyntax{Config}} : std::nullopt;
}
std::optional<DetectedSyntax> DetectAutomaticPath(const wxString& path, std::string_view prefix,
                                                  const SyntaxDetectionOptions& options,
                                                  std::optional<SyntaxLanguage> interpreter) {
    using enum SyntaxLanguage;
    auto extension = FileExtension(path).Lower();
    if (const auto ambiguous = SniffAmbiguousSuffix(extension, prefix)) return DetectedSyntax{*ambiguous};
    if ((extension == "cgi" || extension == "fcgi") && interpreter) return DetectedSyntax{*interpreter};
    auto language = AssociatedPathLanguage(path, options.extensions, options.favoriteSchemes);
    // Original .in handling recurses once before falling back to Shell. Config
    // results still pass through the subsequent XML/shebang sniffing stage.
    if (extension == "in") {
        const auto underlying = path.BeforeLast('.');
        const auto underlyingExtension = FileExtension(underlying).Lower();
        if (const auto ambiguous = SniffAmbiguousSuffix(underlyingExtension, prefix)) return DetectedSyntax{*ambiguous};
        if (const auto matched = AssociatedPathLanguage(underlying, options.extensions, options.favoriteSchemes)) {
            language = matched;
            extension = underlyingExtension;
        }
    }
    if (language && SyntaxSettingsLanguage(*language) == Config) {
        const auto sniffed = DetectUnassociatedLanguage(path, prefix, FilenameMatch::Config, options, interpreter);
        return sniffed && sniffed->schemeLanguage != Config ? sniffed : std::optional{DetectedSyntax{*language}};
    }
    if (language) {
        const auto canonical = SyntaxSettingsLanguage(*language);
        if ((canonical == Html || canonical == Xml) &&
            (extension == "asp" || extension == "aspx" || extension == "xml"))
            return DetectedSyntax{canonical, DetectMarkupDocType(prefix).value_or(*language)};
        return DetectedSyntax{*language};
    }
    return std::nullopt;
}
} // namespace

std::optional<DetectedSyntax> DetectLanguage(const wxString& path, std::string_view prefix,
                                             const SyntaxDetectionOptions& options, std::string_view fileMode,
                                             bool dosEncoding) {
    using enum SyntaxLanguage;
    if (!options.autoSelect) {
        // AutoSelect gates filename/markup/shebang stages, not file mode or the
        // final Style_AutoDetect stage. The original dotfile flag is unset here.
        if (const auto mode = FileModeLanguage(fileMode, prefix, options)) return DetectedSyntax{*mode};
        if (dosEncoding) return DetectedSyntax{AnsiArt};
        if (!options.noAutoDetection) {
            if (const auto sniffed = SniffOriginalContent(prefix, false)) return DetectedSyntax{*sniffed};
        }
        return std::nullopt;
    }
    const auto interpreter = options.noCgiGuess ? std::nullopt : SniffInterpreter(prefix);
    if (const auto detected = DetectAutomaticPath(path, prefix, options, interpreter)) return detected;
    return DetectUnassociatedLanguage(path, prefix, FilenameMatch::Unknown, options, interpreter,
                                      FileModeLanguage(fileMode, prefix, options), dosEncoding);
}
