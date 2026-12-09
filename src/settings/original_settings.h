#pragma once

#include "settings/original_settings_constants.h"
#include "settings/indentation_preferences.h"
#include "editor/font_settings.h"
#include "settings/view_preferences.h"
#include "editor/comment_commands.h"
#include <utility>
#include "settings/ui_language.h"
#include "document/encoding/encoding_detection.h"
#include "editor/caret_appearance.h"
#include "editor/word_completion.h"
#include "settings/file_watching_options.h"
#include "settings/print_options.h"
#include "settings/auto_save_options.h"
#include "syntax/syntax_catalog.h"
#include <ScintillaTypes.h>
#include <wx/string.h>
#include <array>
#include <vector>

enum class ColorMode { System = 0, Light = 1, Dark = 2 };

enum class TitlePathNameFormat { NameOnly = 0, NameFirst = 1, FullPath = 2 };
enum class SelectionAction : unsigned char { Google, Bing, Wikipedia, Custom1, Custom2 };

struct OriginalSettings : ViewPreferences {
    FontSettings fonts;
    ColorMode colorMode = ColorMode::System;
    SyntaxExtensions schemeExtensions;
    bool saveSettings = true;
    bool saveBeforeRunningTools = false;
    bool reuseWindow = false;
    bool singleFileInstance = true;
    bool stickyWindowPosition = false;
    bool multiFileArg = false;
    bool readOnlyMode = false;
    wxString openWithDirectory;
    wxString favoritesDirectory;
    wxString defaultDirectory;
    int runCommandWidthDIP = 0;
    uint16_t uiLanguage = UILanguage::System;
    int opacityLevel = 75;
    wxString toolbarImage;
    EscapeFunction escapeFunction = EscapeFunction::None;
    TitlePathNameFormat pathNameFormat = TitlePathNameFormat::NameFirst;
    bool simpleIndentGuides = false;
    bool autoSelect = true;
    int defaultScheme = 0;
    wxString favoriteSchemes;
    bool noCgiGuess = false;
    bool noHtmlGuess = false;
    bool noAutoDetection = false;
    bool fixLineEndings = false;
    bool fixTrailingBlanks = false;
    PrintOptions printing;
    FileWatchingOptions fileWatching;
    AutoSaveOptions autoSave;
    EncodingOptions encoding;
    int zoomLevel = DisplayUnits::ZoomPercentScale;
    int renderingTechnology = std::to_underlying(Scintilla::Technology::DirectWrite);
    Scintilla::Bidirectional bidirectional = Scintilla::Bidirectional::Disabled;
    int fontQuality = std::to_underlying(Scintilla::FontQuality::QualityLcdOptimized);
    bool editLayoutRTL = false;
    bool windowLayoutRTL = false;
    bool useInlineIME = true;
    CaretAppearance caret;
    int longLinesLimit = 80;
    bool markLongLines = false;
    int longLineMode = 1;
    int selectOption = SelectOption_Default;
    int autoInsertMask = AutoInsertMask_Default;
    AsmLineCommentChar asmLineCommentChar = AsmLineCommentChar::Semicolon;
    WordCompletionSettings completion;
    int markOccurrences = MarkOccurrenceOption_Default;
    bool saveFindReplace = false;
    bool saveRecentFiles = false;
    int maxRecentFiles = OriginalSettingLimits::MinRecentFiles;
    bool relativeFileMRU = true;
    bool portableMyDocs = true;
    std::vector<wxString> recentFiles;
    int findReplaceOption = FindReplaceOption_Default;
    int findReplaceOpacityLevel = 75;
    int findReplaceFlag = 0;
    std::vector<wxString> recentFind;
    std::vector<wxString> recentReplace;
    int lineSelection = 1;
    int defaultEOLMode = 0;
    bool warnLineEndings = true;
    IndentationPreferences indentation;
    wxString dateTimeShort;
    wxString dateTimeLong;
    bool operator==(const OriginalSettings&) const = default;
};
