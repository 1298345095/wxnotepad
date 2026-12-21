#include "settings/view_preferences.h"
#include "settings/ini_preference_reader.h"
#include "settings/ini_preference_writer.h"
#include <algorithm>

namespace {
void VisitPlainFields(const auto& visit) {
    visit("ShowMenu", &ViewPreferences::showMenu);
    visit("ShowToolbar", &ViewPreferences::showToolbar);
    visit("ShowStatusbar", &ViewPreferences::showStatusbar);
    visit("AlwaysOnTop", &ViewPreferences::alwaysOnTop);
    visit("MinimizeToTray", &ViewPreferences::minimizeToTray);
    visit("TransparentMode", &ViewPreferences::transparentMode);
    visit("AutoScaleToolbar", &ViewPreferences::autoScaleToolbar);
    visit("ToolbarButtons", &ViewPreferences::toolbarButtons);
    visit("FullScreenMode", &ViewPreferences::fullScreenMode);
    visit("WordWrap", &ViewPreferences::wordWrap);
    visit("ZoomLevel", &ViewPreferences::zoomLevel);
    visit("WordWrapSelectSubLine", &ViewPreferences::wordWrapSelectSubLine);
    visit("ShowWordWrapSymbols", &ViewPreferences::showWordWrapSymbols);
    visit("AutoShrinkScrollWidth", &ViewPreferences::autoShrinkScrollWidth, "wxnotepad");
    visit("ShowLineNumbers", &ViewPreferences::showLineNumbers);
    visit("ShowBookmarkMargin", &ViewPreferences::showBookmarkMargin);
    visit("ChangeHistoryMarker", &ViewPreferences::changeHistoryMarker);
    visit("MatchBraces", &ViewPreferences::matchBraces);
    visit("ShowCodeFolding", &ViewPreferences::showCodeFolding);
    visit("HighlightCurrentBlock", &ViewPreferences::highlightCurrentBlock);
    visit("ViewWhiteSpace", &ViewPreferences::viewWhiteSpace);
    visit("ShowIndentGuides", &ViewPreferences::showIndentGuides);
    visit("ViewEOLs", &ViewPreferences::viewEOLs);
    visit("ShowUnicodeControlCharacter", &ViewPreferences::showUnicodeControlCharacter);
}
} // namespace

namespace ViewPreferencesIO {
void Read(const IniDocument& document, ViewPreferences& values) {
    const ViewPreferences defaults;
    VisitPlainFields(IniPreferenceReader{document, values, defaults});
    values.escapeFunction = static_cast<EscapeFunction>(
        std::clamp(document.ReadInt("EscFunction", std::to_underlying(defaults.escapeFunction)),
                   std::to_underlying(EscapeFunction::None), std::to_underlying(EscapeFunction::Exit)));
    values.pathNameFormat = static_cast<TitlePathNameFormat>(std::clamp(
        document.ReadInt("PathNameFormat", std::to_underlying(defaults.pathNameFormat)),
        std::to_underlying(TitlePathNameFormat::NameOnly), std::to_underlying(TitlePathNameFormat::FullPath)));
    values.renderingTechnology = std::clamp(document.ReadInt("RenderingTechnology", defaults.renderingTechnology),
                                            std::to_underlying(Scintilla::Technology::Default),
                                            std::to_underlying(Scintilla::Technology::DirectWrite1));
    values.bidirectional = static_cast<Scintilla::Bidirectional>(std::clamp(
        document.ReadInt("Bidirectional", std::to_underlying(defaults.bidirectional)),
        std::to_underlying(Scintilla::Bidirectional::Disabled), std::to_underlying(Scintilla::Bidirectional::R2L)));
    values.fontQuality = std::clamp(document.ReadInt("FontQuality", defaults.fontQuality),
                                    std::to_underlying(Scintilla::FontQuality::QualityDefault),
                                    std::to_underlying(Scintilla::FontQuality::QualityLcdOptimized));
    values.useInlineIME = document.ReadBool("UseInlineIME", defaults.useInlineIME);
#ifdef __WXMSW__
    values.editLayoutRTL = document.ReadBool("EditLayoutRTL", defaults.editLayoutRTL);
#endif
    values.windowLayoutRTL = document.ReadBool("WindowLayoutRTL", defaults.windowLayoutRTL);
    values.wordWrapMode =
        std::clamp(document.ReadInt("WordWrapMode", defaults.wordWrapMode), std::to_underlying(Scintilla::Wrap::Word),
                   std::to_underlying(Scintilla::Wrap::Auto));
    values.wordWrapIndent = static_cast<WrapContinuationIndent>(std::clamp(
        document.ReadInt("WordWrapIndent", std::to_underlying(defaults.wordWrapIndent)),
        std::to_underlying(WrapContinuationIndent::None), std::to_underlying(WrapContinuationIndent::DeepIndent)));
    values.endAtLastLine = std::clamp(document.ReadInt("EndAtLastLine", defaults.endAtLastLine), 0, 4);
    values.zoomLevel = std::clamp(values.zoomLevel, Scintilla::MinZoomLevel, Scintilla::MaxZoomLevel);
    const int callTipMode = document.ReadInt("ShowCallTip", std::to_underlying(defaults.showCallTip));
    if (callTipMode >= std::to_underlying(ColorCallTipMode::Off) &&
        callTipMode <= std::to_underlying(ColorCallTipMode::ABGR))
        values.showCallTip = static_cast<ColorCallTipMode>(callTipMode);
    else
        values.showCallTip = defaults.showCallTip;
    const int wrapSymbols = std::clamp(document.ReadInt("WordWrapSymbols", defaults.wordWrapSymbols), 0, 32);
    values.wordWrapSymbols = std::min(wrapSymbols % 10, 2) + (wrapSymbols / 10) * 10;
    const int currentLine = document.ReadInt("HighlightCurrentLine", defaults.highlightCurrentLine);
    values.highlightCurrentLine = std::clamp(currentLine % 10, 0, 2) + (currentLine >= 10 ? 10 : 0);
}

void Write(IniDocument& document, const ViewPreferences& values, const ViewPreferences* previous) {
    const ViewPreferences defaults;
    ViewPreferences stored;
    auto merged = values;
    if (previous) {
        Read(document, stored);
        merged.fullScreenMode =
            MergePreferenceFlags(values.fullScreenMode, previous->fullScreenMode, stored.fullScreenMode);
        // The original INI packs two choices into decimal digits: before/after
        // wrap and line highlight mode/subline. Each dropdown changes a whole digit.
        for (const auto field : {&ViewPreferences::wordWrapSymbols, &ViewPreferences::highlightCurrentLine}) {
            const int local = values.*field;
            const int prior = previous->*field;
            if (local == prior) continue;
            const int units = local % 10 == prior % 10 ? stored.*field % 10 : local % 10;
            const int tens = local / 10 == prior / 10 ? stored.*field / 10 : local / 10;
            merged.*field = units + 10 * tens;
        }
    }
    const IniPreferenceWriter write{document, merged, defaults, previous, stored};
    VisitPlainFields(write);
    write("EscFunction", &ViewPreferences::escapeFunction);
    write("PathNameFormat", &ViewPreferences::pathNameFormat);
#ifdef __WXMSW__
    write("RenderingTechnology", &ViewPreferences::renderingTechnology);
    write("FontQuality", &ViewPreferences::fontQuality);
    write("UseInlineIME", &ViewPreferences::useInlineIME);
    write("EditLayoutRTL", &ViewPreferences::editLayoutRTL);
#endif
    write("Bidirectional", &ViewPreferences::bidirectional);
    write("WindowLayoutRTL", &ViewPreferences::windowLayoutRTL);
    write("WordWrapMode", &ViewPreferences::wordWrapMode);
    write("WordWrapIndent", &ViewPreferences::wordWrapIndent);
    write("WordWrapSymbols", &ViewPreferences::wordWrapSymbols);
    write("HighlightCurrentLine", &ViewPreferences::highlightCurrentLine);
    write("EndAtLastLine", &ViewPreferences::endAtLastLine);
    write("ShowCallTip", &ViewPreferences::showCallTip);
}
} // namespace ViewPreferencesIO
