#pragma once
#include "syntax/syntax_catalog.h"
#include <vector>

struct SchemeGroup {
    wxString initial;
    std::vector<SyntaxLanguage> languages;
};

std::vector<SchemeGroup> AlphabeticalSchemeGroups();
