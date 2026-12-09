#pragma once
#include "syntax/syntax_catalog.h"
#include <array>
#include <utility>

struct OriginalTabs {
    int tabWidth = 4;
    int indentWidth = 4;
    bool tabsAsSpaces = false;
    bool useGlobal = true;
    bool operator==(const OriginalTabs&) const = default;
};

struct IndentationPreferences {
    OriginalTabs globalTabs;
    std::array<OriginalTabs, static_cast<size_t>(std::to_underlying(SyntaxLanguage::Count))> schemeTabs = [] {
        std::array<OriginalTabs, static_cast<size_t>(std::to_underlying(SyntaxLanguage::Count))> tabs{};
        for (const auto& scheme : SyntaxCatalog()) {
            const auto& original = scheme.original;
            tabs[static_cast<size_t>(std::to_underlying(scheme.language))] = {
                original.tabWidth, original.indentWidth,
                (original.lexerAttributes & SyntaxLexerAttribute::TabsAsSpaces) != 0,
                (original.lexerAttributes & SyntaxLexerAttribute::NoGlobalTabSettings) == 0};
        }
        return tabs;
    }();
    bool tabIndents = true;
    bool autoIndent = true;
    bool detectIndentation = true;
    int backspaceUnindents = 2;
    bool operator==(const IndentationPreferences&) const = default;
};
