#pragma once

#include "settings/style_profile_io.h"
#include "file_helpers.h"
#include <array>
#include <stdexcept>
#include <string>

namespace AllSchemeWorkflows {
struct BaseScheme {
    SyntaxLanguage language;
    int identity;
    const char* section;
};
// Independent pinned Styles.cpp::pLexArray + EditLexer.h resource identities.
// Global Styles is a profile root, not a language or a selectable favorite.
inline constexpr std::array<BaseScheme, 89> Bases{{
    {SyntaxLanguage::PlainText, 0, "Text File"},
    {SyntaxLanguage::SecondText, 197, "2nd Text File"},
    {SyntaxLanguage::Cpp, 1, "C/C++ Source"},
    {SyntaxLanguage::CSharp, 3, "C# Source"},
    {SyntaxLanguage::Css, 27, "CSS Style Sheet"},
    {SyntaxLanguage::Java, 2, "Java Source"},
    {SyntaxLanguage::JavaScript, 4, "JavaScript"},
    {SyntaxLanguage::Json, 54, "JSON Document"},
    {SyntaxLanguage::Python, 32, "Python Script"},
    {SyntaxLanguage::Sql, 28, "SQL Query"},
    {SyntaxLanguage::Html, 26, "Web Source Code"},
    {SyntaxLanguage::Xml, 25, "XML Document"},
    {SyntaxLanguage::Abaqus, 78, "ABAQUS"},
    {SyntaxLanguage::ActionScript, 11, "ActionScript"},
    {SyntaxLanguage::Smali, 55, "Android Smali"},
    {SyntaxLanguage::AnsiArt, 196, "ANSI Art"},
    {SyntaxLanguage::Apdl, 77, "ANSYS APDL"},
    {SyntaxLanguage::Assembly, 23, "Assembler Source"},
    {SyntaxLanguage::Asymptote, 8, "Asymptote Code"},
    {SyntaxLanguage::AutoHotkey, 95, "AutoHotkey Script"},
    {SyntaxLanguage::AutoIt3, 39, "AutoIt3 Script"},
    {SyntaxLanguage::AviSynth, 87, "AviSynth Script"},
    {SyntaxLanguage::Awk, 51, "Awk Script"},
    {SyntaxLanguage::Batch, 36, "Batch File"},
    {SyntaxLanguage::Blockdiag, 79, "blockdiag"},
    {SyntaxLanguage::Cangjie, 85, "Cangjie Source"},
    {SyntaxLanguage::Cil, 9, "CIL Assembly"},
    {SyntaxLanguage::CMake, 46, "CMake Script"},
    {SyntaxLanguage::CoffeeScript, 94, "CoffeeScript"},
    {SyntaxLanguage::Config, 49, "Config File"},
    {SyntaxLanguage::Csv, 80, "CSV File"},
    {SyntaxLanguage::D, 7, "D Source"},
    {SyntaxLanguage::Dart, 73, "Dart Source"},
    {SyntaxLanguage::Diff, 50, "Diff File"},
    {SyntaxLanguage::Elixir, 19, "Elixir Source"},
    {SyntaxLanguage::Erlang, 18, "Erlang Source"},
    {SyntaxLanguage::FSharp, 22, "F# Source"},
    {SyntaxLanguage::Fortran, 41, "Fortran Source"},
    {SyntaxLanguage::Gn, 72, "GN Build Script"},
    {SyntaxLanguage::Go, 15, "Go Source"},
    {SyntaxLanguage::Gradle, 16, "Gradle Build Script"},
    {SyntaxLanguage::GraphViz, 53, "GraphViz Dot"},
    {SyntaxLanguage::Groovy, 13, "Groovy Script"},
    {SyntaxLanguage::Haskell, 84, "Haskell Source"},
    {SyntaxLanguage::Haxe, 12, "Haxe Script"},
    {SyntaxLanguage::Ini, 48, "Ini Config File"},
    {SyntaxLanguage::InnoSetup, 47, "Inno Setup Script"},
    {SyntaxLanguage::Jamfile, 52, "Jamfile"},
    {SyntaxLanguage::Julia, 66, "Julia Script"},
    {SyntaxLanguage::Kotlin, 68, "Kotlin Source"},
    {SyntaxLanguage::LaTeX, 42, "LaTeX File"},
    {SyntaxLanguage::Lisp, 58, "Lisp Script"},
    {SyntaxLanguage::Llvm, 60, "LLVM IR"},
    {SyntaxLanguage::Lua, 34, "Lua Script"},
    {SyntaxLanguage::Makefile, 45, "Makefile"},
    {SyntaxLanguage::MarkdownGitHub, 92, "Markdown"},
    {SyntaxLanguage::Mathematica, 64, "Mathematica"},
    {SyntaxLanguage::Matlab, 40, "MATLAB Code"},
    {SyntaxLanguage::Nim, 81, "Nim Script"},
    {SyntaxLanguage::Nsis, 56, "Nsis Setup Script"},
    {SyntaxLanguage::OCaml, 83, "OCaml Source"},
    {SyntaxLanguage::Pascal, 24, "Pascal Source"},
    {SyntaxLanguage::Perl, 31, "Perl Script"},
    {SyntaxLanguage::Php, 29, "PHP Script"},
    {SyntaxLanguage::PowerBuilder, 20, "PowerBuilder Source"},
    {SyntaxLanguage::PowerShell, 38, "PowerShell Script"},
    {SyntaxLanguage::R, 63, "R Code"},
    {SyntaxLanguage::Rebol, 74, "Rebol Script"},
    {SyntaxLanguage::ResourceScript, 5, "Resource Script"},
    {SyntaxLanguage::Ruby, 33, "Ruby Script"},
    {SyntaxLanguage::Rust, 67, "Rust Source"},
    {SyntaxLanguage::Sas, 65, "SAS File"},
    {SyntaxLanguage::Scala, 14, "Scala Script"},
    {SyntaxLanguage::Bash, 37, "Shell Script"},
    {SyntaxLanguage::Swift, 75, "Swift Source"},
    {SyntaxLanguage::Tcl, 35, "Tcl Script"},
    {SyntaxLanguage::Texinfo, 57, "Texinfo File"},
    {SyntaxLanguage::Toml, 71, "TOML File"},
    {SyntaxLanguage::TypeScript, 76, "TypeScript"},
    {SyntaxLanguage::Typst, 17, "Typst File"},
    {SyntaxLanguage::VbScript, 30, "VBScript"},
    {SyntaxLanguage::Verilog, 44, "Verilog HDL Source"},
    {SyntaxLanguage::Vhdl, 43, "VHDL Source"},
    {SyntaxLanguage::Vim, 59, "Vim Script"},
    {SyntaxLanguage::VisualBasic, 21, "Visual Basic"},
    {SyntaxLanguage::Wasm, 70, "WebAssembly"},
    {SyntaxLanguage::WinHex, 86, "WinHex Script"},
    {SyntaxLanguage::Yaml, 69, "YAML Document"},
    {SyntaxLanguage::Zig, 82, "Zig Source"},
}};

inline void VerifyProfiles() {
    if (FavoriteSyntaxSchemes("197 0 999 196 5") !=
        std::vector<SyntaxLanguage>{SyntaxLanguage::AnsiArt, SyntaxLanguage::ResourceScript})
        throw std::runtime_error("both fixed text schemes stay outside the original favorite list");
    FontSettings imported;
    SyntaxExtensions extensions;
    std::string input = "[File Extensions]
                        ";
        for (const auto& scheme : Bases) input +=
        std::string(scheme.section) + "=fixture" + std::to_string(scheme.identity) +
        "
        ";
        for (const auto& scheme : Bases) input += std::string("[") + scheme.section +
                                                  "]
                                                  Default = fore : #123456;
size:
    +1 UseDefaultCodeStyle = 0 ";
        const auto source = TestFiles::TemporaryDirectory("all-scheme-profile-import.ini");
    const auto target = TestFiles::TemporaryDirectory("all-scheme-profile-export.ini");
    TestFiles::WriteBytes(source, input);
    if (!StyleProfileIO::Import(TestFiles::Filename(source), imported, extensions))
        throw std::runtime_error("all original base scheme profiles import");
    for (const auto& scheme : Bases) {
        if (SyntaxFromOriginalSchemeId(scheme.identity) != scheme.language ||
            SyntaxSettingsLanguage(scheme.language) != scheme.language ||
            wxString(SyntaxSettingsSection(scheme.language)) != scheme.section)
            throw std::runtime_error(std::string("original scheme identity/profile section: ") + scheme.section);
        if (imported.Scheme(scheme.language).useCode ||
            imported.Scheme(scheme.language).defaultStyle != "fore:#123456; size:+1" ||
            SyntaxExtensionsFor(scheme.language, extensions) != wxString::Format("fixture%d", scheme.identity))
            throw std::runtime_error(std::string("original profile settings import: ") + scheme.section);
    }
    if (!StyleProfileIO::Export(TestFiles::Filename(target), imported, extensions))
        throw std::runtime_error("all original base scheme profiles export");
    FontSettings restored;
    SyntaxExtensions restoredExtensions;
    if (!StyleProfileIO::Import(TestFiles::Filename(target), restored, restoredExtensions))
        throw std::runtime_error("all exported original base scheme profiles reimport");
    for (const auto& scheme : Bases) {
        if (restored.Scheme(scheme.language).useCode ||
            restored.Scheme(scheme.language).defaultStyle != "fore:#123456; size:+1" ||
            SyntaxExtensionsFor(scheme.language, restoredExtensions) != wxString::Format("fixture%d", scheme.identity))
            throw std::runtime_error(std::string("original profile roundtrip: ") + scheme.section);
    }
}
} // namespace AllSchemeWorkflows
