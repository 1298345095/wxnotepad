#include "editor/font_settings.h"
#include "editor/editor_control.h"
#include "editor/editor_ids.h"
#include "syntax/syntax_scheme.h"
#include <wx/settings.h>
#include <algorithm>
#include <cmath>
#include <SciLexer.h>

namespace {
using enum Scintilla::Message;
constexpr auto DefaultStyle = static_cast<uintptr_t>(Scintilla::StylesCommon::Default);
unsigned SystemColour(wxSystemColour colour) {
    return StyleSystemColour(colour).GetRGB();
}
bool VerifyContrast(unsigned foreground, unsigned background) {
    // Pinned Helpers.cpp::VerifyContrast, including its asymmetric green weights.
    constexpr int ContrastThreshold = 400;
    const int r1 = foreground & 0xff;
    const int g1 = (foreground >> 8U) & 0xff;
    const int b1 = (foreground >> 16U) & 0xff;
    const int r2 = background & 0xff;
    const int g2 = (background >> 8U) & 0xff;
    const int b2 = (background >> 16U) & 0xff;
    return std::abs((3 * r1 + 5 * g1 + b1) - (3 * r2 + 6 * g2 + b2)) >= ContrastThreshold ||
           std::abs(r1 - r2) + std::abs(g1 - g2) + std::abs(b1 - b2) >= ContrastThreshold;
}
void Indicator(EditorControl& editor, uintptr_t id, const wxString& text, unsigned fallback, int alpha, int outline) {
    editor.Send(IndicSetStyle, id, std::to_underlying(Scintilla::IndicatorStyle::RoundBox));
    editor.Send(IndicSetFore, id, StyleColour(text, "fore", fallback));
    editor.Send(IndicSetAlpha, id, std::clamp(StyleInteger(text, "alpha", alpha), 0, 255));
    editor.Send(IndicSetOutlineAlpha, id, std::clamp(StyleInteger(text, "outline", outline), 0, 255));
}
void InstallTokens(EditorControl& editor, SyntaxLanguage language, int baseSize, int offset = 0, int lastStyle = -1) {
    for (const auto& definition : SyntaxStyleDefinitions(language)) {
        if (wxString::FromUTF8(definition.key) == "Default") continue;
        const auto value = editor.Fonts().TokenStyle(language, definition);
        for (size_t index = 0; index < definition.count; ++index)
            ApplyStyleText(editor, definition.ids[index] + offset, value, baseSize);
        if (lastStyle >= 0 && definition.count && definition.ids[0] == lastStyle) break;
    }
}
void ApplyHighContrast(EditorControl& editor) {
    if (!SystemHighContrast()) return;
    // Accessibility colors are a temporary rendering override. Keep every
    // stored style string and font, so leaving high contrast restores the
    // selected user's profile rather than persisting this adaptation.
    const auto text = SystemColour(wxSYS_COLOUR_WINDOWTEXT);
    const auto paper = SystemColour(wxSYS_COLOUR_WINDOW);
    const auto selectedText = SystemColour(wxSYS_COLOUR_HIGHLIGHTTEXT);
    const auto selectedPaper = SystemColour(wxSYS_COLOUR_HIGHLIGHT);
    // Opaque system selection colors belong below glyphs. An OverText
    // overlay would obscure the selected text instead of preserving contrast.
    editor.Send(SetSelectionLayer, std::to_underlying(Scintilla::Layer::Base));
    for (int style = 0; style <= std::to_underlying(Scintilla::StylesCommon::Max); ++style) {
        editor.Send(StyleSetFore, style, text);
        editor.Send(StyleSetBack, style, paper);
    }
    for (const auto element : {Scintilla::Element::SelectionText, Scintilla::Element::SelectionAdditionalText,
                               Scintilla::Element::SelectionSecondaryText, Scintilla::Element::SelectionInactiveText})
        editor.Send(SetElementColour, std::to_underlying(element), 0xff000000U | selectedText);
    for (const auto element : {Scintilla::Element::SelectionBack, Scintilla::Element::SelectionAdditionalBack,
                               Scintilla::Element::SelectionSecondaryBack, Scintilla::Element::SelectionInactiveBack,
                               Scintilla::Element::ListSelectedBack})
        editor.Send(SetElementColour, std::to_underlying(element), 0xff000000U | selectedPaper);
    for (const auto element :
         {Scintilla::Element::Caret, Scintilla::Element::CaretAdditional, Scintilla::Element::List})
        editor.Send(SetElementColour, std::to_underlying(element), 0xff000000U | text);
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::ListBack), 0xff000000U | paper);
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::CaretLineBack), 0);
    editor.Send(SetFoldMarginColour, 1, paper);
    editor.Send(SetFoldMarginHiColour, 1, paper);
    for (auto marker = std::to_underlying(Scintilla::MarkerOutline::FolderEnd);
         marker <= std::to_underlying(Scintilla::MarkerOutline::FolderOpen); ++marker) {
        editor.Send(MarkerSetForeTranslucent, marker, 0xff000000U | paper);
        editor.Send(MarkerSetBackTranslucent, marker, 0xff000000U | text);
        editor.Send(MarkerSetBackSelectedTranslucent, marker, 0xff000000U | selectedPaper);
    }
    editor.Send(CallTipSetFore, text);
    editor.Send(CallTipSetBack, paper);
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::WhiteSpace), 0xff000000U | text);
    editor.Send(ResetElementColour, std::to_underlying(Scintilla::Element::WhiteSpaceBack));
}
void ApplyWhitespace(EditorControl& editor, const wxString& whitespace, unsigned foreground) {
    for (const auto& [element, key] :
         {std::pair{Scintilla::Element::WhiteSpace, "fore"}, std::pair{Scintilla::Element::WhiteSpaceBack, "back"}}) {
        const auto alpha = element == Scintilla::Element::WhiteSpace
                               ? std::clamp(StyleInteger(whitespace, "alpha", 255), 0, 255)
                               : 255;
        if (StyleProperty(whitespace, key).empty())
            editor.Send(ResetElementColour, std::to_underlying(element));
        else
            editor.Send(SetElementColour, std::to_underlying(element),
                        StyleColour(whitespace, key, foreground) | (static_cast<unsigned>(alpha) << 24U));
    }
}
void ApplyChangeHistory(EditorControl& editor) {
    const auto history = editor.Fonts().GlobalStyle("Change History Marker");
    for (const auto id :
         {Scintilla::MarkerOutline::HistoryRevertedToOrigin, Scintilla::MarkerOutline::HistorySaved,
          Scintilla::MarkerOutline::HistoryModified, Scintilla::MarkerOutline::HistoryRevertedToModified}) {
        const auto colour = StyleColour(history, id <= Scintilla::MarkerOutline::HistorySaved ? "fore" : "back",
                                        id <= Scintilla::MarkerOutline::HistorySaved ? 0x00008000 : 0x00ff8000);
        editor.Send(MarkerSetForeTranslucent, std::to_underlying(id), 0xff000000U | colour);
        editor.Send(MarkerSetBackTranslucent, std::to_underlying(id),
                    0xff000000U | (id == Scintilla::MarkerOutline::HistoryRevertedToOrigin ||
                                           id == Scintilla::MarkerOutline::HistoryRevertedToModified
                                       ? static_cast<unsigned>(editor.Send(
                                             StyleGetBack, std::to_underlying(Scintilla::StylesCommon::LineNumber)))
                                       : colour));
    }
}
} // namespace

wxString FontSettings::GlobalStyle(const wxString& key) const {
    if (key == "Default Code Style") return codeStyle;
    if (key == "Default Text Style") return textStyle;
    if (auto found = globalStyles.find(key); found != globalStyles.end()) return found->second;
    for (const auto& definition : GlobalStyleDefinitions())
        if (key == definition.key) return wxString::FromUTF8(definition.defaultValue);
    return {};
}
wxString FontSettings::TokenStyle(SyntaxLanguage language, const StyleDefinition& definition) const {
    if (wxString::FromUTF8(definition.key) == "Default") return Scheme(language).defaultStyle;
    const auto& styles = Scheme(language).tokenStyles;
    if (auto found = styles.find(wxString::FromUTF8(definition.key)); found != styles.end()) return found->second;
    return wxString::FromUTF8(definition.defaultValue);
}

void ApplyLongLineColour(EditorControl& editor) {
    // Original default fore:#FFC000 in Scintilla's BGR representation.
    constexpr unsigned DefaultLongLineForeground = 0x00c0ff;
    const auto background = StyleSystemColour(wxSYS_COLOUR_3DLIGHT);
    const bool line = editor.Send(GetEdgeMode) == std::to_underlying(Scintilla::EdgeVisualStyle::Line);
    const auto colour = StyleColour(editor.Fonts().GlobalStyle("Long Line Marker"), line ? "fore" : "back",
                                    line ? DefaultLongLineForeground : background.GetRGB());
    editor.Send(SetEdgeColour, colour);
}

void ApplyStyleProfile(EditorControl& editor, SyntaxLanguage language) {
    const auto& profile = editor.Fonts();
    const auto global = [&](const char* key) { return profile.GlobalStyle(key); };
    const auto baseFont = DefaultStyleFont(profile, profile.Scheme(language).useCode);
    const int baseSize =
        static_cast<int>(std::lround(baseFont.GetFractionalPointSize() * Scintilla::FontSizeMultiplier));
    const auto foreground = static_cast<unsigned>(editor.Send(StyleGetFore, DefaultStyle));
    const auto background = static_cast<unsigned>(editor.Send(StyleGetBack, DefaultStyle));
    for (const auto& definition : GlobalStyleDefinitions()) {
        if (wxString::FromUTF8(definition.key).StartsWith("Default ")) continue;
        const auto value = global(definition.key);
        for (size_t index = 0; index < definition.count; ++index)
            ApplyStyleText(editor, definition.ids[index], value, baseSize);
    }
    Indicator(editor, EditorIndicator::BraceMatch, global("Matching Brace"), 0x000aea02, 50, 200);
    Indicator(editor, EditorIndicator::BraceError, global("Matching Brace Error"), 0x000000ff, 50, 200);
    Indicator(editor, EditorIndicator::Occurrence, global("Mark Occurrences"), SystemColour(wxSYS_COLOUR_HIGHLIGHT), 25,
              150);
    editor.Send(BraceHighlightIndicator, 1, EditorIndicator::BraceMatch);
    editor.Send(BraceBadLightIndicator, 1, EditorIndicator::BraceError);
    const auto selection = global("Selected Text");
    const auto selectionBack = StyleColour(selection, "back", SystemColour(wxSYS_COLOUR_HIGHLIGHT));
    const auto selectionAlpha = std::clamp(StyleInteger(selection, "alpha", 95), 0, 255);
    editor.Send(SetSelectionLayer, std::to_underlying(Scintilla::Layer::OverText));
    for (const auto element : {Scintilla::Element::SelectionText, Scintilla::Element::SelectionAdditionalText,
                               Scintilla::Element::SelectionSecondaryText, Scintilla::Element::SelectionInactiveText})
        editor.Send(ResetElementColour, std::to_underlying(element));
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionBack),
                selectionBack | (static_cast<unsigned>(selectionAlpha) << 24U));
    const auto additionalBack = StyleColour(selection, "fore", selectionBack);
    const auto additionalAlpha = std::clamp(StyleInteger(selection, "outline", selectionAlpha), 0, 255);
    for (const auto element : {Scintilla::Element::SelectionAdditionalBack, Scintilla::Element::SelectionSecondaryBack,
                               Scintilla::Element::SelectionInactiveBack})
        editor.Send(SetElementColour, std::to_underlying(element),
                    additionalBack | (static_cast<unsigned>(additionalAlpha) << 24U));
    editor.Send(SetSelEOLFilled, StyleAttribute(selection, "eolfilled"));
    editor.Send(SetEOLSelectedWidth, StyleInteger(selection, "size", 100));
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::List), 0xff000000U | foreground);
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::ListBack), 0xff000000U | background);
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::ListSelectedBack),
                0xff000000U | selectionBack);
    const auto caret = global("Caret");
    auto caretColour = StyleColour(caret, "fore", SystemColour(wxSYS_COLOUR_WINDOWTEXT));
    if (!VerifyContrast(caretColour, background)) caretColour = foreground;
    caretColour |= 0xff000000U;
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::Caret), caretColour);
    // The original inherits the primary caret when back is absent. An explicit
    // low-contrast additional colour keeps its parsed RGB without opaque alpha.
    caretColour = StyleColour(caret, "back", caretColour);
    if (VerifyContrast(caretColour, background)) caretColour |= 0xff000000U;
    editor.Send(SetElementColour, std::to_underlying(Scintilla::Element::CaretAdditional), caretColour);
    ApplyWhitespace(editor, global("Whitespace"), foreground);
    const auto ime = StyleColour(global("IME Indicator"), "fore", 0x00108010);
    for (int id = std::to_underlying(Scintilla::IndicatorNumbers::Ime);
         id <= std::to_underlying(Scintilla::IndicatorNumbers::ImeMax); ++id)
        editor.Send(IndicSetFore, id, ime);
    const auto folding = global("Code Folding");
    editor.Send(SetFoldMarginColour, 1, StyleColour(folding, "back", background));
    editor.Send(SetFoldMarginHiColour, 1, StyleColour(folding, "back", background));
    const auto marker = global("Folding Marker");
    const auto markerLine = StyleColour(marker, "fore", 0x00ff8080);
    const auto markerFill = StyleColour(marker, "back", 0x00e6d8ad);
    for (auto id = std::to_underlying(Scintilla::MarkerOutline::FolderEnd);
         id <= std::to_underlying(Scintilla::MarkerOutline::FolderOpen); ++id) {
        editor.Send(MarkerSetForeTranslucent, id, 0xff000000U | background);
        editor.Send(MarkerSetBackTranslucent, id, 0xff000000U | markerLine);
        editor.Send(MarkerSetBackSelectedTranslucent, id, 0xff000000U | StyleColour(folding, "fore", 0x000000ff));
    }
    for (const auto id : {Scintilla::MarkerOutline::Folder, Scintilla::MarkerOutline::FolderEnd})
        editor.Send(MarkerSetForeTranslucent, std::to_underlying(id), 0xff000000U | markerFill);
    editor.Send(CallTipSetBack, editor.Send(StyleGetBack, std::to_underlying(Scintilla::StylesCommon::CallTip)));
    editor.Send(CallTipSetFore, editor.Send(StyleGetFore, std::to_underlying(Scintilla::StylesCommon::CallTip)));
    InstallTokens(editor, language, baseSize);
    const auto lexer = SyntaxFor(language).lexer;
    if (lexer == SCLEX_MARKDOWN) {
        for (const auto id : {SCE_MARKDOWN_PLAIN_LINK, SCE_MARKDOWN_PAREN_LINK, SCE_MARKDOWN_ANGLE_LINK})
            ApplyStyleText(editor, id, global("Link"), baseSize);
        InstallTokens(editor, SyntaxLanguage::Html, baseSize, 0, SCE_H_QUESTION);
    }
    if (lexer == SCLEX_HTML || lexer == SCLEX_PHPSCRIPT) {
        InstallTokens(editor, SyntaxLanguage::JavaScript, baseSize, SCE_STYLE_OFFSET_JS);
        InstallTokens(editor, SyntaxLanguage::Css, baseSize, SCE_STYLE_OFFSET_CSS);
        // Pinned Styles.cpp copies the shared HTML prefix into the dedicated PHP lexer.
        if (lexer == SCLEX_PHPSCRIPT) InstallTokens(editor, SyntaxLanguage::Html, baseSize, 0, SCE_H_QUESTION);
    }
    if (lexer == SCLEX_REBOL) {
        // Pinned Styles.cpp copies the complete global link style to URL/email tokens.
        editor.Send(CopyStyles, std::to_underlying(Scintilla::StylesCommon::Link),
                    SCE_REBOL_URL | (SCE_REBOL_EMAIL << 8));
    }
    ApplyChangeHistory(editor);
    editor.SetBookmarkMarginVisible(editor.BookmarkMarginVisible());
    editor.ApplyStylePixelSettings(language);
    ApplyLongLineColour(editor);
    ApplyHighContrast(editor);
}
