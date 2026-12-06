#include "syntax/syntax_detection.h"
#include <wx/wx.h>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
void Check(const wxString& path, std::string_view text, SyntaxLanguage expected,
           const SyntaxDetectionOptions& options = {}) {
    const auto actual = DetectLanguage(path, text, options);
    if (actual && actual->schemeLanguage == expected) return;
    throw std::runtime_error("full catalog detection mismatch for " + path.utf8_string() + ": expected " +
                             std::to_string(static_cast<int>(expected)) + ", actual " +
                             std::to_string(actual ? static_cast<int>(actual->schemeLanguage) : -1));
}

void CheckOriginalRules() {
    // Independent literals from pinned Styles.cpp: Style_GetLexerFromFile,
    // Style_UpdateLexerLang, Style_MatchLexer and Style_SniffShebang.
    using enum SyntaxLanguage;
    Check("sample.log", "", SecondText);
    Check("sample.nfo", "", AnsiArt);
    Check("sample.rc", "", ResourceScript);
    Check("sample.au3", "", AutoIt3);
    Check("sample.coffee", "", CoffeeScript);
    Check("Cakefile", "", CoffeeScript);
    Check("Jamroot", "", Jamfile);
    Check("Jamfile.project", "", Jamfile);
    Check("Emakefile", "", Erlang);
    Check("Kconfig.debug", "", Config);
    Check("Doxyfile.local", "", Config);
    Check("my.ini", "", Config);
    Check("sample.conf", "", Config);
    Check(".htaccess", "", ApacheConfig);
    Check("httpd.conf", "", ApacheConfig);
    Check("sample.conf", "#!/usr/bin/env php\n", Php);
    Check("sample.conf", "<?xml version=\"1.0\"?>", Xml);
    Check("sample.conf", "<?php echo 1;", Config);
    Check("sample.m", "#include <stdio.h>\n", Cpp);
    Check("sample.m", "# Octave comment\n", Octave);
    Check("sample.m", "% MATLAB comment\n", Matlab);
    Check("sample.m", "function [x] = run()\n", Matlab);
    Check("sample.m", "(* Mathematica comment *)", Mathematica);
    Check("sample.r", "REBOL [Title: \"sample\"]\n", Rebol);
    Check("sample.r", "print(1)\n", R);
    Check("sample.sci", "", Scilab);
    Check("sample.sce", "", Scilab);
    Check("sample.bas", "", Vba);
    Check("sample.vb", "", VisualBasic);
    Check("sample.vbs", "", VbScript);
    Check("sample.unknown", "<?php echo 1;", Php);
    for (const auto* interpreter : {"awk", "gawk", "nawk"})
        Check("sample.cgi", std::string("#!/usr/bin/env ") + interpreter + "\n", Awk);
    Check("sample.cgi", "#!/usr/bin/env groovy\n", Groovy);
    Check("sample.cgi", "#!/usr/bin/env scala\n", Scala);
    Check("sample.cgi", "#!/usr/bin/env escript\n", Erlang);
    Check("sample.cgi", "#!/usr/bin/env php\n", Php);
    // Original case-folding precedes a capitalized Rscript comparison, leaving
    // this interpreter unrecognized. The first shebang is excluded from the
    // ordinary sharp-comment count in Style_AutoDetect as well.
    if (DetectLanguage("sample.unknown", "#!/usr/bin/env Rscript\n"))
        throw std::runtime_error("pinned Rscript shebang stays unrecognized");
    Check("sample.unknown", "# ordinary config comment\n", Config);
    Check("sample.unknown", "---\nkey: value\n", Yaml);
    Check("sample.unknown", "{\n  \"key\": 1\n}\n", Json);
    SyntaxDetectionOptions options;
    options.extensions = {{ResourceScript, "shared"}, {Cpp, "shared"}};
    Check("sample.shared", "", Cpp, options);
    options.favoriteSchemes = "5";
    Check("sample.shared", "", ResourceScript, options);
    options.extensions = {{Config, "custom"}};
    Check("sample.custom", "#!/usr/bin/env php\n", Php, options);
}
} // namespace

class FullCatalogDetectionApp final : public wxApp {
public:
    bool OnInit() override { return true; }
    int OnRun() override {
        try {
            CheckOriginalRules();
            std::puts("PASS: complete original filename, dialect, shebang and ambiguous suffix detection");
            return 0;
        } catch (const std::exception& error) {
            std::fprintf(stderr, "FAIL: %s\n", error.what());
            return 1;
        }
    }
};
wxIMPLEMENT_APP(FullCatalogDetectionApp);
