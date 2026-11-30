#include "syntax/scheme_favorites.h"
#include <algorithm>
#include <cstdlib>
#include <limits>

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

std::optional<wxString> FavoriteSyntaxConfiguration(const wxString& original,
                                                    const std::vector<SyntaxLanguage>& favorites) {
    if (FavoriteSyntaxSchemes(original) == favorites) return original;
    // Replace supported slots in their new order; unavailable original IDs stay
    // in the compatibility value rather than being mistaken for enum ordinals.
    std::vector<int> identities;
    size_t next = 0;
    for (const int identity : OriginalFavoriteSchemeIds(original)) {
        const auto language = SyntaxFromOriginalSchemeId(identity);
        if (identity > 0 && language && language != SyntaxLanguage::SecondText) {
            if (next < favorites.size()) identities.push_back(SyntaxFor(favorites[next++]).original.schemeId);
        } else {
            identities.push_back(identity);
        }
    }
    while (next < favorites.size())
        identities.push_back(SyntaxFor(favorites[next++]).original.schemeId);
    if (identities.size() > SyntaxSchemeLimits::FavoriteCount) return std::nullopt;
    wxString configuration;
    for (size_t index = 0; index < identities.size(); ++index) {
        const auto value = wxString::Format("%d", identities[index]);
        if (!configuration.empty()) configuration += ' ';
        configuration += value;
    }
    return configuration.length() <= SyntaxSchemeLimits::FavoriteConfigCharacters ? std::optional(configuration)
                                                                                  : std::nullopt;
}
