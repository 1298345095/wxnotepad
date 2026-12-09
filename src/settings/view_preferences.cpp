#include "settings/view_preferences.h"
#include "settings/ini_document.h"
#include <algorithm>
#include <type_traits>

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
    VisitPlainFields([&]<typename T>(const char* key, T ViewPreferences::* member, const char* section = "Settings") {
        auto& value = values.*member;
        if constexpr (std::is_same_v<T, bool>)
            value = document.ReadBool(key, defaults.*member, section);
        else if constexpr (std::is_same_v<T, wxString>)
            value = document.ReadString(key, defaults.*member, section);
        else
            value = static_cast<T>(document.ReadInt(key, static_cast<int>(defaults.*member), section));
    });
    values.wordWrapMode =
        std::clamp(document.ReadInt("WordWrapMode", defaults.wordWrapMode), std::to_underlying(Scintilla::Wrap::Word),
                   std::to_underlying(Scintilla::Wrap::Auto));
    values.wordWrapIndent = static_cast<WrapContinuationIndent>(std::clamp(
        document.ReadInt("WordWrapIndent", std::to_underlying(defaults.wordWrapIndent)),
        std::to_underlying(WrapContinuationIndent::None), std::to_underlying(WrapContinuationIndent::DeepIndent)));
    values.endAtLastLine = std::clamp(document.ReadInt("EndAtLastLine", defaults.endAtLastLine), 0, 4);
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
    if (previous) Read(document, stored);
    const auto write = [&]<typename T>(const char* key, T ViewPreferences::* member, const char* section = "Settings") {
        // Preserve another window's effective change; otherwise retain the
        // established normalization and removal of explicitly stored defaults.
        if (previous && previous->*member == values.*member && stored.*member != values.*member) return;
        if constexpr (std::is_same_v<T, wxString>)
            document.WriteString(key, values.*member, defaults.*member, section);
        else
            document.WriteInt(key, static_cast<int>(values.*member), static_cast<int>(defaults.*member), section);
    };
    VisitPlainFields(write);
    write("WordWrapMode", &ViewPreferences::wordWrapMode);
    write("WordWrapIndent", &ViewPreferences::wordWrapIndent);
    write("WordWrapSymbols", &ViewPreferences::wordWrapSymbols);
    write("HighlightCurrentLine", &ViewPreferences::highlightCurrentLine);
    write("EndAtLastLine", &ViewPreferences::endAtLastLine);
    write("ShowCallTip", &ViewPreferences::showCallTip);
}
} // namespace ViewPreferencesIO
