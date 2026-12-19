#include "app/startup_options.h"
#include "app/new_window.h"
#include "settings/original_settings.h"
#include "settings/original_settings_constants.h"
#include "editor/title_excerpt.h"
#include "text/ascii_case.h"
#include <wx/app.h>
#include <array>
#include <algorithm>
#include <cwchar>
#include <limits>
#include <utility>

namespace {
struct StartupParser {
    StartupOptions options;
    // Pinned Notepad4::lpFileList collects at most 32 arguments.
    static constexpr size_t MaximumFiles = 32;

    bool ParseEncoding(const wxString& value) {
        long setting = 0;
        if (!value.ToLong(&setting) || setting < std::numeric_limits<int>::min() ||
            setting > std::numeric_limits<int>::max())
            return false;
        options.request.encoding = DefaultEncodingChoice(static_cast<int>(setting));
        if (!options.request.encoding) return false;
        return true;
    }

    bool ParseScheme(const wxString& value) {
        long setting = 0;
        if (!value.ToLong(&setting) || setting < 0 ||
            setting >= static_cast<int>(std::to_underlying(SyntaxLanguage::Count)))
            return false;
        options.request.scheme = static_cast<SyntaxLanguage>(setting);
        return true;
    }

    bool ParseCaret(const wxString& value) {
        const auto parts = wxSplit(value, ',');
        wxLongLong_t parsedLine = 0;
        wxLongLong_t parsedColumn = 0;
        if (parts.size() != 2 || !parts[0].ToLongLong(&parsedLine) || !parts[1].ToLongLong(&parsedColumn) ||
            parsedLine <= 0 || parsedColumn <= 0 || parsedLine > std::numeric_limits<Scintilla::Position>::max() ||
            parsedColumn > std::numeric_limits<Scintilla::Position>::max())
            return false;
        options.request.line = static_cast<Scintilla::Position>(parsedLine);
        options.request.column = static_cast<Scintilla::Position>(parsedColumn);
        return true;
    }

    bool ParseInitialLocation(const wxString& value, bool displayColumns) {
        // Pinned Helpers.cpp::ParseCommaList64 accepts decimal prefixes and up
        // to three numbers, saturating overflows through the CRT conversion.
        const auto& text = value.ToStdWstring();
        const wchar_t* current = text.c_str();
        std::array<intptr_t, 3> values{};
        size_t count = 0;
        for (; count < values.size(); ++count) {
            wchar_t* end = nullptr;
            values[count] = static_cast<intptr_t>(std::wcstoll(current, &end, 10));
            if (end == current) break;
            current = *end == L',' ? end + 1 : end;
        }
        if (!count) return false;
        constexpr unsigned MaximumJumpTabWidth = OriginalSettingLimits::MaxTabWidth;
        const auto type = displayColumns ? std::min(static_cast<unsigned>(values[2]), MaximumJumpTabWidth)
                                               << InitialLocation::TabWidthShift
                                         : static_cast<unsigned>(std::to_underlying(Scintilla::ColumnType::Character)) +
                                               static_cast<unsigned>(values[2] & 1);
        options.request.initialLocation = InitialLocation{values[0], values[1], type};
        return true;
    }

    void CollectFiles(int argc, const wxCmdLineArgsArray& argv, int& index) {
        while (index < argc && options.files.size() < MaximumFiles)
            options.files.emplace_back(argv[index++]);
        if (!options.files.empty()) {
            options.request.startup = options.files.front();
            options.request.ordinaryFile = true;
        }
    }

    void AppendPathArguments(int argc, const wxCmdLineArgsArray& argv, int& index) {
        while (index < argc)
            options.request.startup += " " + wxString(argv[index++]);
    }

    bool ParseSourceEncoding(const wxString& argument) {
        const auto detected = MatchSourceEncoding(argument.utf8_string());
        options.unsupportedSourceCodePage = detected.unsupportedCodePage;
        if (options.unsupportedSourceCodePage.has_value()) return false;
        if (detected.systemDefault)
            options.request.source = DocumentLoad::NativeAnsiSource{};
        else if (detected.encoding)
            options.request.source = EncodingChoice(*detected.encoding, detected.bom, false, detected.systemOem);
        else
            options.request.source = std::monostate{};
        return true;
    }

    std::optional<bool> ParseInternalOption(const wxString& argument, int argc, const wxCmdLineArgsArray& argv,
                                            int& index) {
        if (argument == "--config") {
            if (index == argc || wxString(argv[index]).empty()) {
                options.missingParameter = argument;
                return false;
            }
            options.configuration = argv[index++];
            return true;
        }
        if (argument == "--read-only") {
            options.request.readOnly = true;
            return true;
        }
        if (index == argc) return std::nullopt;
#ifdef __WXMSW__
        if (argument == "--elevation-ready") {
            options.elevationReady = argv[index++];
            return true;
        }
#endif
        if (argument == "--observe") {
            options.observationSwitches.push_back(index - 1);
            options.observation = argv[index++];
        } else if (argument == "--startup-file")
            options.request.startup = argv[index++];
        else if (argument == "--window-position") {
            options.windowPosition = argv[index++];
            options.advancedWindowPosition.reset();
            options.publicWindowPosition = false;
        } else if (argument == "--startup-color-mode") {
            long value = 0;
            if (!wxString(argv[index++]).ToLong(&value) || value < std::to_underlying(ColorMode::System) ||
                value > std::to_underlying(ColorMode::Dark))
                return false;
            options.colorMode = static_cast<ColorMode>(value);
        } else if (argument == "--startup-encoding")
            return ParseEncoding(argv[index++]);
        else if (argument == "--startup-source-encoding") {
            long setting = 0;
            if (!wxString(argv[index++]).ToLong(&setting) || setting < std::numeric_limits<int>::min() ||
                setting > std::numeric_limits<int>::max())
                return false;
            const auto choice = DefaultEncodingChoice(static_cast<int>(setting));
            if (!choice) return false;
            options.request.source = *choice;
        } else if (argument == "--startup-scheme")
            return ParseScheme(argv[index++]);
        else if (argument == "--startup-caret")
            return ParseCaret(argv[index++]);
        else
            return std::nullopt;
        return true;
    }

    bool ParseCurrentEncoding(const wxString& option) {
        // Pinned ParseCommandLineEncoding/ParseCommandLineOption grammar.
        auto suffix = LowerAscii(option);
        if (suffix == "a" || suffix == "ansi" || suffix == "mbcs") {
            options.request.currentEncoding = NativeEncodingChoice();
            return options.request.currentEncoding.has_value();
        }
        FileEncoding format = FileEncoding::Utf16Le;
        if (suffix == "w") {
            options.request.currentEncoding = EncodingChoice(format, true);
            return true;
        }
        if (suffix.StartsWith("utf")) {
            suffix = suffix.Mid(3);
            if (suffix.StartsWith("-")) suffix = suffix.Mid(1);
            if (suffix.StartsWith("8")) {
                format = FileEncoding::Utf8;
                suffix = suffix.Mid(1);
            } else if (suffix.StartsWith("16"))
                suffix = suffix.Mid(2);
            else
                return false;
        } else if (suffix.StartsWith("unicode"))
            suffix = suffix.Mid(7);
        else
            return false;
        if (suffix.StartsWith("-")) suffix = suffix.Mid(1);
        if (format != FileEncoding::Utf8 && (suffix.StartsWith("le") || suffix.StartsWith("be"))) {
            if (suffix.StartsWith("be")) format = FileEncoding::Utf16Be;
            suffix = suffix.Mid(2);
            if (suffix.StartsWith("-")) suffix = suffix.Mid(1);
        }
        if (!suffix.empty() && suffix != "bom" && suffix != "sig" && suffix != "signature") return false;
        options.request.currentEncoding = EncodingChoice(format, format != FileEncoding::Utf8 || !suffix.empty());
        return true;
    }

    bool ParseSchemeAlias(const wxString& option) {
        if (option.CmpNoCase("d") != 0 && option.CmpNoCase("h") != 0 && option.CmpNoCase("x") != 0) return false;
        options.request.scheme = option.CmpNoCase("d") == 0   ? SyntaxLanguage::PlainText
                                 : option.CmpNoCase("h") == 0 ? SyntaxLanguage::Html
                                                              : SyntaxLanguage::Xml;
        options.schemeAlias = options.request.scheme;
        options.schemeName.clear();
        return true;
    }

    bool ParseOriginalFlag(const wxString& option) {
        if (ParseCurrentEncoding(option)) return true;
        if (ParseSchemeAlias(option)) return true;
        if (option.CmpNoCase("cr") == 0)
            options.request.eol = Scintilla::EndOfLine::Cr;
        else if (option.CmpNoCase("lf") == 0)
            options.request.eol = Scintilla::EndOfLine::Lf;
        else if (option.CmpNoCase("crlf") == 0 || option.CmpNoCase("cr-lf") == 0)
            options.request.eol = Scintilla::EndOfLine::CrLf;
        else if (option.CmpNoCase("n") == 0 || option.CmpNoCase("ns") == 0 || option.CmpNoCase("r") == 0 ||
                 option.CmpNoCase("rs") == 0)
            options.routing = std::pair{option.Lower().StartsWith("r"), option.length() == 2};
        else if (option.CmpNoCase("b") == 0)
            options.pasteBoard = true;
        else if (option.CmpNoCase("c") == 0)
            options.clipboardImport = true;
        else if (option == "i" || option == "I")
            options.startInTray = true;
        else if (option.CmpNoCase("ro") == 0)
            options.request.readOnly = true;
        else if (option.CmpNoCase("o") == 0)
            options.alwaysOnTop = true;
        else if (option.CmpNoCase("o0") == 0 || option.CmpNoCase("o-") == 0 || option.CmpNoCase("oo") == 0)
            options.alwaysOnTop = false;
        else if (option.CmpNoCase("q") == 0)
            options.request.quietCreate = true;
        else if (option.CmpNoCase("l") == 0)
            options.request.changeNotify = true;
        else if (option.CmpNoCase("l0") == 0 || option.CmpNoCase("l-") == 0 || option.CmpNoCase("lo") == 0)
            options.request.changeNotify = false;
        else if (option == "?")
            options.help = true;
        else
            return false;
        return true;
    }

    static bool IsSearchOption(const wxString& option) {
        const auto name = option.Lower();
        return name == "m" || name == "mr" || name == "mb" || name == "m-" || name == "mr-" || name == "mb-";
    }

    std::optional<bool> ParseOriginalParameter(const wxString& argument, const wxString& option, int argc,
                                               const wxCmdLineArgsArray& argv, int& index) {
#ifdef __WXMSW__
        if (option.CmpNoCase("z") == 0) {
            // Original IFEO /z consumes the debugged Notepad executable and forces one pathname.
            if (index < argc) ++index;
            options.notepadReplacement = true;
            return true;
        }
        if (options.notepadReplacement && (option.CmpNoCase("p") == 0 || option.CmpNoCase("pt") == 0)) {
            if (option.CmpNoCase("p") == 0)
                options.startupPrint = true;
            else {
                constexpr int NamedPrintArguments = 2;
                constexpr int NamedPrintArgumentsWithMetadata = 4;
                const int count = argc - index;
                if ((count != NamedPrintArguments && count != NamedPrintArgumentsWithMetadata) ||
                    wxString(argv[index]).empty() || wxString(argv[index + 1]).empty()) {
                    options.invalidPrintArguments = true;
                    return false;
                }
                options.request.startup = argv[index++];
                options.startupPrinter = argv[index++];
                // Approved compatibility metadata is opaque, including empty strings.
                index = argc;
                options.request.ordinaryFile = true;
                options.startupPrint = true;
            }
            return true;
        }
#endif
        auto placement = option.Lower();
        if (placement.StartsWith("pos"))
            placement = placement.Mid(3);
        else if (placement.StartsWith("p"))
            placement = placement.Mid(1);
        else
            placement.clear();
        if (placement.StartsWith(":")) placement = placement.Mid(1);
        if (IsAdvancedWindowPosition(placement)) {
            options.advancedWindowPosition = placement;
            options.windowPosition.reset();
        } else if (option.CmpNoCase("pos") == 0 || option.CmpNoCase("pos:") == 0 || option.CmpNoCase("p:") == 0) {
            if (index == argc || !ParseWindowPosition(argv[index])) return false;
            options.windowPosition = argv[index++];
            options.advancedWindowPosition.reset();
            options.publicWindowPosition = true;
        } else if (option.CmpNoCase("e") == 0 && index < argc)
            return ParseSourceEncoding(argv[index++]);
        else if (option.CmpNoCase("t") == 0 && index < argc) {
            const wxString text(argv[index++]);
            // Original ExtractFirstArgument trims ASCII spaces only.
            const auto first = text.find_first_not_of(' ');
            options.request.titleExcerpt = BoundStartupTitleExcerpt(
                first == wxString::npos ? wxString{} : text.Mid(first, text.find_last_not_of(' ') - first + 1));
        } else if (option.CmpNoCase("s") == 0 && index < argc)
            options.schemeName = argv[index++];
        else if (IsSearchOption(option) && index < argc) {
            const auto name = option.Lower();
            options.request.search =
                StartupSearch{argv[index++], name.StartsWith("mr"), name.StartsWith("mb"), name.EndsWith("-")};
        } else if ((option == "g" || option == "G") && index < argc) {
            if (ParseInitialLocation(argv[index], option == "G")) {
                ++index;
            } else {
                // Original nonnumeric g/G operands fall back to the whole
                // remaining pathname, including the option's prefix.
                options.request.startup = argument;
                options.request.ordinaryFile = true;
                AppendPathArguments(argc, argv, index);
            }
        } else
            return std::nullopt;
        return true;
    }

    static wxString OptionName(const wxString& argument) {
        if (argument.StartsWith("--")) return argument.Mid(2);
        if (argument.StartsWith("-")) return argument.Mid(1);
#ifdef __WXMSW__
        if (argument.StartsWith("/")) return argument.Mid(1);
#endif
        return {};
    }

    bool ParseFileArgument(const wxString& argument, int argc, const wxCmdLineArgsArray& argv, int& index,
                           bool multipleFiles) {
        if (!options.request.startup.empty() || argument.StartsWith("-")) return false;
        options.request.startup = argument;
        options.request.ordinaryFile = true;
#ifdef __WXMSW__
        if (options.notepadReplacement) multipleFiles = false;
#endif
        if (multipleFiles) {
            options.fileArgumentsBegin = index - 1;
            options.files.push_back(argument);
            CollectFiles(argc, argv, index);
        } else {
            // The original single-file mode treats the remaining command
            // line as one pathname, including unquoted spaces.
            AppendPathArguments(argc, argv, index);
        }
        return true;
    }

    std::optional<bool> ParseOption(const wxString& argument, const wxString& option, int argc,
                                    const wxCmdLineArgsArray& argv, int& index) {
        if (const auto parsed = ParseInternalOption(argument, argc, argv, index); parsed.has_value()) return parsed;
        if (const auto parsed = ParseOriginalParameter(argument, option, argc, argv, index); parsed.has_value())
            return parsed;
        if (ParseOriginalFlag(option)) return true;
        return std::nullopt;
    }

    bool Parse(int argc, const wxCmdLineArgsArray& argv, bool multipleFiles) {
        int index = 1;
        while (index < argc) {
            const wxString argument(argv[index++]);
            const auto option = OptionName(argument);
            if ((option.CmpNoCase("e") == 0 || option.CmpNoCase("s") == 0 || option.CmpNoCase("t") == 0 ||
                 IsSearchOption(option) || option == "g" || option == "G") &&
                index == argc) {
                options.missingParameter = argument;
                return false;
            }
            if (argument == "+") {
                options.fileArgumentsBegin = index - 1;
                CollectFiles(argc, argv, index);
                return true;
            }
            if (argument == "-" || argument == "--") {
                if (index == argc || !options.request.startup.empty()) return false;
                options.request.startup = argv[index++];
                options.request.ordinaryFile = true;
                AppendPathArguments(argc, argv, index);
                continue;
            }
            if (const auto parsed = ParseOption(argument, option, argc, argv, index); parsed.has_value()) {
                if (!*parsed) return false;
                continue;
            }
            return ParseFileArgument(argument, argc, argv, index, multipleFiles);
        }
        return true;
    }
};
} // namespace

StartupOptions ParseStartupOptions(int argc, const wxCmdLineArgsArray& argv, bool multipleFiles) {
    StartupParser parser;
    parser.options.valid = parser.Parse(argc, argv, multipleFiles);
    return std::move(parser.options);
}
