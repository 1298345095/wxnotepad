#pragma once

#include "app/window_request.h"
#include <vector>

class wxCmdLineArgsArray;
enum class ColorMode;

struct StartupOptions {
    WindowRequest request;
    wxString observation;
    std::vector<int> observationSwitches;
#ifdef __WXMSW__
    wxString elevationReady;
#endif
    std::optional<wxString> configuration;
    std::optional<wxString> windowPosition;
    std::optional<wxString> advancedWindowPosition;
    bool publicWindowPosition = false;
    wxString schemeName;
    std::optional<SyntaxLanguage> schemeAlias;
    std::optional<unsigned> unsupportedSourceCodePage;
    wxString missingParameter;
    bool help = false;
    bool clipboardImport = false;
    bool pasteBoard = false;
    bool startInTray = false;
#ifdef __WXMSW__
    bool notepadReplacement = false;
    bool startupPrint = false;
    bool invalidPrintArguments = false;
    wxString startupPrinter;
#endif
    std::optional<std::pair<bool, bool>> routing;
    std::optional<bool> alwaysOnTop;
    std::optional<ColorMode> colorMode;
    std::vector<wxString> files;
    int fileArgumentsBegin = 0;

    bool valid = false;
};

StartupOptions ParseStartupOptions(int argc, const wxCmdLineArgsArray& argv, bool multipleFiles);
