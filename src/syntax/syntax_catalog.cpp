#include "syntax/syntax_catalog.h"
#include <SciLexer.h>
#include <wx/translation.h>
#include <wx/tokenzr.h>
#include <array>
#include <cstdlib>
#include <algorithm>
#include <limits>
#include <utility>

namespace {
#include "syntax/generated/cpp_scheme_data.h"
#include "syntax/generated/java_scheme_data.h"
#include "syntax/generated/csharp_scheme_data.h"
#include "syntax/generated/kotlin_scheme_data.h"
#include "syntax/generated/batch_scheme_data.h"
#include "syntax/generated/powershell_scheme_data.h"
#include "syntax/generated/autohotkey_scheme_data.h"
#include "syntax/generated/python_scheme_data.h"
#include "syntax/generated/json_scheme_data.h"
#include "syntax/generated/bash_scheme_data.h"
#include "syntax/generated/javascript_scheme_data.h"
#include "syntax/generated/typescript_scheme_data.h"
#include "syntax/generated/markup_scheme_data.h"
#include "syntax/generated/html_scheme_data.h"
#include "syntax/generated/xml_scheme_data.h"
#include "syntax/generated/rust_scheme_data.h"
#include "syntax/generated/go_scheme_data.h"
#include "syntax/generated/lua_scheme_data.h"
#include "syntax/generated/markdown_scheme_data.h"
#include "syntax/generated/toml_scheme_data.h"
#include "syntax/generated/yaml_scheme_data.h"
#include "syntax/generated/cmake_scheme_data.h"
#include "syntax/generated/css_scheme_data.h"
#include "syntax/generated/sql_scheme_data.h"
#include "syntax/generated/ini_scheme_data.h"
#include "syntax/generated/make_scheme_data.h"
#include "syntax/generated/diff_scheme_data.h"
#include "syntax/generated/ruby_scheme_data.h"
#include "syntax/generated/perl_scheme_data.h"
#include "syntax/generated/tcl_scheme_data.h"
#include "syntax/generated/csv_scheme_data.h"
#include "syntax/generated/swift_scheme_data.h"
#include "syntax/generated/zig_scheme_data.h"

#include "syntax/generated/secondtext_scheme_data.h"
#include "syntax/generated/abaqus_scheme_data.h"
#include "syntax/generated/actionscript_scheme_data.h"
#include "syntax/generated/smali_scheme_data.h"
#include "syntax/generated/ansi_scheme_data.h"
#include "syntax/generated/apdl_scheme_data.h"
#include "syntax/generated/asm_scheme_data.h"
#include "syntax/generated/asymptote_scheme_data.h"
#include "syntax/generated/autoit3_scheme_data.h"
#include "syntax/generated/avisynth_scheme_data.h"
#include "syntax/generated/awk_scheme_data.h"
#include "syntax/generated/blockdiag_scheme_data.h"
#include "syntax/generated/cangjie_scheme_data.h"
#include "syntax/generated/cil_scheme_data.h"
#include "syntax/generated/coffeescript_scheme_data.h"
#include "syntax/generated/config_scheme_data.h"
#include "syntax/generated/d_scheme_data.h"
#include "syntax/generated/dart_scheme_data.h"
#include "syntax/generated/elixir_scheme_data.h"
#include "syntax/generated/erlang_scheme_data.h"
#include "syntax/generated/fsharp_scheme_data.h"
#include "syntax/generated/fortran_scheme_data.h"
#include "syntax/generated/gn_scheme_data.h"
#include "syntax/generated/gradle_scheme_data.h"
#include "syntax/generated/graphviz_scheme_data.h"
#include "syntax/generated/groovy_scheme_data.h"
#include "syntax/generated/haskell_scheme_data.h"
#include "syntax/generated/haxe_scheme_data.h"
#include "syntax/generated/inno_scheme_data.h"
#include "syntax/generated/jamfile_scheme_data.h"
#include "syntax/generated/julia_scheme_data.h"
#include "syntax/generated/latex_scheme_data.h"
#include "syntax/generated/lisp_scheme_data.h"
#include "syntax/generated/llvm_scheme_data.h"
#include "syntax/generated/mathematica_scheme_data.h"
#include "syntax/generated/matlab_scheme_data.h"
#include "syntax/generated/nim_scheme_data.h"
#include "syntax/generated/nsis_scheme_data.h"
#include "syntax/generated/ocaml_scheme_data.h"
#include "syntax/generated/pascal_scheme_data.h"
#include "syntax/generated/php_scheme_data.h"
#include "syntax/generated/powerbuilder_scheme_data.h"
#include "syntax/generated/r_scheme_data.h"
#include "syntax/generated/rebol_scheme_data.h"
#include "syntax/generated/resource_scheme_data.h"
#include "syntax/generated/sas_scheme_data.h"
#include "syntax/generated/scala_scheme_data.h"
#include "syntax/generated/texinfo_scheme_data.h"
#include "syntax/generated/typst_scheme_data.h"
#include "syntax/generated/vbs_scheme_data.h"
#include "syntax/generated/verilog_scheme_data.h"
#include "syntax/generated/vhdl_scheme_data.h"
#include "syntax/generated/vim_scheme_data.h"
#include "syntax/generated/vb_scheme_data.h"
#include "syntax/generated/wasm_scheme_data.h"
#include "syntax/generated/winhex_scheme_data.h"
#include "syntax/generated/text_scheme_data.h"

constexpr auto cppExtensions =
    std::to_array<const char*>({"c",   "cpp", "cxx", "cc",  "h",    "hpp", "cppm", "hxx", "hh", "inl",
                                "ixx", "pch", "idl", "odl", "midl", "mm",  "xpm",  "cl",  "cu", "cuh"});
constexpr auto pythonExtensions =
    std::to_array<const char*>({"py", "pyw", "pyx", "pxd", "pxi", "pyi", "py3", "pth", "boo", "empy", "cobra", "gs",
                                "bzl", "bazel", "BUILD", "mojo"});
constexpr auto jsonExtensions =
    std::to_array<const char*>({"json", "har", "ipynb", "jshintrc", "eslintrc", "babelrc", "prettierrc", "stylelintrc",
                                "jsonld", "jsonc", "json5", "jsonl", "jscop"});
constexpr auto bashExtensions = std::to_array<const char*>({"sh", "csh", "zsh", "bash", "tcsh", "m4", "in", "ac"});
constexpr auto cShellExtensions = std::to_array<const char*>({"csh", "tcsh"});
constexpr auto m4Extensions = std::to_array<const char*>({"m4", "ac"});
constexpr auto cppProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "0"}});
constexpr auto bashProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "0"}});
constexpr auto cShellProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "1"}});
constexpr auto m4Properties = std::to_array<SyntaxProperty>({{"lexer.lang", "2"}});
constexpr auto cssProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "0"}});
constexpr auto scssProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "1"}});
constexpr auto lessProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "2"}});
constexpr auto hssProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "3"}});
// LexSQL.cxx::SqlOption_Default enables backtick identifiers, # comments and
// backslash escapes. Install it explicitly after the shared dialect reset.
constexpr auto sqlProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "7"}});
constexpr auto scssExtensions = std::to_array<const char*>({"scss"});
constexpr auto lessExtensions = std::to_array<const char*>({"less"});
constexpr auto hssExtensions = std::to_array<const char*>({"hss"});
constexpr auto markdownGitHubProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "0"}});
constexpr auto markdownGitLabProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "1"}});
constexpr auto markdownPandocProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "2"}});
constexpr auto jsxExtensions = std::to_array<const char*>({"jsx"});
constexpr auto tsxExtensions = std::to_array<const char*>({"tsx"});
constexpr auto javascriptProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "0"}});
constexpr auto jsxProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "1"}});
constexpr auto typescriptProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "2"}});
constexpr auto tsxProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "3"}});
// Pinned Style_SetLexer's additional shared-lexer dialects.
constexpr auto originalDialectOneProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "1"}});
constexpr auto vbScriptProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "2"}});
constexpr auto scilabProperties = std::to_array<SyntaxProperty>({{"lexer.lang", "2"}});
constexpr auto octaveExtensions = std::to_array<const char*>({"m"});
constexpr auto scilabExtensions = std::to_array<const char*>({"sce", "sci"});
constexpr auto vbaExtensions = std::to_array<const char*>({"bas", "frm", "cls", "ctl", "pag", "dsr", "dob"});
constexpr auto apacheExtensions = std::to_array<const char*>({"htaccess"});
// Pinned Styles.cpp / LexHTML.cxx HtmlOption contract. lexer.lang stores
// these flags as little endian bytes, rather than a decimal property string.
enum HtmlOption : unsigned {
    HtmlIsXml = 1,
    HtmlAllowScript = 2,
    HtmlAllowStyle = 4,
    HtmlAllowAsp = 8,
    HtmlAllowJspEl = 16,
    HtmlAllowJspx = 32,
    HtmlJavaScript = 1 << 12,
    HtmlVbScript = 2 << 12,
    HtmlBase = HtmlAllowScript | HtmlAllowStyle | HtmlAllowAsp,
    JspBase = HtmlAllowScript | HtmlAllowStyle | HtmlAllowJspEl | HtmlJavaScript,
    XmlDefault = HtmlIsXml | HtmlJavaScript,
};
constexpr auto HtmlOptionBytes(unsigned options) {
    return std::array{static_cast<char>(options), static_cast<char>(options >> 8), '\0'};
}
constexpr auto htmlOptions = HtmlOptionBytes(HtmlBase | HtmlJavaScript);
constexpr auto htmlVbOptions = HtmlOptionBytes(HtmlBase | HtmlVbScript);
constexpr auto jspOptions = HtmlOptionBytes(JspBase | HtmlAllowAsp);
constexpr auto jspxOptions = HtmlOptionBytes(JspBase | HtmlAllowJspx | HtmlIsXml);
constexpr auto xmlOptions = HtmlOptionBytes(XmlDefault);
constexpr auto svgOptions = HtmlOptionBytes(XmlDefault | HtmlAllowStyle);
constexpr auto htmlProperties = std::to_array<SyntaxProperty>({{"lexer.lang", htmlOptions.data()}});
constexpr auto htmlVbProperties = std::to_array<SyntaxProperty>({{"lexer.lang", htmlVbOptions.data()}});
constexpr auto jspProperties = std::to_array<SyntaxProperty>({{"lexer.lang", jspOptions.data()}});
constexpr auto jspxProperties = std::to_array<SyntaxProperty>({{"lexer.lang", jspxOptions.data()}});
constexpr auto xmlProperties = std::to_array<SyntaxProperty>({{"lexer.lang", xmlOptions.data()}});
constexpr auto svgProperties = std::to_array<SyntaxProperty>({{"lexer.lang", svgOptions.data()}});
constexpr auto aspExtensions = std::to_array<const char*>({"asp"});
constexpr auto aspxExtensions = std::to_array<const char*>({"aspx"});
constexpr auto jspExtensions = std::to_array<const char*>({"jsp"});
constexpr auto jspxExtensions = std::to_array<const char*>({"jspx"});
constexpr auto svgExtensions = std::to_array<const char*>({"svg"});
constexpr auto xsdExtensions = std::to_array<const char*>({"xsd"});
constexpr auto xsltExtensions = std::to_array<const char*>({"xsl", "xslt"});
constexpr auto dtdExtensions = std::to_array<const char*>({"dtd"});
constexpr auto plistExtensions = std::to_array<const char*>({"plist"});
constexpr auto menuFamilies = std::to_array<SyntaxMenuGroup>({
    // TRANSLATORS: Original Scheme/Text File family.
    {SyntaxMenuFamily::TextFile, wxTRANSLATE("&Text File")},
    // TRANSLATORS: Original Scheme/CSS Style Sheet family and dialect order.
    {SyntaxMenuFamily::Css, wxTRANSLATE("&CSS Style Sheet")},
    // TRANSLATORS: Original Scheme/JavaScript family, including TypeScript and JSX/TSX.
    {SyntaxMenuFamily::JavaScript, wxTRANSLATE("&JavaScript")},
    // TRANSLATORS: Original Scheme/Web Source Code family, including HTML, JSP and ASP.
    {SyntaxMenuFamily::Html, wxTRANSLATE("&Web Source Code")},
    // TRANSLATORS: Original Scheme/Markdown family and dialect order.
    {SyntaxMenuFamily::Markdown, wxTRANSLATE("Mark&down")},
    // TRANSLATORS: Original Scheme/Shell Script family, including Bash, C Shell and m4.
    {SyntaxMenuFamily::Math, wxTRANSLATE("&Math")},
    {SyntaxMenuFamily::Shell, wxTRANSLATE("Shell Scri&pt")},
    {SyntaxMenuFamily::VisualBasic, wxTRANSLATE("&Visual Basic")},
    // TRANSLATORS: Original Scheme/XML Document family and document dialects.
    {SyntaxMenuFamily::Xml, wxTRANSLATE("&XML Document")},
});
constexpr auto definitions = std::to_array<SyntaxDefinition>({
    {wxTRANSLATE("Plain Text"),
     textExtensions,
     {},
     {},
     {},
     SCLEX_NULL,
     SyntaxLanguage::PlainText,
     true,
     nullptr,
     nullptr,
     nullptr,
     0,
     true,
     false,
     nullptr,
     textOriginal,
     {SyntaxMenuFamily::TextFile, 0},
     // TRANSLATORS: Scheme chooser title; original NP2LEX_TEXTFILE. Not an INI section key.
     wxTRANSLATE("Text File")},
    {wxTRANSLATE("AutoHotkey Script"),
     autohotkeyExtensions,
     autohotkeyLists,
     autohotkeyStyles,
     {},
     SCLEX_AUTOHOTKEY,
     SyntaxLanguage::AutoHotkey,
     true,
     ";",
     "/*",
     "*/",
     SCE_AHK_TASKMARKER,
     false,
     false,
     nullptr,
     autohotkeyOriginal,
     {SyntaxMenuFamily::Standalone, 8}},
    {wxTRANSLATE("Batch File"),
     batchExtensions,
     batchLists,
     batchStyles,
     {},
     SCLEX_BATCH,
     SyntaxLanguage::Batch,
     true,
     "@rem ",
     nullptr,
     nullptr,
     SCE_BAT_COMMENT,
     false,
     false,
     nullptr,
     batchOriginal,
     {SyntaxMenuFamily::Standalone, 12}},
    {wxTRANSLATE("PowerShell Script"),
     powershellExtensions,
     powershellLists,
     powershellStyles,
     {},
     SCLEX_POWERSHELL,
     SyntaxLanguage::PowerShell,
     true,
     "#",
     "<#",
     "#>",
     SCE_POWERSHELL_TASKMARKER,
     false,
     false,
     nullptr,
     powershellOriginal,
     {SyntaxMenuFamily::Standalone, 60}},
    {wxTRANSLATE("C/C++"),
     cppExtensions,
     cppLists,
     cppStyles,
     cppProperties,
     SCLEX_CPP,
     SyntaxLanguage::Cpp,
     true,
     "//",
     "/*",
     "*/",
     SCE_C_COMMENTDOC_TAG_XML,
     false,
     false,
     nullptr,
     cppOriginal,
     {SyntaxMenuFamily::Standalone, 15},
     // TRANSLATORS: Original C/C++ base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("C/C++ Source")},
    {wxTRANSLATE("C# Source"),
     csharpExtensions,
     csharpLists,
     csharpStyles,
     {},
     SCLEX_CSHARP,
     SyntaxLanguage::CSharp,
     true,
     "//",
     "/*",
     "*/",
     SCE_CSHARP_TASKMARKER,
     false,
     false,
     nullptr,
     csharpOriginal,
     {SyntaxMenuFamily::Standalone, 14}},
    {wxTRANSLATE("Java Source"),
     javaExtensions,
     javaLists,
     javaStyles,
     {},
     SCLEX_JAVA,
     SyntaxLanguage::Java,
     true,
     "//",
     "/*",
     "*/",
     SCE_JAVA_TASKMARKER,
     false,
     false,
     nullptr,
     javaOriginal,
     {SyntaxMenuFamily::Standalone, 40}},
    {wxTRANSLATE("Kotlin Source"),
     kotlinExtensions,
     kotlinLists,
     kotlinStyles,
     {},
     SCLEX_KOTLIN,
     SyntaxLanguage::Kotlin,
     true,
     "//",
     "/*",
     "*/",
     SCE_KOTLIN_TASKMARKER,
     false,
     false,
     nullptr,
     kotlinOriginal,
     {SyntaxMenuFamily::Standalone, 44}},
    {wxTRANSLATE("Python"),
     pythonExtensions,
     pythonLists,
     pythonStyles,
     {},
     SCLEX_PYTHON,
     SyntaxLanguage::Python,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_PY_TASKMARKER,
     true,
     true,
     "python3",
     pythonOriginal,
     {SyntaxMenuFamily::Standalone, 61},
     // TRANSLATORS: Original Python base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("Python Script")},
    {wxTRANSLATE("JSON"),
     jsonExtensions,
     jsonLists,
     jsonStyles,
     {},
     SCLEX_JSON,
     SyntaxLanguage::Json,
     true,
     "//",
     "/*",
     "*/",
     SCE_JSON_BLOCKCOMMENT,
     false,
     false,
     nullptr,
     jsonOriginal,
     {SyntaxMenuFamily::Standalone, 42},
     // TRANSLATORS: Original JSON base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("JSON Document")},
    {wxTRANSLATE("JavaScript"),
     javascriptExtensions,
     javascriptLists,
     javascriptStyles,
     javascriptProperties,
     SCLEX_JAVASCRIPT,
     SyntaxLanguage::JavaScript,
     true,
     "//",
     "/*",
     "*/",
     SCE_JS_TASKMARKER,
     false,
     false,
     "node",
     javascriptOriginal,
     {SyntaxMenuFamily::JavaScript, 0}},
    {wxTRANSLATE("JSX"),
     jsxExtensions,
     javascriptLists,
     javascriptStyles,
     jsxProperties,
     SCLEX_JAVASCRIPT,
     SyntaxLanguage::Jsx,
     true,
     "//",
     "/*",
     "*/",
     SCE_JS_TASKMARKER,
     false,
     false,
     "node",
     javascriptOriginal,
     {SyntaxMenuFamily::JavaScript, 1}},
    {wxTRANSLATE("TypeScript"),
     typescriptExtensions,
     typescriptLists,
     typescriptStyles,
     typescriptProperties,
     SCLEX_JAVASCRIPT,
     SyntaxLanguage::TypeScript,
     true,
     "//",
     "/*",
     "*/",
     SCE_JS_TASKMARKER,
     false,
     false,
     nullptr,
     typescriptOriginal,
     {SyntaxMenuFamily::JavaScript, 2}},
    {wxTRANSLATE("TSX"),
     tsxExtensions,
     typescriptLists,
     typescriptStyles,
     tsxProperties,
     SCLEX_JAVASCRIPT,
     SyntaxLanguage::Tsx,
     true,
     "//",
     "/*",
     "*/",
     SCE_JS_TASKMARKER,
     false,
     false,
     nullptr,
     typescriptOriginal,
     {SyntaxMenuFamily::JavaScript, 3}},
    {wxTRANSLATE("Bash"),
     bashExtensions,
     bashLists,
     bashStyles,
     bashProperties,
     SCLEX_BASH,
     SyntaxLanguage::Bash,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_SH_COMMENTLINE,
     false,
     false,
     "/bin/bash",
     bashOriginal,
     {SyntaxMenuFamily::Shell, 0},
     // TRANSLATORS: Original Shell base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("Shell Script")},
    {wxTRANSLATE("C Shell"),
     cShellExtensions,
     bashLists,
     bashStyles,
     cShellProperties,
     SCLEX_BASH,
     SyntaxLanguage::CShell,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_SH_COMMENTLINE,
     false,
     false,
     "/bin/csh",
     bashOriginal,
     {SyntaxMenuFamily::Shell, 1}},
    {wxTRANSLATE("m4"),
     m4Extensions,
     bashLists,
     bashStyles,
     m4Properties,
     SCLEX_BASH,
     SyntaxLanguage::M4,
     true,
     "dnl ",
     nullptr,
     nullptr,
     SCE_SH_COMMENTLINE,
     false,
     false,
     "m4",
     bashOriginal,
     {SyntaxMenuFamily::Shell, 2}},
    {wxTRANSLATE("Web Source Code"),
     htmlExtensions,
     htmlLists,
     htmlStyles,
     htmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::Html,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 0}},
    {wxTRANSLATE("ASP VBScript"),
     aspExtensions,
     htmlLists,
     htmlStyles,
     htmlVbProperties,
     SCLEX_HTML,
     SyntaxLanguage::AspVb,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 6}},
    {wxTRANSLATE("ASP JavaScript"),
     aspExtensions,
     htmlLists,
     htmlStyles,
     htmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::AspJs,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 7}},
    {wxTRANSLATE("ASP.NET C#"),
     aspxExtensions,
     htmlLists,
     htmlStyles,
     htmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::AspxCs,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 4}},
    {wxTRANSLATE("ASP.NET VB"),
     aspxExtensions,
     htmlLists,
     htmlStyles,
     htmlVbProperties,
     SCLEX_HTML,
     SyntaxLanguage::AspxVb,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 5}},
    {wxTRANSLATE("JSP"),
     jspExtensions,
     htmlLists,
     htmlStyles,
     jspProperties,
     SCLEX_HTML,
     SyntaxLanguage::Jsp,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 2}},
    {wxTRANSLATE("JSPX"),
     jspxExtensions,
     htmlLists,
     htmlStyles,
     jspxProperties,
     SCLEX_HTML,
     SyntaxLanguage::Jspx,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     htmlOriginal,
     {SyntaxMenuFamily::Html, 3}},
    {wxTRANSLATE("XML Document"),
     xmlExtensions,
     xmlLists,
     xmlStyles,
     xmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::Xml,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     xmlOriginal,
     {SyntaxMenuFamily::Xml, 0}},
    {wxTRANSLATE("SVG"),
     svgExtensions,
     xmlLists,
     xmlStyles,
     svgProperties,
     SCLEX_HTML,
     SyntaxLanguage::Svg,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     xmlOriginal,
     {SyntaxMenuFamily::Xml, 5}},
    {wxTRANSLATE("XML Schema"),
     xsdExtensions,
     xmlLists,
     xmlStyles,
     xmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::Xsd,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     xmlOriginal,
     {SyntaxMenuFamily::Xml, 1}},
    {wxTRANSLATE("XSLT"),
     xsltExtensions,
     xmlLists,
     xmlStyles,
     xmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::Xslt,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     xmlOriginal,
     {SyntaxMenuFamily::Xml, 2}},
    {wxTRANSLATE("DTD"),
     dtdExtensions,
     xmlLists,
     xmlStyles,
     xmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::Dtd,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     xmlOriginal,
     {SyntaxMenuFamily::Xml, 3}},
    {wxTRANSLATE("Property List"),
     plistExtensions,
     xmlLists,
     xmlStyles,
     xmlProperties,
     SCLEX_HTML,
     SyntaxLanguage::Plist,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     xmlOriginal,
     {SyntaxMenuFamily::Xml, 4}},
    {wxTRANSLATE("Rust"),
     rustExtensions,
     rustLists,
     rustStyles,
     {},
     SCLEX_RUST,
     SyntaxLanguage::Rust,
     true,
     "//",
     "/*",
     "*/",
     SCE_RUST_TASKMARKER,
     false,
     false,
     nullptr,
     rustOriginal,
     {SyntaxMenuFamily::Standalone, 76},
     // TRANSLATORS: Original Rust base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("Rust Source")},
    {wxTRANSLATE("Go"),
     goExtensions,
     goLists,
     goStyles,
     {},
     SCLEX_GO,
     SyntaxLanguage::Go,
     true,
     "//",
     "/*",
     "*/",
     SCE_GO_TASKMARKER,
     false,
     false,
     nullptr,
     goOriginal,
     {SyntaxMenuFamily::Standalone, 31},
     // TRANSLATORS: Original Go base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("Go Source")},
    {wxTRANSLATE("Lua"),
     luaExtensions,
     luaLists,
     luaStyles,
     {},
     SCLEX_LUA,
     SyntaxLanguage::Lua,
     true,
     "--",
     "--[[",
     "]]",
     SCE_LUA_COMMENTLINE,
     false,
     false,
     "lua",
     luaOriginal,
     {SyntaxMenuFamily::Standalone, 48},
     // TRANSLATORS: Original Lua base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("Lua Script")},
    {wxTRANSLATE("GitHub GFM"),
     markdownExtensions,
     markdownLists,
     markdownStyles,
     markdownGitHubProperties,
     SCLEX_MARKDOWN,
     SyntaxLanguage::MarkdownGitHub,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     markdownOriginal,
     {SyntaxMenuFamily::Markdown, 0},
     // TRANSLATORS: Original Markdown base-scheme chooser title, shared by its dialects.
     wxTRANSLATE("Markdown")},
    {wxTRANSLATE("GitLab GLFM"),
     {},
     markdownLists,
     markdownStyles,
     markdownGitLabProperties,
     SCLEX_MARKDOWN,
     SyntaxLanguage::MarkdownGitLab,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     markdownOriginal,
     {SyntaxMenuFamily::Markdown, 1}},
    {wxTRANSLATE("Pandoc"),
     {},
     markdownLists,
     markdownStyles,
     markdownPandocProperties,
     SCLEX_MARKDOWN,
     SyntaxLanguage::MarkdownPandoc,
     true,
     nullptr,
     "<!--",
     "-->",
     SCE_H_COMMENT,
     false,
     false,
     nullptr,
     markdownOriginal,
     {SyntaxMenuFamily::Markdown, 2}},
    {wxTRANSLATE("TOML"),
     tomlExtensions,
     tomlLists,
     tomlStyles,
     {},
     SCLEX_TOML,
     SyntaxLanguage::Toml,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_TOML_COMMENT,
     false,
     false,
     nullptr,
     tomlOriginal,
     {SyntaxMenuFamily::Standalone, 75},
     // TRANSLATORS: Original TOML base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("TOML File")},
    {wxTRANSLATE("YAML"),
     yamlExtensions,
     yamlLists,
     yamlStyles,
     {},
     SCLEX_YAML,
     SyntaxLanguage::Yaml,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_YAML_COMMENT,
     true,
     false,
     nullptr,
     yamlOriginal,
     {SyntaxMenuFamily::Standalone, 87},
     // TRANSLATORS: Original YAML base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("YAML Document")},
    {wxTRANSLATE("CMake"),
     cmakeExtensions,
     cmakeLists,
     cmakeStyles,
     {},
     SCLEX_CMAKE,
     SyntaxLanguage::CMake,
     true,
     "#",
     "#[[",
     "]]",
     SCE_CMAKE_TASKMARKER,
     false,
     false,
     nullptr,
     cmakeOriginal,
     {SyntaxMenuFamily::Standalone, 18},
     // TRANSLATORS: Original CMake base-scheme chooser title, independent of its INI section key.
     wxTRANSLATE("CMake Script")},
    // TRANSLATORS: Original CSS stylesheet scheme title.
    {wxTRANSLATE("CSS Style Sheet"),
     cssExtensions,
     cssLists,
     cssStyles,
     cssProperties,
     SCLEX_CSS,
     SyntaxLanguage::Css,
     true,
     nullptr,
     "/*",
     "*/",
     SCE_CSS_CDO_CDC,
     false,
     false,
     nullptr,
     cssOriginal,
     {SyntaxMenuFamily::Css, 0}},
    // TRANSLATORS: Original Sass SCSS stylesheet scheme title.
    {wxTRANSLATE("SCSS Style Sheet"),
     scssExtensions,
     cssLists,
     cssStyles,
     scssProperties,
     SCLEX_CSS,
     SyntaxLanguage::Scss,
     true,
     "//",
     "/*",
     "*/",
     SCE_CSS_CDO_CDC,
     false,
     false,
     nullptr,
     cssOriginal,
     {SyntaxMenuFamily::Css, 1}},
    // TRANSLATORS: Original Less stylesheet scheme title.
    {wxTRANSLATE("Less Style Sheet"),
     lessExtensions,
     cssLists,
     cssStyles,
     lessProperties,
     SCLEX_CSS,
     SyntaxLanguage::Less,
     true,
     "//",
     "/*",
     "*/",
     SCE_CSS_CDO_CDC,
     false,
     false,
     nullptr,
     cssOriginal,
     {SyntaxMenuFamily::Css, 2}},
    // TRANSLATORS: Original HSS stylesheet scheme title.
    {wxTRANSLATE("HSS Style Sheet"),
     hssExtensions,
     cssLists,
     cssStyles,
     hssProperties,
     SCLEX_CSS,
     SyntaxLanguage::Hss,
     true,
     "//",
     "/*",
     "*/",
     SCE_CSS_CDO_CDC,
     false,
     false,
     nullptr,
     cssOriginal,
     {SyntaxMenuFamily::Css, 3}},
    // TRANSLATORS: Original SQL Query scheme title.
    {wxTRANSLATE("SQL Query"),
     sqlExtensions,
     sqlLists,
     sqlStyles,
     sqlProperties,
     SCLEX_SQL,
     SyntaxLanguage::Sql,
     true,
     "-- ",
     "/*",
     "*/",
     SCE_SQL_COMMENTLINEDOC,
     false,
     false,
     nullptr,
     sqlOriginal,
     {SyntaxMenuFamily::Standalone, 70}},
    // TRANSLATORS: Original NP2LEX_INI scheme title; persistence uses its English key.
    {wxTRANSLATE("Ini Config File"),
     iniExtensions,
     iniLists,
     iniStyles,
     {},
     SCLEX_PROPERTIES,
     SyntaxLanguage::Ini,
     true,
     ";",
     nullptr,
     nullptr,
     SCE_PROPS_COMMENT,
     false,
     false,
     nullptr,
     iniOriginal,
     {SyntaxMenuFamily::Standalone, 37}},
    // TRANSLATORS: Original NP2LEX_MAKEFILE scheme title.
    {wxTRANSLATE("Makefile"),
     makeExtensions,
     makeLists,
     makeStyles,
     {},
     SCLEX_MAKEFILE,
     SyntaxLanguage::Makefile,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_MAKE_COMMENT,
     false,
     false,
     nullptr,
     makeOriginal,
     {SyntaxMenuFamily::Standalone, 49}},
    // TRANSLATORS: Original NP2LEX_DIFF scheme title.
    {wxTRANSLATE("Diff File"),
     diffExtensions,
     diffLists,
     diffStyles,
     {},
     SCLEX_DIFF,
     SyntaxLanguage::Diff,
     true,
     nullptr,
     nullptr,
     nullptr,
     SCE_DIFF_COMMENT,
     false,
     false,
     nullptr,
     diffOriginal,
     {SyntaxMenuFamily::Standalone, 25}},
    // TRANSLATORS: Original lexRuby / NP2LEX_RUBY scheme name, used in menus, status and file filters.
    {wxTRANSLATE("Ruby Script"),
     rubyExtensions,
     rubyLists,
     rubyStyles,
     {},
     SCLEX_RUBY,
     SyntaxLanguage::Ruby,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_RB_COMMENTLINE,
     false,
     false,
     "ruby",
     rubyOriginal,
     {SyntaxMenuFamily::Standalone, 65}},
    // TRANSLATORS: Original lexPerl / NP2LEX_PERL scheme name, used in menus, status and file filters.
    {wxTRANSLATE("Perl Script"),
     perlExtensions,
     perlLists,
     perlStyles,
     {},
     SCLEX_PERL,
     SyntaxLanguage::Perl,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_PL_COMMENTLINE,
     false,
     false,
     "perl",
     perlOriginal,
     {SyntaxMenuFamily::Standalone, 57}},
    // TRANSLATORS: Original lexTcl / NP2LEX_TCL scheme name, used in menus, status and file filters.
    {wxTRANSLATE("Tcl Script"),
     tclExtensions,
     tclLists,
     tclStyles,
     {},
     SCLEX_TCL,
     SyntaxLanguage::Tcl,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_TCL_TASKMARKER,
     false,
     false,
     "wish",
     tclOriginal,
     {SyntaxMenuFamily::Standalone, 72}},
    // TRANSLATORS: Original lexCSV / NP2LEX_CSV scheme name, used in menus, status and file filters.
    {wxTRANSLATE("CSV File"),
     csvExtensions,
     csvLists,
     csvStyles,
     {},
     SCLEX_CSV,
     SyntaxLanguage::Csv,
     true,
     nullptr,
     nullptr,
     nullptr,
     0,
     false,
     false,
     nullptr,
     csvOriginal,
     {SyntaxMenuFamily::Standalone, 22}},
    // TRANSLATORS: Original lexSwift / NP2LEX_SWIFT title, also used by F12 and file filters.
    {wxTRANSLATE("Swift Source"),
     swiftExtensions,
     swiftLists,
     swiftStyles,
     {},
     SCLEX_SWIFT,
     SyntaxLanguage::Swift,
     true,
     "//",
     "/*",
     "*/",
     SCE_SWIFT_TASKMARKER,
     false,
     false,
     nullptr,
     swiftOriginal,
     {SyntaxMenuFamily::Standalone, 71}},
    // TRANSLATORS: Original lexZig / NP2LEX_ZIG title; Zig has no block-comment syntax.
    {wxTRANSLATE("Zig Source"),
     zigExtensions,
     zigLists,
     zigStyles,
     {},
     SCLEX_ZIG,
     SyntaxLanguage::Zig,
     true,
     "//",
     nullptr,
     nullptr,
     SCE_ZIG_TASKMARKER,
     false,
     false,
     nullptr,
     zigOriginal,
     {SyntaxMenuFamily::Standalone, 88}},

    // Pinned lex2ndTextFile / NP2LEX_2NDTEXTFILE.
    {wxTRANSLATE("2nd Text File"),
     secondtextExtensions,
     secondtextLists,
     secondtextStyles,
     {},
     SCLEX_NULL,
     SyntaxLanguage::SecondText,
     true,
     nullptr,
     nullptr,
     nullptr,
     0,
     true,
     false,
     nullptr,
     secondtextOriginal,
     {SyntaxMenuFamily::TextFile, 1}},
    // Pinned lexABAQUS / NP2LEX_ABAQUS.
    {wxTRANSLATE("ABAQUS"),
     abaqusExtensions,
     abaqusLists,
     abaqusStyles,
     {},
     SCLEX_APDL,
     SyntaxLanguage::Abaqus,
     true,
     "**",
     nullptr,
     nullptr,
     SCE_APDL_COMMENT,
     false,
     false,
     nullptr,
     abaqusOriginal,
     {SyntaxMenuFamily::Standalone, 1}},
    // Pinned lexActionScript / NP2LEX_ACTIONSCRIPT.
    {wxTRANSLATE("ActionScript"),
     actionscriptExtensions,
     actionscriptLists,
     actionscriptStyles,
     originalDialectOneProperties,
     SCLEX_JAVASCRIPT,
     SyntaxLanguage::ActionScript,
     true,
     "//",
     "/*",
     "*/",
     SCE_JS_TASKMARKER,
     false,
     false,
     nullptr,
     actionscriptOriginal,
     {SyntaxMenuFamily::Standalone, 2}},
    // Pinned lexSmali / NP2LEX_SMALI.
    {wxTRANSLATE("Android Smali"),
     smaliExtensions,
     smaliLists,
     smaliStyles,
     {},
     SCLEX_SMALI,
     SyntaxLanguage::Smali,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_SMALI_COMMENTLINE,
     false,
     false,
     nullptr,
     smaliOriginal,
     {SyntaxMenuFamily::Standalone, 3}},
    // Pinned lexANSI / NP2LEX_ANSI.
    {wxTRANSLATE("ANSI Art"),
     ansiExtensions,
     ansiLists,
     ansiStyles,
     {},
     SCLEX_NULL,
     SyntaxLanguage::AnsiArt,
     true,
     nullptr,
     nullptr,
     nullptr,
     0,
     true,
     false,
     nullptr,
     ansiOriginal,
     {SyntaxMenuFamily::Standalone, 4}},
    // Pinned lexAPDL / NP2LEX_APDL.
    {wxTRANSLATE("ANSYS APDL"),
     apdlExtensions,
     apdlLists,
     apdlStyles,
     originalDialectOneProperties,
     SCLEX_APDL,
     SyntaxLanguage::Apdl,
     true,
     "!",
     nullptr,
     nullptr,
     SCE_APDL_COMMENT,
     false,
     false,
     nullptr,
     apdlOriginal,
     {SyntaxMenuFamily::Standalone, 5}},
    // Pinned lexASM / NP2LEX_ASM.
    {wxTRANSLATE("Assembler Source"),
     asmExtensions,
     asmLists,
     asmStyles,
     {},
     SCLEX_ASM,
     SyntaxLanguage::Assembly,
     true,
     ";",
     "/*",
     "*/",
     SCE_ASM_TASKMARKER,
     false,
     false,
     nullptr,
     asmOriginal,
     {SyntaxMenuFamily::Standalone, 6}},
    // Pinned lexAsymptote / NP2LEX_ASYMPTOTE.
    {wxTRANSLATE("Asymptote Code"),
     asymptoteExtensions,
     asymptoteLists,
     asymptoteStyles,
     {},
     SCLEX_ASYMPTOTE,
     SyntaxLanguage::Asymptote,
     true,
     "//",
     "/*",
     "*/",
     SCE_ASY_TASKMARKER,
     false,
     false,
     nullptr,
     asymptoteOriginal,
     {SyntaxMenuFamily::Standalone, 7}},
    // Pinned lexAutoIt3 / NP2LEX_AUTOIT3.
    {wxTRANSLATE("AutoIt3 Script"),
     autoit3Extensions,
     autoit3Lists,
     autoit3Styles,
     {},
     SCLEX_AUTOIT3,
     SyntaxLanguage::AutoIt3,
     true,
     ";",
     "#cs",
     "#ce",
     SCE_AU3_COMMENTBLOCK,
     false,
     false,
     nullptr,
     autoit3Original,
     {SyntaxMenuFamily::Standalone, 9},
     wxTRANSLATE("AutoIt3 Script"),
     true},
    // Pinned lexAviSynth / NP2LEX_AVISYNTH.
    {wxTRANSLATE("AviSynth Script"),
     avisynthExtensions,
     avisynthLists,
     avisynthStyles,
     {},
     SCLEX_AVISYNTH,
     SyntaxLanguage::AviSynth,
     true,
     "#",
     "/*",
     "*/",
     SCE_AVS_TASKMARKER,
     false,
     false,
     nullptr,
     avisynthOriginal,
     {SyntaxMenuFamily::Standalone, 10}},
    // Pinned lexAwk / NP2LEX_AWK.
    {wxTRANSLATE("Awk Script"),
     awkExtensions,
     awkLists,
     awkStyles,
     {},
     SCLEX_AWK,
     SyntaxLanguage::Awk,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_AWK_TASKMARKER,
     false,
     false,
     "awk",
     awkOriginal,
     {SyntaxMenuFamily::Standalone, 11}},
    // Pinned lexBlockdiag / NP2LEX_BLOCKDIAG.
    {wxTRANSLATE("blockdiag"),
     blockdiagExtensions,
     blockdiagLists,
     blockdiagStyles,
     {},
     SCLEX_GRAPHVIZ,
     SyntaxLanguage::Blockdiag,
     true,
     "//",
     "/*",
     "*/",
     SCE_GRAPHVIZ_TASKMARKER,
     false,
     false,
     nullptr,
     blockdiagOriginal,
     {SyntaxMenuFamily::Standalone, 13}},
    // Pinned lexCangjie / NP2LEX_CANGJIE.
    {wxTRANSLATE("Cangjie Source"),
     cangjieExtensions,
     cangjieLists,
     cangjieStyles,
     {},
     SCLEX_CANGJIE,
     SyntaxLanguage::Cangjie,
     true,
     "//",
     "/*",
     "*/",
     SCE_CANGJIE_TASKMARKER,
     false,
     false,
     nullptr,
     cangjieOriginal,
     {SyntaxMenuFamily::Standalone, 16}},
    // Pinned lexCIL / NP2LEX_CIL.
    {wxTRANSLATE("CIL Assembly"),
     cilExtensions,
     cilLists,
     cilStyles,
     {},
     SCLEX_CIL,
     SyntaxLanguage::Cil,
     true,
     "//",
     "/*",
     "*/",
     SCE_CIL_COMMENTBLOCK,
     false,
     false,
     nullptr,
     cilOriginal,
     {SyntaxMenuFamily::Standalone, 17}},
    // Pinned lexCoffeeScript / NP2LEX_COFFEESCRIPT.
    {wxTRANSLATE("CoffeeScript"),
     coffeescriptExtensions,
     coffeescriptLists,
     coffeescriptStyles,
     {},
     SCLEX_COFFEESCRIPT,
     SyntaxLanguage::CoffeeScript,
     true,
     "#",
     "###",
     "###",
     SCE_COFFEESCRIPT_TASKMARKER,
     true,
     false,
     nullptr,
     coffeescriptOriginal,
     {SyntaxMenuFamily::Standalone, 19}},
    // Pinned lexConfig / NP2LEX_CONFIG.
    {wxTRANSLATE("Config File"),
     configExtensions,
     configLists,
     configStyles,
     {},
     SCLEX_CONFIG,
     SyntaxLanguage::Config,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_CONF_COMMENT,
     false,
     false,
     nullptr,
     configOriginal,
     {SyntaxMenuFamily::Standalone, 20}},
    // Pinned lexDLang / NP2LEX_DLANG.
    {wxTRANSLATE("D Source"),
     dExtensions,
     dLists,
     dStyles,
     {},
     SCLEX_DLANG,
     SyntaxLanguage::D,
     true,
     "//",
     "/*",
     "*/",
     SCE_D_TASKMARKER,
     false,
     false,
     nullptr,
     dOriginal,
     {SyntaxMenuFamily::Standalone, 23}},
    // Pinned lexDart / NP2LEX_DART.
    {wxTRANSLATE("Dart Source"),
     dartExtensions,
     dartLists,
     dartStyles,
     {},
     SCLEX_DART,
     SyntaxLanguage::Dart,
     true,
     "//",
     "/*",
     "*/",
     SCE_DART_TASKMARKER,
     false,
     false,
     nullptr,
     dartOriginal,
     {SyntaxMenuFamily::Standalone, 24}},
    // Pinned lexElixir / NP2LEX_ELIXIR.
    {wxTRANSLATE("Elixir Source"),
     elixirExtensions,
     elixirLists,
     elixirStyles,
     originalDialectOneProperties,
     SCLEX_ERLANG,
     SyntaxLanguage::Elixir,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_ERLANG_COMMENTLINE,
     true,
     false,
     nullptr,
     elixirOriginal,
     {SyntaxMenuFamily::Standalone, 26}},
    // Pinned lexErlang / NP2LEX_ERLANG.
    {wxTRANSLATE("Erlang Source"),
     erlangExtensions,
     erlangLists,
     erlangStyles,
     {},
     SCLEX_ERLANG,
     SyntaxLanguage::Erlang,
     true,
     "%",
     nullptr,
     nullptr,
     SCE_ERLANG_COMMENTLINE,
     true,
     false,
     "escript",
     erlangOriginal,
     {SyntaxMenuFamily::Standalone, 27}},
    // Pinned lexFSharp / NP2LEX_FSHARP.
    {wxTRANSLATE("F# Source"),
     fsharpExtensions,
     fsharpLists,
     fsharpStyles,
     {},
     SCLEX_FSHARP,
     SyntaxLanguage::FSharp,
     true,
     "//",
     "(*",
     "*)",
     SCE_FSHARP_TASKMARKER,
     true,
     false,
     nullptr,
     fsharpOriginal,
     {SyntaxMenuFamily::Standalone, 28}},
    // Pinned lexFortran / NP2LEX_FORTRAN.
    {wxTRANSLATE("Fortran Source"),
     fortranExtensions,
     fortranLists,
     fortranStyles,
     {},
     SCLEX_FORTRAN,
     SyntaxLanguage::Fortran,
     true,
     "!",
     nullptr,
     nullptr,
     SCE_F_COMMENT,
     false,
     false,
     nullptr,
     fortranOriginal,
     {SyntaxMenuFamily::Standalone, 29}},
    // Pinned lexGN / NP2LEX_GN.
    {wxTRANSLATE("GN Build Script"),
     gnExtensions,
     gnLists,
     gnStyles,
     {},
     SCLEX_GN,
     SyntaxLanguage::Gn,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_GN_COMMENT,
     false,
     false,
     nullptr,
     gnOriginal,
     {SyntaxMenuFamily::Standalone, 30}},
    // Pinned lexGradle / NP2LEX_GRADLE.
    {wxTRANSLATE("Gradle Build Script"),
     gradleExtensions,
     gradleLists,
     gradleStyles,
     {},
     SCLEX_GROOVY,
     SyntaxLanguage::Gradle,
     true,
     "//",
     "/*",
     "*/",
     SCE_GROOVY_TASKMARKER,
     false,
     false,
     nullptr,
     gradleOriginal,
     {SyntaxMenuFamily::Standalone, 32}},
    // Pinned lexGraphViz / NP2LEX_GRAPHVIZ.
    {wxTRANSLATE("GraphViz Dot"),
     graphvizExtensions,
     graphvizLists,
     graphvizStyles,
     {},
     SCLEX_GRAPHVIZ,
     SyntaxLanguage::GraphViz,
     true,
     "//",
     "/*",
     "*/",
     SCE_GRAPHVIZ_TASKMARKER,
     false,
     false,
     nullptr,
     graphvizOriginal,
     {SyntaxMenuFamily::Standalone, 33}},
    // Pinned lexGroovy / NP2LEX_GROOVY.
    {wxTRANSLATE("Groovy Script"),
     groovyExtensions,
     groovyLists,
     groovyStyles,
     {},
     SCLEX_GROOVY,
     SyntaxLanguage::Groovy,
     true,
     "//",
     "/*",
     "*/",
     SCE_GROOVY_TASKMARKER,
     false,
     false,
     "groovy",
     groovyOriginal,
     {SyntaxMenuFamily::Standalone, 34}},
    // Pinned lexHaskell / NP2LEX_HASKELL.
    {wxTRANSLATE("Haskell Source"),
     haskellExtensions,
     haskellLists,
     haskellStyles,
     {},
     SCLEX_HASKELL,
     SyntaxLanguage::Haskell,
     true,
     "--",
     "{-",
     "-}",
     SCE_HA_COMMENTBLOCK,
     true,
     false,
     nullptr,
     haskellOriginal,
     {SyntaxMenuFamily::Standalone, 35}},
    // Pinned lexHaxe / NP2LEX_HAXE.
    {wxTRANSLATE("Haxe Script"),
     haxeExtensions,
     haxeLists,
     haxeStyles,
     {},
     SCLEX_HAXE,
     SyntaxLanguage::Haxe,
     true,
     "//",
     "/*",
     "*/",
     SCE_HAXE_TASKMARKER,
     false,
     false,
     nullptr,
     haxeOriginal,
     {SyntaxMenuFamily::Standalone, 36}},
    // Pinned lexInnoSetup / NP2LEX_INNOSETUP.
    {wxTRANSLATE("Inno Setup Script"),
     innoExtensions,
     innoLists,
     innoStyles,
     {},
     SCLEX_INNOSETUP,
     SyntaxLanguage::InnoSetup,
     true,
     ";",
     nullptr,
     nullptr,
     SCE_INNO_TASKMARKER,
     false,
     false,
     nullptr,
     innoOriginal,
     {SyntaxMenuFamily::Standalone, 38}},
    // Pinned lexJamfile / NP2LEX_JAMFILE.
    {wxTRANSLATE("Jamfile"),
     jamfileExtensions,
     jamfileLists,
     jamfileStyles,
     {},
     SCLEX_JAMFILE,
     SyntaxLanguage::Jamfile,
     true,
     "#",
     "#|",
     "|#",
     SCE_JAM_TASKMARKER,
     false,
     false,
     nullptr,
     jamfileOriginal,
     {SyntaxMenuFamily::Standalone, 39}},
    // Pinned lexJulia / NP2LEX_JULIA.
    {wxTRANSLATE("Julia Script"),
     juliaExtensions,
     juliaLists,
     juliaStyles,
     {},
     SCLEX_JULIA,
     SyntaxLanguage::Julia,
     true,
     "#",
     "#=",
     "=#",
     SCE_JULIA_TASKMARKER,
     false,
     false,
     nullptr,
     juliaOriginal,
     {SyntaxMenuFamily::Standalone, 43}},
    // Pinned lexLaTeX / NP2LEX_LATEX.
    {wxTRANSLATE("LaTeX File"),
     latexExtensions,
     latexLists,
     latexStyles,
     {},
     SCLEX_LATEX,
     SyntaxLanguage::LaTeX,
     true,
     "%",
     "\\begin{comment}",
     "\\end{comment}",
     SCE_L_COMMENT2,
     false,
     false,
     nullptr,
     latexOriginal,
     {SyntaxMenuFamily::Standalone, 45},
     wxTRANSLATE("LaTeX File"),
     true},
    // Pinned lexLisp / NP2LEX_LISP.
    {wxTRANSLATE("Lisp Script"),
     lispExtensions,
     lispLists,
     lispStyles,
     {},
     SCLEX_LISP,
     SyntaxLanguage::Lisp,
     true,
     ";",
     "#|",
     "|#",
     SCE_LISP_TASKMARKER,
     false,
     false,
     nullptr,
     lispOriginal,
     {SyntaxMenuFamily::Standalone, 46}},
    // Pinned lexLLVM / NP2LEX_LLVM.
    {wxTRANSLATE("LLVM IR"),
     llvmExtensions,
     llvmLists,
     llvmStyles,
     {},
     SCLEX_LLVM,
     SyntaxLanguage::Llvm,
     true,
     ";",
     nullptr,
     nullptr,
     SCE_LLVM_TASKMARKER,
     false,
     false,
     nullptr,
     llvmOriginal,
     {SyntaxMenuFamily::Standalone, 47}},
    // Pinned lexMathematica / NP2LEX_MATHEMATICA.
    {wxTRANSLATE("Mathematica"),
     mathematicaExtensions,
     mathematicaLists,
     mathematicaStyles,
     {},
     SCLEX_MATHEMATICA,
     SyntaxLanguage::Mathematica,
     true,
     nullptr,
     "(*",
     "*)",
     SCE_MATHEMATICA_COMMENT,
     false,
     false,
     nullptr,
     mathematicaOriginal,
     {SyntaxMenuFamily::Math, 0}},
    // Pinned lexMatlab / NP2LEX_MATLAB.
    {wxTRANSLATE("MATLAB Code"),
     matlabExtensions,
     matlabLists,
     matlabStyles,
     {},
     SCLEX_MATLAB,
     SyntaxLanguage::Matlab,
     true,
     "%",
     "%{",
     "%}",
     SCE_MAT_TASKMARKER,
     false,
     false,
     nullptr,
     matlabOriginal,
     {SyntaxMenuFamily::Math, 1},
     wxTRANSLATE("MATLAB Code"),
     true},
    // Pinned lexNim / NP2LEX_NIM.
    {wxTRANSLATE("Nim Script"),
     nimExtensions,
     nimLists,
     nimStyles,
     {},
     SCLEX_NIM,
     SyntaxLanguage::Nim,
     true,
     "#",
     "#[",
     "]#",
     SCE_NIM_TASKMARKER,
     true,
     false,
     nullptr,
     nimOriginal,
     {SyntaxMenuFamily::Standalone, 53}},
    // Pinned lexNsis / NP2LEX_NSIS.
    {wxTRANSLATE("Nsis Setup Script"),
     nsisExtensions,
     nsisLists,
     nsisStyles,
     {},
     SCLEX_NSIS,
     SyntaxLanguage::Nsis,
     true,
     "#",
     "/*",
     "*/",
     SCE_NSIS_TASKMARKER,
     false,
     false,
     nullptr,
     nsisOriginal,
     {SyntaxMenuFamily::Standalone, 54}},
    // Pinned lexOCaml / NP2LEX_OCAML.
    {wxTRANSLATE("OCaml Source"),
     ocamlExtensions,
     ocamlLists,
     ocamlStyles,
     {},
     SCLEX_OCAML,
     SyntaxLanguage::OCaml,
     true,
     nullptr,
     "(*",
     "*)",
     SCE_OCAML_COMMENT,
     true,
     false,
     nullptr,
     ocamlOriginal,
     {SyntaxMenuFamily::Standalone, 55}},
    // Pinned lexPascal / NP2LEX_PASCAL.
    {wxTRANSLATE("Pascal Source"),
     pascalExtensions,
     pascalLists,
     pascalStyles,
     {},
     SCLEX_PASCAL,
     SyntaxLanguage::Pascal,
     true,
     "//",
     "{",
     "}",
     SCE_PAS_TASKMARKER,
     false,
     false,
     nullptr,
     pascalOriginal,
     {SyntaxMenuFamily::Standalone, 56}},
    // Pinned lexPHP / NP2LEX_PHP.
    {wxTRANSLATE("PHP Script"),
     phpExtensions,
     phpLists,
     phpStyles,
     {},
     SCLEX_PHPSCRIPT,
     SyntaxLanguage::Php,
     true,
     "//",
     "/*",
     "*/",
     0,
     false,
     false,
     "php",
     phpOriginal,
     {SyntaxMenuFamily::Html, 1}},
    // Pinned lexPowerBuilder / NP2LEX_POWERBUILDER.
    {wxTRANSLATE("PowerBuilder Source"),
     powerbuilderExtensions,
     powerbuilderLists,
     powerbuilderStyles,
     {},
     SCLEX_POWERBUILDER,
     SyntaxLanguage::PowerBuilder,
     true,
     "//",
     "/*",
     "*/",
     SCE_POWERBUILDER_COMMENTBLOCK,
     true,
     false,
     nullptr,
     powerbuilderOriginal,
     {SyntaxMenuFamily::Standalone, 59}},
    // Pinned lexRLang / NP2LEX_RLANG.
    {wxTRANSLATE("R Code"),
     rExtensions,
     rLists,
     rStyles,
     {},
     SCLEX_RLANG,
     SyntaxLanguage::R,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_R_TASKMARKER,
     false,
     false,
     "Rscript",
     rOriginal,
     {SyntaxMenuFamily::Standalone, 62}},
    // Pinned lexRebol / NP2LEX_REBOL.
    {wxTRANSLATE("Rebol Script"),
     rebolExtensions,
     rebolLists,
     rebolStyles,
     {},
     SCLEX_REBOL,
     SyntaxLanguage::Rebol,
     true,
     ";",
     "comment {",
     "}",
     SCE_REBOL_TASKMARKER,
     false,
     false,
     nullptr,
     rebolOriginal,
     {SyntaxMenuFamily::Standalone, 63},
     wxTRANSLATE("Rebol Script"),
     true},
    // Pinned lexResourceScript / NP2LEX_RESOURCESCRIPT.
    {wxTRANSLATE("Resource Script"),
     resourceExtensions,
     resourceLists,
     resourceStyles,
     originalDialectOneProperties,
     SCLEX_CPP,
     SyntaxLanguage::ResourceScript,
     true,
     "//",
     "/*",
     "*/",
     SCE_C_COMMENTDOC_TAG_XML,
     false,
     false,
     nullptr,
     resourceOriginal,
     {SyntaxMenuFamily::Standalone, 64}},
    // Pinned lexSAS / NP2LEX_SAS.
    {wxTRANSLATE("SAS File"),
     sasExtensions,
     sasLists,
     sasStyles,
     {},
     SCLEX_SAS,
     SyntaxLanguage::Sas,
     true,
     nullptr,
     "/*",
     "*/",
     SCE_SAS_COMMENTBLOCK,
     true,
     false,
     nullptr,
     sasOriginal,
     {SyntaxMenuFamily::Standalone, 67}},
    // Pinned lexScala / NP2LEX_SCALA.
    {wxTRANSLATE("Scala Script"),
     scalaExtensions,
     scalaLists,
     scalaStyles,
     {},
     SCLEX_SCALA,
     SyntaxLanguage::Scala,
     true,
     "//",
     "/*",
     "*/",
     SCE_SCALA_TASKMARKER,
     true,
     false,
     "scala",
     scalaOriginal,
     {SyntaxMenuFamily::Standalone, 68}},
    // Pinned lexTexinfo / NP2LEX_TEXINFO.
    {wxTRANSLATE("Texinfo File"),
     texinfoExtensions,
     texinfoLists,
     texinfoStyles,
     {},
     SCLEX_TEXINFO,
     SyntaxLanguage::Texinfo,
     true,
     "@c ",
     "@ignore",
     "@end ignore",
     SCE_TEXINFO_COMMENT2,
     false,
     false,
     nullptr,
     texinfoOriginal,
     {SyntaxMenuFamily::Standalone, 73},
     wxTRANSLATE("Texinfo File"),
     true},
    // Pinned lexTypst / NP2LEX_TYPST.
    {wxTRANSLATE("Typst File"),
     typstExtensions,
     typstLists,
     typstStyles,
     {},
     SCLEX_TYPST,
     SyntaxLanguage::Typst,
     true,
     "//",
     "/*",
     "*/",
     SCE_TYPST_COMMENT_BLOCK,
     false,
     false,
     nullptr,
     typstOriginal,
     {SyntaxMenuFamily::Standalone, 77}},
    // Pinned lexVBScript / NP2LEX_VBSCRIPT.
    {wxTRANSLATE("VBScript"),
     vbsExtensions,
     vbsLists,
     vbsStyles,
     vbScriptProperties,
     SCLEX_VISUALBASIC,
     SyntaxLanguage::VbScript,
     true,
     "\'",
     nullptr,
     nullptr,
     SCE_VB_COMMENTLINE,
     false,
     false,
     nullptr,
     vbsOriginal,
     {SyntaxMenuFamily::VisualBasic, 2}},
    // Pinned lexVerilog / NP2LEX_VERILOG.
    {wxTRANSLATE("Verilog HDL Source"),
     verilogExtensions,
     verilogLists,
     verilogStyles,
     {},
     SCLEX_VERILOG,
     SyntaxLanguage::Verilog,
     true,
     "//",
     "/*",
     "*/",
     SCE_V_TASKMARKER,
     false,
     false,
     nullptr,
     verilogOriginal,
     {SyntaxMenuFamily::Standalone, 79}},
    // Pinned lexVHDL / NP2LEX_VHDL.
    {wxTRANSLATE("VHDL Source"),
     vhdlExtensions,
     vhdlLists,
     vhdlStyles,
     {},
     SCLEX_VHDL,
     SyntaxLanguage::Vhdl,
     true,
     "--",
     "/*",
     "*/",
     SCE_VHDL_TASKMARKER,
     false,
     false,
     nullptr,
     vhdlOriginal,
     {SyntaxMenuFamily::Standalone, 80}},
    // Pinned lexVim / NP2LEX_VIM.
    {wxTRANSLATE("Vim Script"),
     vimExtensions,
     vimLists,
     vimStyles,
     {},
     SCLEX_VIM,
     SyntaxLanguage::Vim,
     true,
     "\"",
     nullptr,
     nullptr,
     SCE_VIM_TASKMARKER,
     false,
     false,
     nullptr,
     vimOriginal,
     {SyntaxMenuFamily::Standalone, 81}},
    // Pinned lexVisualBasic / NP2LEX_VISUALBASIC.
    {wxTRANSLATE("Visual Basic"),
     vbExtensions,
     vbLists,
     vbStyles,
     {},
     SCLEX_VISUALBASIC,
     SyntaxLanguage::VisualBasic,
     true,
     "\'",
     nullptr,
     nullptr,
     SCE_VB_COMMENTLINE,
     false,
     false,
     nullptr,
     vbOriginal,
     {SyntaxMenuFamily::VisualBasic, 0}},
    // Pinned lexWASM / NP2LEX_WASM.
    {wxTRANSLATE("WebAssembly"),
     wasmExtensions,
     wasmLists,
     wasmStyles,
     {},
     SCLEX_WASM,
     SyntaxLanguage::Wasm,
     true,
     ";;",
     "(;",
     ";)",
     SCE_WASM_COMMENTBLOCK,
     false,
     false,
     nullptr,
     wasmOriginal,
     {SyntaxMenuFamily::Standalone, 84}},
    // Pinned lexWinHex / NP2LEX_WINHEX.
    {wxTRANSLATE("WinHex Script"),
     winhexExtensions,
     winhexLists,
     winhexStyles,
     {},
     SCLEX_WINHEX,
     SyntaxLanguage::WinHex,
     true,
     "//",
     nullptr,
     nullptr,
     SCE_WINHEX_COMMENTLINE,
     false,
     false,
     nullptr,
     winhexOriginal,
     {SyntaxMenuFamily::Standalone, 85}},
    {wxTRANSLATE("Apache Config"),
     apacheExtensions,
     configLists,
     configStyles,
     {},
     SCLEX_CONFIG,
     SyntaxLanguage::ApacheConfig,
     true,
     "#",
     nullptr,
     nullptr,
     SCE_CONF_COMMENT,
     false,
     false,
     nullptr,
     configOriginal,
     {SyntaxMenuFamily::Html, 8}},
    {wxTRANSLATE("Octave"),
     octaveExtensions,
     matlabLists,
     matlabStyles,
     originalDialectOneProperties,
     SCLEX_MATLAB,
     SyntaxLanguage::Octave,
     true,
     "%",
     "%{",
     "%}",
     SCE_MAT_TASKMARKER,
     false,
     false,
     nullptr,
     matlabOriginal,
     {SyntaxMenuFamily::Math, 2},
     wxTRANSLATE("Octave"),
     true},
    {wxTRANSLATE("Scilab"),
     scilabExtensions,
     matlabLists,
     matlabStyles,
     scilabProperties,
     SCLEX_MATLAB,
     SyntaxLanguage::Scilab,
     true,
     "//",
     "/*",
     "*/",
     SCE_MAT_TASKMARKER,
     false,
     false,
     nullptr,
     matlabOriginal,
     {SyntaxMenuFamily::Math, 3}},
    {wxTRANSLATE("VBA / VB 6.0"),
     vbaExtensions,
     vbLists,
     vbStyles,
     originalDialectOneProperties,
     SCLEX_VISUALBASIC,
     SyntaxLanguage::Vba,
     true,
     "'",
     nullptr,
     nullptr,
     SCE_VB_COMMENTLINE,
     false,
     false,
     nullptr,
     vbOriginal,
     {SyntaxMenuFamily::VisualBasic, 1}},

});

constexpr auto definitionIndices = [] {
    constexpr auto count = static_cast<size_t>(std::to_underlying(SyntaxLanguage::Count));
    static_assert(definitions.size() == count);
    std::array<size_t, count> indices{};
    for (size_t index = 0; index < definitions.size(); ++index) {
        const auto key = static_cast<size_t>(std::to_underlying(definitions[index].language));
        indices[key] = index;
    }
    return indices;
}();
static_assert(
    [] {
        for (size_t key = 0; key < definitionIndices.size(); ++key) {
            if (static_cast<size_t>(std::to_underlying(definitions[definitionIndices[key]].language)) != key)
                return false;
        }
        return true;
    }(),
    "missing syntax catalog entry");

} // namespace

std::span<const SyntaxDefinition> SyntaxCatalog() {
    return definitions;
}
std::span<const SyntaxMenuGroup> SyntaxMenuFamilies() {
    return menuFamilies;
}
std::vector<const SyntaxDefinition*> SyntaxMenuMembers(SyntaxMenuFamily family) {
    std::vector<const SyntaxDefinition*> members;
    members.reserve(SyntaxCatalog().size());
    for (const auto& definition : SyntaxCatalog())
        if (definition.menu.family == family) members.push_back(&definition);
    std::stable_sort(members.begin(), members.end(),
                     [](const auto* left, const auto* right) { return left->menu.order < right->menu.order; });
    return members;
}

const SyntaxDefinition& SyntaxFor(SyntaxLanguage language) {
    return definitions[definitionIndices[static_cast<size_t>(std::to_underlying(language))]];
}

std::optional<SyntaxLanguage> SyntaxFromOriginalSchemeId(int identity) {
    if (identity < 0) return std::nullopt;
    for (const auto& definition : SyntaxCatalog()) {
        if (definition.original.schemeId == identity &&
            SyntaxSettingsLanguage(definition.language) == definition.language)
            return definition.language;
    }
    return std::nullopt;
}

std::vector<int> OriginalFavoriteSchemeIds(const wxString& configuration) {
    // Pinned Helpers.cpp::ParseCommaList: decimal values, optional commas and whitespace.
    const auto bytes = configuration.Left(SyntaxSchemeLimits::FavoriteConfigCharacters).utf8_string();
    const char* cursor = bytes.c_str();
    std::vector<int> identities;
    for (size_t count = 0; count < SyntaxSchemeLimits::FavoriteCount; ++count) {
        char* end = nullptr;
        const auto identity = std::strtol(cursor, &end, 10);
        if (end == cursor) break;
        if (identity >= std::numeric_limits<int>::min() && identity <= std::numeric_limits<int>::max())
            identities.push_back(static_cast<int>(identity));
        cursor = *end == ',' ? end + 1 : end;
    }
    return identities;
}

std::vector<SyntaxLanguage> FavoriteSyntaxSchemes(const wxString& configuration) {
    std::vector<SyntaxLanguage> languages;
    for (const int identity : OriginalFavoriteSchemeIds(configuration)) {
        if (identity <= 0 || identity == SyntaxFor(SyntaxLanguage::SecondText).original.schemeId) continue;
        if (const auto language = SyntaxFromOriginalSchemeId(identity);
            language && std::ranges::find(languages, *language) == languages.end())
            languages.push_back(*language);
    }
    return languages;
}

SyntaxLanguage SyntaxSettingsLanguage(SyntaxLanguage language) {
    using enum SyntaxLanguage;
    if (language >= Html && language <= Jspx) return Html;
    if (language >= Xml && language <= Plist) return Xml;
    switch (language) {
    case ApacheConfig:
        return Config;
    case Octave:
    case Scilab:
        return Matlab;
    case Vba:
        return VisualBasic;
    case Scss:
    case Less:
    case Hss:
        return Css;
    case CShell:
    case M4:
        return Bash;
    case Jsx:
        return JavaScript;
    case Tsx:
        return TypeScript;
    case MarkdownGitLab:
    case MarkdownPandoc:
        return MarkdownGitHub;
    default:
        return language;
    }
}

const char* SyntaxSettingsSection(SyntaxLanguage language) {
    switch (SyntaxSettingsLanguage(language)) {
        using enum SyntaxLanguage;
    case Ruby:
        return rubySettingsSection;
    case Perl:
        return perlSettingsSection;
    case Tcl:
        return tclSettingsSection;
    case Cpp:
        return "C/C++ Source";
    case Java:
        return javaSettingsSection;
    case CSharp:
        return csharpSettingsSection;
    case Kotlin:
        return kotlinSettingsSection;
    case Batch:
        return batchSettingsSection;
    case PowerShell:
        return powershellSettingsSection;
    case AutoHotkey:
        return autohotkeySettingsSection;
    case Python:
        return "Python Script";
    case Json:
        return "JSON Document";
    case Html:
        return "Web Source Code";
    case Xml:
        return "XML Document";
    case Bash:
        return "Shell Script";
    case JavaScript:
        return "JavaScript";
    case TypeScript:
        return "TypeScript";
    case Rust:
        return rustSettingsSection;
    case Go:
        return goSettingsSection;
    case Lua:
        return luaSettingsSection;
    case MarkdownGitHub:
        return markdownSettingsSection;
    case Toml:
        return tomlSettingsSection;
    case Yaml:
        return yamlSettingsSection;
    case CMake:
        return cmakeSettingsSection;
    case Css:
        return cssSettingsSection;
    case Sql:
        return sqlSettingsSection;
    case Ini:
        return iniSettingsSection;
    case Makefile:
        return makeSettingsSection;
    case Diff:
        return diffSettingsSection;
    case Csv:
        return csvSettingsSection;
    case Swift:
        return swiftSettingsSection;
    case Zig:
        return zigSettingsSection;
    case SecondText:
        return secondtextSettingsSection;
    case Abaqus:
        return abaqusSettingsSection;
    case ActionScript:
        return actionscriptSettingsSection;
    case Smali:
        return smaliSettingsSection;
    case AnsiArt:
        return ansiSettingsSection;
    case Apdl:
        return apdlSettingsSection;
    case Assembly:
        return asmSettingsSection;
    case Asymptote:
        return asymptoteSettingsSection;
    case AutoIt3:
        return autoit3SettingsSection;
    case AviSynth:
        return avisynthSettingsSection;
    case Awk:
        return awkSettingsSection;
    case Blockdiag:
        return blockdiagSettingsSection;
    case Cangjie:
        return cangjieSettingsSection;
    case Cil:
        return cilSettingsSection;
    case CoffeeScript:
        return coffeescriptSettingsSection;
    case Config:
        return configSettingsSection;
    case D:
        return dSettingsSection;
    case Dart:
        return dartSettingsSection;
    case Elixir:
        return elixirSettingsSection;
    case Erlang:
        return erlangSettingsSection;
    case FSharp:
        return fsharpSettingsSection;
    case Fortran:
        return fortranSettingsSection;
    case Gn:
        return gnSettingsSection;
    case Gradle:
        return gradleSettingsSection;
    case GraphViz:
        return graphvizSettingsSection;
    case Groovy:
        return groovySettingsSection;
    case Haskell:
        return haskellSettingsSection;
    case Haxe:
        return haxeSettingsSection;
    case InnoSetup:
        return innoSettingsSection;
    case Jamfile:
        return jamfileSettingsSection;
    case Julia:
        return juliaSettingsSection;
    case LaTeX:
        return latexSettingsSection;
    case Lisp:
        return lispSettingsSection;
    case Llvm:
        return llvmSettingsSection;
    case Mathematica:
        return mathematicaSettingsSection;
    case Matlab:
        return matlabSettingsSection;
    case Nim:
        return nimSettingsSection;
    case Nsis:
        return nsisSettingsSection;
    case OCaml:
        return ocamlSettingsSection;
    case Pascal:
        return pascalSettingsSection;
    case Php:
        return phpSettingsSection;
    case PowerBuilder:
        return powerbuilderSettingsSection;
    case R:
        return rSettingsSection;
    case Rebol:
        return rebolSettingsSection;
    case ResourceScript:
        return resourceSettingsSection;
    case Sas:
        return sasSettingsSection;
    case Scala:
        return scalaSettingsSection;
    case Texinfo:
        return texinfoSettingsSection;
    case Typst:
        return typstSettingsSection;
    case VbScript:
        return vbsSettingsSection;
    case Verilog:
        return verilogSettingsSection;
    case Vhdl:
        return vhdlSettingsSection;
    case Vim:
        return vimSettingsSection;
    case VisualBasic:
        return vbSettingsSection;
    case Wasm:
        return wasmSettingsSection;
    case WinHex:
        return winhexSettingsSection;
    case PlainText:
        return textSettingsSection;
    default:
        std::unreachable();
    }
}

wxString SyntaxExtensionsFor(SyntaxLanguage language, const SyntaxExtensions& extensions) {
    const auto canonical = SyntaxSettingsLanguage(language);
    if (const auto found = extensions.find(canonical); found != extensions.end()) return found->second;
    wxString result;
    for (const auto* extension : SyntaxFor(canonical).extensions) {
        if (!result.empty()) result += "; ";
        result += wxString::FromUTF8(extension);
    }
    return result;
}

std::vector<wxString> SyntaxExtensionList(SyntaxLanguage language, const SyntaxExtensions& extensions) {
    std::vector<wxString> result;
    wxStringTokenizer tokens(SyntaxExtensionsFor(language, extensions), "; \t\r\n", wxTOKEN_STRTOK);
    while (tokens.HasMoreTokens())
        result.push_back(tokens.GetNextToken());
    return result;
}

wxString LanguageName(SyntaxLanguage language) {
    return wxGetTranslation(SyntaxFor(language).name);
}
bool LanguageCanFold(SyntaxLanguage language) {
    return SyntaxFor(language).canFold;
}

std::span<const SyntaxStyle> MarkupEmbeddedStyles() {
    return markupEmbeddedStyles;
}

SyntaxComments SyntaxCommentsFor(SyntaxLanguage language, int style, int lineState) {
    const auto& syntax = SyntaxFor(language);
    // Original EditAutoC.cpp line-state flags, shared with the pinned lexers.
    constexpr int InnoPreprocessor = 1 << 5;
    constexpr int InnoCodeSection = 1 << 6;
    constexpr int Vim9Script = 1 << 3;
    if (language == SyntaxLanguage::InnoSetup) {
        if (lineState & InnoCodeSection) return {"//", "{", "}"};
        if (lineState & InnoPreprocessor) return {";", "/*", "*/"};
        return {";", nullptr, nullptr};
    }
    if (language == SyntaxLanguage::Vim) return {lineState & Vim9Script ? "#" : "\"", nullptr, nullptr};
    if (language == SyntaxLanguage::GraphViz || language == SyntaxLanguage::Blockdiag)
        return lineState ? SyntaxComments{"//", "<!--", "-->"} : SyntaxComments{"//", "/*", "*/"};
    if (syntax.lexer != SCLEX_HTML && syntax.lexer != SCLEX_PHPSCRIPT)
        return {syntax.lineComment, syntax.blockCommentOpen, syntax.blockCommentClose, syntax.blockCommentNewLine};
    // EditAutoC.cpp::GetCurrentHtmlTextBlockEx and EditToggleComment{Line,Block}.
    if (style >= SCE_PHP_DEFAULT) return {"//", "/*", "*/"};
    if (style >= css_style(SCE_CSS_DEFAULT)) return {nullptr, "/*", "*/"};
    if (style >= js_style(SCE_JS_DEFAULT)) return {"//", "/*", "*/"};
    if (style >= SCE_HB_DEFAULT) return {"'", nullptr, nullptr};
    if (style >= SCE_H_SGML_DEFAULT) return {nullptr, "--", "--"};
    if (style == SCE_H_CDATA) return {"//", "/*", "*/"};
    return {nullptr, "<!--", "-->"};
}
