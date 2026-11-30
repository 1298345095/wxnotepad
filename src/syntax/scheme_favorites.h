#pragma once

#include "syntax/syntax_catalog.h"
#include <optional>
#include <vector>

// The original persisted favorite list uses stable scheme identities, including
// unavailable schemes, rather than catalog enum ordinals.
namespace SyntaxSchemeLimits {
inline constexpr size_t FavoriteCount = 31;
inline constexpr size_t FavoriteConfigCharacters = 127;
} // namespace SyntaxSchemeLimits

std::vector<int> OriginalFavoriteSchemeIds(const wxString& configuration);
std::vector<SyntaxLanguage> FavoriteSyntaxSchemes(const wxString& configuration);
// Preserve untouched text and unavailable slots; reject edits beyond the original limits.
std::optional<wxString> FavoriteSyntaxConfiguration(const wxString& original,
                                                    const std::vector<SyntaxLanguage>& favorites);
