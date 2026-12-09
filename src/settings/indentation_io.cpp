#include "settings/indentation_io.h"
#include "settings/ini_document.h"
#include "settings/original_settings_constants.h"
#include <algorithm>

namespace {
void ReadWidths(const IniDocument& document, const wxString& section, OriginalTabs& tabs) {
    tabs.tabWidth =
        std::clamp(document.ReadInt("TabWidth", tabs.tabWidth, section), 1, OriginalSettingLimits::MaxTabWidth);
    tabs.indentWidth =
        std::clamp(document.ReadInt("IndentWidth", tabs.indentWidth, section), 0, OriginalSettingLimits::MaxTabWidth);
}

void WriteWidths(IniDocument& document, const wxString& section, const OriginalTabs& tabs,
                 const OriginalTabs& defaults) {
    document.WriteInt("TabWidth", tabs.tabWidth, defaults.tabWidth, section);
    document.WriteInt("IndentWidth", tabs.indentWidth, defaults.indentWidth, section);
}

void WriteSchemeTabs(IniDocument& document, SyntaxLanguage language, const OriginalTabs& tabs,
                     const OriginalTabs& defaults) {
    const auto* section = SyntaxSettingsSection(language);
    WriteWidths(document, section, tabs, defaults);
    document.WriteBool("TabsAsSpaces", tabs.tabsAsSpaces, defaults.tabsAsSpaces, section);
    document.WriteBool("UseGlobalTabSettings", tabs.useGlobal, defaults.useGlobal, section);
}
} // namespace

namespace IndentationIO {
void Read(const IniDocument& document, IndentationPreferences& preferences) {
    auto& global = preferences.globalTabs;
    ReadWidths(document, "Settings", global);
    global.tabsAsSpaces = document.ReadBool("TabsAsSpaces", global.tabsAsSpaces);
    preferences.tabIndents = document.ReadBool("TabIndents", preferences.tabIndents);
    preferences.autoIndent = document.ReadBool("AutoIndent", preferences.autoIndent);
    preferences.detectIndentation = document.ReadBool("DetectIndentation", preferences.detectIndentation);
    preferences.backspaceUnindents =
        static_cast<uint8_t>(document.ReadInt("BackspaceUnindents", preferences.backspaceUnindents));
    for (size_t index = 0; index < preferences.schemeTabs.size(); ++index) {
        const auto language = static_cast<SyntaxLanguage>(index);
        if (SyntaxSettingsLanguage(language) != language) continue;
        const auto* section = SyntaxSettingsSection(language);
        auto& tabs = preferences.schemeTabs[index];
        ReadWidths(document, section, tabs);
        // Scheme fields use the original numeric parser. Global TabsAsSpaces uses the boolean parser.
        tabs.tabsAsSpaces = document.ReadInt("TabsAsSpaces", tabs.tabsAsSpaces, section) != 0;
        tabs.useGlobal = document.ReadInt("UseGlobalTabSettings", tabs.useGlobal, section) != 0;
    }
}

void Write(IniDocument& document, const IndentationPreferences& preferences, const IndentationPreferences& defaults) {
    document.WriteBool("TabsAsSpaces", preferences.globalTabs.tabsAsSpaces, defaults.globalTabs.tabsAsSpaces);
    document.WriteBool("TabIndents", preferences.tabIndents, defaults.tabIndents);
    document.WriteBool("AutoIndent", preferences.autoIndent, defaults.autoIndent);
    document.WriteBool("DetectIndentation", preferences.detectIndentation, defaults.detectIndentation);
    WriteWidths(document, "Settings", preferences.globalTabs, defaults.globalTabs);
    document.WriteInt("BackspaceUnindents", preferences.backspaceUnindents, defaults.backspaceUnindents);
    for (size_t index = 0; index < preferences.schemeTabs.size(); ++index) {
        const auto language = static_cast<SyntaxLanguage>(index);
        if (SyntaxSettingsLanguage(language) == language)
            WriteSchemeTabs(document, language, preferences.schemeTabs[index], defaults.schemeTabs[index]);
    }
}

void WriteScheme(IniDocument& document, const IndentationPreferences& preferences, SyntaxLanguage language) {
    const auto canonical = SyntaxSettingsLanguage(language);
    WriteSchemeTabs(document, canonical, preferences.TabsFor(language), OriginalTabs::FromScheme(SyntaxFor(canonical)));
}
} // namespace IndentationIO
