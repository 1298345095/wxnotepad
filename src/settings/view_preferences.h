#pragma once

#include "settings/original_settings_constants.h"
#include "editor/color_calltip_mode.h"
#include "editor/display_units.h"
#include <ScintillaTypes.h>
#include <wx/string.h>
#include <utility>

class IniDocument;

enum class TitlePathNameFormat { NameOnly = 0, NameFirst = 1, FullPath = 2 };

// Defaults and INI names follow Notepad4 89b8b36, Notepad4.cpp::LoadSettings.
struct ViewPreferences {
    static constexpr auto DefaultToolbarButtons =
        "22 3 0 1 27 2 0 4 18 19 0 5 6 0 7 8 9 20 0 10 11 0 12 0 24 0 13 14 0 15 16 0 17";
    EscapeFunction escapeFunction = EscapeFunction::None;
    TitlePathNameFormat pathNameFormat = TitlePathNameFormat::NameFirst;
    int renderingTechnology = std::to_underlying(Scintilla::Technology::DirectWrite);
    Scintilla::Bidirectional bidirectional = Scintilla::Bidirectional::Disabled;
    int fontQuality = std::to_underlying(Scintilla::FontQuality::QualityLcdOptimized);
    bool editLayoutRTL = false;
    bool windowLayoutRTL = false;
    bool useInlineIME = true;
    bool showMenu = true;
    bool showToolbar = true;
    bool showStatusbar = true;
    bool alwaysOnTop = false;
    bool minimizeToTray = false;
    TransparentMode transparentMode = TransparentMode::Off;
    int autoScaleToolbar = DisplayUnits::DefaultDpi;
    wxString toolbarButtons = DefaultToolbarButtons;
    int fullScreenMode = FullScreenMode_Default;
    bool wordWrap = true;
    int zoomLevel = DisplayUnits::ZoomPercentScale;
    int wordWrapMode = std::to_underlying(Scintilla::Wrap::Auto);
    WrapContinuationIndent wordWrapIndent = WrapContinuationIndent::None;
    bool wordWrapSelectSubLine = false;
    bool showWordWrapSymbols = false;
    int wordWrapSymbols = 2;
    int highlightCurrentLine = 12;
    int endAtLastLine = 1;
    // wxnotepad opt-in; false retains original growth-only width tracking.
    bool autoShrinkScrollWidth = false;
    bool showLineNumbers = true;
    bool showBookmarkMargin = false;
    int changeHistoryMarker = 0;
    bool matchBraces = true;
    bool showCodeFolding = true;
    bool highlightCurrentBlock = true;
    bool viewWhiteSpace = false;
    bool showIndentGuides = false;
    bool viewEOLs = false;
    bool showUnicodeControlCharacter = false;
    ColorCallTipMode showCallTip = ColorCallTipMode::Off;
    bool operator==(const ViewPreferences&) const = default;
};

namespace ViewPreferencesIO {
void Read(const IniDocument& document, ViewPreferences& values);
void Write(IniDocument& document, const ViewPreferences& values, const ViewPreferences* previous);
} // namespace ViewPreferencesIO
