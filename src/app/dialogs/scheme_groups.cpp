#include "app/dialogs/scheme_groups.h"
#include <algorithm>

std::vector<SchemeGroup> AlphabeticalSchemeGroups() {
    std::vector<SyntaxLanguage> languages;
    for (const auto& definition : SyntaxCatalog()) {
        if (definition.language != SyntaxLanguage::PlainText && definition.language != SyntaxLanguage::SecondText &&
            SyntaxSettingsLanguage(definition.language) == definition.language)
            languages.push_back(definition.language);
    }
    std::ranges::sort(languages, [](SyntaxLanguage first, SyntaxLanguage second) {
        return wxString(SyntaxSettingsSection(first)).CmpNoCase(SyntaxSettingsSection(second)) < 0;
    });
    std::vector<SchemeGroup> groups;
    for (const auto language : languages) {
        const auto initial = wxString(SyntaxSettingsSection(language)).Left(1).Upper();
        if (groups.empty() || groups.back().initial != initial) groups.push_back({initial, {}});
        groups.back().languages.push_back(language);
    }
    return groups;
}
