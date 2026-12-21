#include "settings/indentation_io.h"
#include "settings/ini_preference_writer.h"
#include "settings/original_settings_constants.h"
#include <algorithm>

namespace {
void ReadTabs(const IniDocument& document, const wxString& section, OriginalTabs& tabs, bool scheme) {
    tabs.tabWidth =
        std::clamp(document.ReadInt("TabWidth", tabs.tabWidth, section), 1, OriginalSettingLimits::MaxTabWidth);
    tabs.indentWidth =
        std::clamp(document.ReadInt("IndentWidth", tabs.indentWidth, section), 0, OriginalSettingLimits::MaxTabWidth);
    // The original scheme fields use the numeric parser and the global flag uses the boolean parser.
    if (scheme) {
        tabs.tabsAsSpaces = document.ReadInt("TabsAsSpaces", tabs.tabsAsSpaces, section) != 0;
        tabs.useGlobal = document.ReadInt("UseGlobalTabSettings", tabs.useGlobal, section) != 0;
    } else {
        tabs.tabsAsSpaces = document.ReadBool("TabsAsSpaces", tabs.tabsAsSpaces, section);
    }
}

void WriteTabs(const IniPreferenceWriter<OriginalTabs>& write, const wxString& section, bool scheme) {
    write("TabWidth", &OriginalTabs::tabWidth, section);
    write("IndentWidth", &OriginalTabs::indentWidth, section);
    write("TabsAsSpaces", &OriginalTabs::tabsAsSpaces, section);
    if (scheme) write("UseGlobalTabSettings", &OriginalTabs::useGlobal, section);
}
} // namespace

namespace IndentationIO {
void Read(const IniDocument& document, IndentationPreferences& preferences) {
    ReadTabs(document, "Settings", preferences.globalTabs, false);
    preferences.tabIndents = document.ReadBool("TabIndents", preferences.tabIndents);
    preferences.autoIndent = document.ReadBool("AutoIndent", preferences.autoIndent);
    preferences.detectIndentation = document.ReadBool("DetectIndentation", preferences.detectIndentation);
    preferences.backspaceUnindents =
        static_cast<uint8_t>(document.ReadInt("BackspaceUnindents", preferences.backspaceUnindents));
    for (size_t index = 0; index < preferences.schemeTabs.size(); ++index) {
        const auto language = static_cast<SyntaxLanguage>(index);
        if (HasOwnSyntaxSettingsSection(language))
            ReadTabs(document, SyntaxSettingsSection(language), preferences.schemeTabs[index], true);
    }
}

void Write(IniDocument& document, const IndentationPreferences& preferences, const IndentationPreferences& defaults,
           const IndentationPreferences* previous) {
    auto stored = defaults;
    if (previous) {
        document.IndexValues();
        Read(document, stored);
    }
    const IniPreferenceWriter write{document, preferences, defaults, previous, stored};
    write("TabIndents", &IndentationPreferences::tabIndents);
    write("AutoIndent", &IndentationPreferences::autoIndent);
    write("DetectIndentation", &IndentationPreferences::detectIndentation);
    int backspace = preferences.backspaceUnindents;
    if (previous) backspace = MergePreferenceFlags(backspace, previous->backspaceUnindents, stored.backspaceUnindents);
    document.WriteInt("BackspaceUnindents", backspace, defaults.backspaceUnindents);
    WriteTabs({document, preferences.globalTabs, defaults.globalTabs, previous ? &previous->globalTabs : nullptr,
               stored.globalTabs},
              "Settings", false);
    for (size_t index = 0; index < preferences.schemeTabs.size(); ++index) {
        const auto language = static_cast<SyntaxLanguage>(index);
        if (HasOwnSyntaxSettingsSection(language))
            WriteTabs({document, preferences.schemeTabs[index], defaults.schemeTabs[index],
                       previous ? &previous->schemeTabs[index] : nullptr, stored.schemeTabs[index]},
                      SyntaxSettingsSection(language), true);
    }
}

void WriteScheme(IniDocument& document, const IndentationPreferences& preferences, SyntaxLanguage language,
                 const IndentationPreferences* previous) {
    const auto canonical = SyntaxSettingsLanguage(language);
    const auto* section = SyntaxSettingsSection(canonical);
    const auto defaults = OriginalTabs::FromScheme(SyntaxFor(canonical));
    auto stored = defaults;
    if (previous) ReadTabs(document, section, stored, true);
    WriteTabs(
        {document, preferences.TabsFor(language), defaults, previous ? &previous->TabsFor(language) : nullptr, stored},
        section, true);
}
} // namespace IndentationIO
