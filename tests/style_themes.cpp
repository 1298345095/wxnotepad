#include "syntax_menu_helpers.h"
#include "native_key_helpers.h"
#include "native_paint_helpers.h"
#include "settings/settings_store.h"
#include "syntax/syntax_scheme.h"
#include "editor/display_units.h"
#include "editor/editor_ids.h"
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/dcmemory.h>
#include <SciLexer.h>
#include <cmath>
#include <string>

namespace {
using Scintilla::Message;
constexpr auto DefaultStyle = static_cast<uintptr_t>(Scintilla::StylesCommon::Default);
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
void Pixels(EditorFrame* frame, const char* name, unsigned background) {
    auto* editor = frame->Editor();
    NativePaint::Complete(editor);
    const auto size = editor->GetClientSize();
    const auto pixel = NativePaint::Read(editor, wxRect(size.x - 20, std::min(100, size.y - 20), 1, 1)).front();
    Require(pixel.GetRGB() == background, "actual native editor background matches the selected original profile");
    wxString directory;
    if (!wxGetEnv("WXNOTEPAD_THEME_EVIDENCE", &directory)) return;
    const wxRect area(0, 0, std::min(size.x, 500), std::min(size.y, 160));
#ifdef __WXMSW__
    // A remote display can make GetPixel a round trip per pixel. Copy the
    // actual client surface once for optional evidence, keeping the same guard.
    wxBitmap bitmap(area.width, area.height, 32);
    wxMemoryDC memory(bitmap);
    wxClientDC client(editor);
    Require(memory.Blit(0, 0, area.width, area.height, &client, area.x, area.y),
            "copy the actual native editor raster");
    memory.SelectObject(wxNullBitmap);
    const auto image = bitmap.ConvertToImage();
#else
    const auto pixels = NativePaint::Read(editor, area);
    wxImage image(area.width, area.height);
    for (size_t index = 0; index < pixels.size(); ++index) {
        image.GetData()[index * 3] = pixels[index].Red();
        image.GetData()[index * 3 + 1] = pixels[index].Green();
        image.GetData()[index * 3 + 2] = pixels[index].Blue();
    }
#endif
    Require(image.SaveFile(wxFileName(directory, wxString::FromUTF8(name) + ".png").GetFullPath(), wxBITMAP_TYPE_PNG),
            "retain selected profile's actual native raster");
}
class ThemesApp final : public wxApp {
public:
    bool OnInit() override {
        SetAppearance(Appearance::System);
        wxInitAllImageHandlers();
        directory_ = wxFileName::CreateTempFileName("wxnotepad-style-themes");
        wxRemoveFile(directory_);
        wxFileName::Mkdir(directory_);
        path_ = wxFileName(directory_, "wxnotepad.ini").GetFullPath();
        if (argc > 1 && wxString(argv[1]) == "profiles") {
            SetExitOnFrameDelete(false);
            CallAfter([this] {
                try {
                    ProfileSettings();
                    result_ = 0;
                } catch (const std::exception& error) {
                    std::println(stderr, "style theme settings: {}", error.what());
                }
                ExitMainLoop();
            });
            return true;
        }
        const bool associations = argc > 1 && wxString(argv[1]) == "associations";
        const bool caret = argc > 1 && wxString(argv[1]) == "caret";
        const bool whitespace = argc > 1 && wxString(argv[1]) == "whitespace";
        if (associations) {
            wxFFile ini(path_, "w");
            Require(ini.Write("[Settings]\nSaveSettings=0\n[File Extensions]\nPython Script=cpp\n"),
                    "write original extension ambiguity fixture");
        }
        settings_ = std::make_unique<SettingsStore>(path_);
        auto* frame = new EditorFrame(settings_.get());
        frame->SetWindowStyleFlag(frame->GetWindowStyleFlag() | wxSTAY_ON_TOP);
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame, associations, caret, whitespace](bool ready) {
            CheckPresentedTheme(frame, associations, caret, whitespace, ready);
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
    int OnExit() override {
        settings_.reset();
        wxFileName::Rmdir(directory_, wxPATH_RMDIR_RECURSIVE);
        return wxApp::OnExit();
    }

private:
    void CheckPresentedTheme(EditorFrame* frame, bool associations, bool caret, bool whitespace, bool ready) {
        try {
            Require(ready, "theme window is presented");
            if (associations) {
                Associations(frame);
                result_ = 0;
                frame->Close();
                return;
            }
            if (caret) {
                Caret(frame);
                result_ = 0;
                frame->Close();
                return;
            }
            if (whitespace) {
                Whitespace(frame);
                result_ = 0;
                frame->Close();
                return;
            }
            auto* bar = frame->GetMenuBar();
            const int dark = bar->FindMenuItem("Settings", "Dark");
            const int light = bar->FindMenuItem("Settings", "Light");
            Require(dark != wxNOT_FOUND && light != wxNOT_FOUND,
                    "Settings Appearance Color Mode Light/Dark commands exist");
            auto* editor = frame->Editor();
            TestEditor::ResetStream(editor, "alpha beta\r\n", 8, 2);
            editor->Send(Message::ReplaceSel, 0, reinterpret_cast<intptr_t>("edited"));
            editor->Send(Message::Undo);
            editor->Send(Message::SetSel, 8, 2);
            const auto bytes = TestEditor::Text(editor);
            const auto encoding = frame->DocumentEncoding();
#ifdef __WXMSW__
            wxString gdi;
            if (wxGetEnv("WXNOTEPAD_THEME_GDI", &gdi))
                NativeSearch::Command(frame, bar->FindMenuItem("Settings", "Legacy GDI"));
#endif
            NativeSearch::Command(frame, dark);
            std::println(
                "Dark: fore={:x} back={:x} checked={} theme={} code={} text={}",
                editor->Send(Message::StyleGetFore, DefaultStyle), editor->Send(Message::StyleGetBack, DefaultStyle),
                bar->IsChecked(dark), std::to_underlying(settings_->values.fonts.theme),
                settings_->values.fonts.codeStyle.ToStdString(), settings_->values.fonts.textStyle.ToStdString());
            // Independent pinned doc/Notepad4 DarkTheme.ini global records.
            Require(editor->Send(Message::StyleGetBack, DefaultStyle) == 0x1e1e1e &&
                        editor->Send(Message::StyleGetFore, DefaultStyle) == 0xd4d4d4 && bar->IsChecked(dark),
                    "Dark applies the original global palette and checked identity");
            Pixels(frame, "dark", 0x1e1e1e);
            NativeSearch::Command(frame, dark);
            Require(editor->Send(Message::StyleGetBack, DefaultStyle) == 0x1e1e1e &&
                        !wxFileExists(settings_->DarkProfilePath()),
                    "selecting Dark again leaves the active style and missing user profile unchanged");
            NativeSearch::Command(frame, light);
#ifdef __WXMSW__
            const auto defaultBackground = ::GetSysColor(COLOR_WINDOW);
#else
            constexpr unsigned defaultBackground = 0xffffff;
#endif
            std::println("Default: fore={:x} back={:x} nativeFore={:x} nativeBack={:x}",
                         editor->Send(Message::StyleGetFore, DefaultStyle),
                         editor->Send(Message::StyleGetBack, DefaultStyle),
                         wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT).GetRGB(),
                         wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW).GetRGB());
            Require(editor->Send(Message::StyleGetBack, DefaultStyle) == defaultBackground && bar->IsChecked(light),
                    "Default restores its profile independently of system theme");
            Pixels(frame, "default", defaultBackground);
            Require(TestEditor::Text(editor) == bytes && frame->DocumentEncoding() == encoding &&
                        editor->Send(Message::GetAnchor) == 8 && editor->Send(Message::GetCurrentPos) == 2 &&
                        !editor->Send(Message::GetModify) && !editor->Send(Message::CanUndo) &&
                        editor->Send(Message::CanRedo),
                    "switching preserves document bytes, encoding, selection, save point and Redo");
            TestSyntax::SelectScheme(frame, "C/C++", NativeSearch::Command);
            TestEditor::ResetStream(editor, "int main() {\r\n  // comment\r\n  return 0;\r\n}\r\n");
            editor->Send(Message::Colourise, 0, -1);
            editor->Send(Message::FoldLine, 0, std::to_underlying(Scintilla::FoldAction::Contract));
            Require(!editor->Send(Message::GetFoldExpanded, 0), "prepare a real collapsed C/C++ block");
            const auto foldedBytes = TestEditor::Text(editor);
            NativeSearch::Command(frame, dark);
            Require(editor->Send(Message::StyleGetFore, SCE_C_COMMENT) == 0x608060 &&
                        editor->Send(Message::StyleGetFore, SCE_C_COMMENTLINE) == 0x608060 &&
                        editor->Send(Message::StyleGetBack, SCE_C_COMMENTLINE) == 0x1e1e1e,
                    "original grouped comment styles inherit the Dark document background");
            Require(!editor->Send(Message::GetFoldExpanded, 0) && TestEditor::Text(editor) == foldedBytes,
                    "style-only theme reapplication preserves the collapsed block and its document bytes");
            const bool hadBookmarkMargin = editor->BookmarkMarginVisible();
            editor->SetBookmarkMarginVisible(true);
            editor->SetFontSettings(QuotedProfile());
            ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
            const auto bookmarkWidth = editor->Send(Message::GetMarginWidthN, EditorMargin::Bookmark);
            Require(bookmarkWidth == editor->Send(Message::TextHeight, 0) - 2,
                    "bookmark margin uses the final font height immediately after applying the profile");
            editor->SetBookmarkMarginVisible(hadBookmarkMargin);
            Require(editor->Send(Message::StyleGetFore, SCE_C_COMMENTLINE) == 0x563412 &&
                        editor->Send(Message::StyleGetFore, SCE_C_STRING) ==
                            editor->Send(Message::StyleGetFore, DefaultStyle) &&
                        editor->Send(Message::StyleGetSizeFractional, DefaultStyle) == 1200,
                    "original quoted style text renders its numeric prefixes and quoted empty inherits the base");
            editor->SetFontSettings(settings_->values.fonts);
            ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
            TestSyntax::SelectScheme(frame, "Python", NativeSearch::Command);
            Require(editor->Send(Message::StyleGetBack, SCE_PY_COMMENTLINE) == 0x1e1e1e &&
                        editor->Send(Message::StyleGetFore, SCE_PY_COMMENTLINE) == 0x608060,
                    "subsequent scheme changes retain Dark while using that scheme's original token defaults");
            auto customized = editor->Fonts();
            customized.codeStyle = "font:$(Code); fore:#123456; back:#456789";
            customized.Scheme(SyntaxLanguage::Python).useCode = true;
            editor->SetFontSettings(customized);
            ApplySyntaxStyles(*editor, SyntaxLanguage::Python);
            Require(editor->Send(Message::StyleGetFore, DefaultStyle) == 0x563412 &&
                        editor->Send(Message::StyleGetBack, DefaultStyle) == 0x896745 &&
                        editor->Send(Message::StyleGetBack, SCE_PY_COMMENTLINE) == 0x896745,
                    "explicit custom colours override native fallbacks and remain inherited by token styles");
            Pixels(frame, "custom", 0x896745);
            ApplyStyleText(*editor, SCE_PY_COMMENTLINE, "size:-0.125", 1800);
            const auto rounded = editor->Send(Message::StyleGetSizeFractional, SCE_PY_COMMENTLINE);
            ApplyStyleText(*editor, SCE_PY_COMMENTLINE, "size:+-2", 1800);
            const auto malformed = editor->Send(Message::StyleGetSizeFractional, SCE_PY_COMMENTLINE);
            ApplyStyleText(*editor, SCE_PY_COMMENTLINE, "size:50000", 1800);
            const auto oversized = editor->Send(Message::StyleGetSizeFractional, SCE_PY_COMMENTLINE);
            ApplyStyleText(*editor, SCE_PY_COMMENTLINE, "size:-0.125", 1800);
            ApplyStyleText(*editor, SCE_PY_COMMENTLINE, "size:+42940", 1800);
            const auto excessiveOffset = editor->Send(Message::StyleGetSizeFractional, SCE_PY_COMMENTLINE);
            // Restore a normal size before any paint, including on failure.
            ApplyStyleText(*editor, SCE_PY_COMMENTLINE, "size:-0.125", 1800);
            customized.codeStyle = "font:$(Code); size:+2";
            const auto chooser = StyleFont(customized, customized.codeStyle, true, true).GetFractionalPointSize();
            const auto rendered = DefaultStyleFont(customized, true).GetFractionalPointSize();
            Require(rounded == 1787, "round a negative half hundredth away from zero before adding the base");
            Require(malformed == rounded, "a second sign invalidates the size and preserves the inherited value");
            Require(StyleColour("fore:#80123456", "fore") == 0xffffff && StyleColour("back:#-80000001", "back") == 0,
                    "out-of-range hexadecimal colours saturate like the original signed 32-bit parser");
            Require(oversized == rounded && excessiveOffset == rounded,
                    "ignore absolute and relative sizes that overflow at maximum zoom");
            Require(chooser == rendered, "a global relative size is applied once in both preview and chooser");
            PhpEmbeddedStyles(frame);
            TextArtAndRebolStyles(frame);
            result_ = 0;
        } catch (const std::exception& error) {
            std::println(stderr, "style themes: {}", error.what());
        }
        frame->SetWindowStyleFlag(frame->GetWindowStyleFlag() & ~wxSTAY_ON_TOP);
        frame->Close();
    }
    void PhpEmbeddedStyles(EditorFrame* frame) {
        auto* editor = frame->Editor();
        auto* bar = frame->GetMenuBar();
        TestSyntax::SelectScheme(frame, "PHP Script", NativeSearch::Command);
        const std::string source = "<div class='page'><?php function demo() {} ?>"
                                   "<style>body { color: red; }</style><script>const value = 1;</script></div>";
        TestEditor::ResetStream(editor, source.c_str(), 9, 2);
        const auto history = editor->Send(Message::GetUndoActions);
        // Independent pinned stlHTML/stlJS/stlCSS/stlPHP and DarkTheme.ini values,
        // in the native control's BGR representation. PHP copies HTML only through PHP Tag.
        struct Expected {
            const char* token;
            int style;
            unsigned light;
            unsigned dark;
        };
        constexpr Expected expected[] = {
            {"div", SCE_H_TAG, 0x008064, 0x008064},
            {"<?php", SCE_H_QUESTION, 0x8b008b, 0x8b008b},
            {"function", SCE_PHP_WORD, 0x0080ff, 0x0080ff},
            {"const", SCE_STYLE_OFFSET_JS + SCE_JS_WORD, 0xff0000, 0x50b000},
            {"color", SCE_STYLE_OFFSET_CSS + SCE_CSS_PROPERTY, 0x0040ff, 0x0040ff},
            {"{ color", SCE_STYLE_OFFSET_CSS + SCE_CSS_OPERATOR, 0xb000b0, 0xa449a3},
        };
        for (const bool dark : {false, true}) {
            NativeSearch::Command(frame, bar->FindMenuItem("Settings", dark ? "Dark" : "Light"));
            editor->Send(Message::Colourise, 0, -1);
            for (const auto& token : expected) {
                const auto position = source.find(token.token);
                Require(position != std::string::npos &&
                            editor->Send(Message::GetStyleIndexAt, position) == token.style,
                        "mixed PHP retains the original HTML, PHP, embedded JavaScript and CSS lexer styles");
                Require(editor->Send(Message::StyleGetFore, token.style) == (dark ? token.dark : token.light),
                        "PHP applies each embedded language's original Default/Dark token palette");
                Require(editor->Send(Message::StyleGetBack, token.style) ==
                            editor->Send(Message::StyleGetBack, DefaultStyle),
                        "PHP embedded token backgrounds inherit the active document palette");
            }
            Require(editor->Send(Message::StyleGetBack, SCE_H_CDATA) == (dark ? 0x303030 : 0xc5c5c5),
                    "PHP copies the original HTML style prefix including themed CDATA background");
            Require(TestEditor::Text(editor) == source && editor->Send(Message::GetAnchor) == 9 &&
                        editor->Send(Message::GetCurrentPos) == 2 && editor->Send(Message::GetUndoActions) == history,
                    "PHP theme changes preserve bytes, reversed selection and undo history");
        }
        auto customized = editor->Fonts();
        customized.Scheme(SyntaxLanguage::Html).tokenStyles["HTML Tag"] = "fore:#123456";
        customized.Scheme(SyntaxLanguage::JavaScript).tokenStyles["Keyword"] = "fore:#234567";
        customized.Scheme(SyntaxLanguage::Css).tokenStyles["Property"] = "fore:#345678";
        editor->SetFontSettings(customized);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Php);
        Require(editor->Send(Message::StyleGetFore, SCE_H_TAG) == 0x563412 &&
                    editor->Send(Message::StyleGetFore, SCE_STYLE_OFFSET_JS + SCE_JS_WORD) == 0x674523 &&
                    editor->Send(Message::StyleGetFore, SCE_STYLE_OFFSET_CSS + SCE_CSS_PROPERTY) == 0x785634,
                "PHP embedded styles reuse the user's HTML, JavaScript and CSS profile customizations");
    }
    void TextArtAndRebolStyles(EditorFrame* frame) {
        auto* editor = frame->Editor();
        FontSettings fonts;
        Require(fonts.Scheme(SyntaxLanguage::AnsiArt).defaultStyle == "font:Lucida Console",
                "fresh ANSI Art settings retain the pinned original default font override");
        fonts.globalStyles["Extra Line Spacing"] = "size:9";
        editor->SetFontSettings(fonts);
        // Style-only application intentionally does not change completion's active scheme.
        ApplySyntaxStyles(*editor, SyntaxLanguage::AnsiArt);
        const auto spacing = [editor](int pixels) {
            const int expected = static_cast<int>(
                std::lround(static_cast<double>(pixels * editor->GetDPI().y * editor->Send(Message::GetZoom)) /
                            (DisplayUnits::DefaultDpi * DisplayUnits::ZoomPercentScale)));
            Require(editor->Send(Message::GetExtraAscent) == expected - expected / 2 &&
                        editor->Send(Message::GetExtraDescent) == expected / 2,
                    "ANSI Art spacing uses its original own profile and retains DPI/zoom scaling");
        };
        for (const int zoom : {100, 200}) {
            editor->Send(Message::SetZoom, zoom);
            spacing(1); // stlDefault.cpp ANSI Extra Line Spacing=size:-1, independent of global size:9.
        }
#ifdef __WXMSW__
        std::string face(static_cast<size_t>(editor->Send(Message::StyleGetFont, DefaultStyle)) + 1, char{});
        editor->Send(Message::StyleGetFont, DefaultStyle, reinterpret_cast<intptr_t>(face.data()));
        Require(std::string(face.c_str()) == "Lucida Console", "native ANSI Art default uses its original font");
#endif
        fonts.Scheme(SyntaxLanguage::AnsiArt).tokenStyles["Extra Line Spacing"] = "size:7";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::AnsiArt);
        spacing(7);
        fonts.Scheme(SyntaxLanguage::AnsiArt).defaultStyle.clear();
        fonts.codeStyle = "font:$(Code); size:17";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::AnsiArt);
        Require(editor->Send(Message::StyleGetSizeFractional, DefaultStyle) == 1700,
                "explicit empty ANSI default still inherits the global code font style");
        ApplySyntaxStyles(*editor, SyntaxLanguage::SecondText);
        spacing(9);
        editor->Send(Message::SetZoom, 100);
        fonts.globalStyles["Link"] = "fore:#123456; back:#456789; bold; italic; underline";
        fonts.Scheme(SyntaxLanguage::Rebol).tokenStyles["URL"] = "fore:#FFFFFF";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Rebol);
        for (const auto style : {SCE_REBOL_URL, SCE_REBOL_EMAIL})
            Require(editor->Send(Message::StyleGetFore, style) == 0x563412 &&
                        editor->Send(Message::StyleGetBack, style) == 0x896745 &&
                        editor->Send(Message::StyleGetBold, style) && editor->Send(Message::StyleGetItalic, style) &&
                        editor->Send(Message::StyleGetUnderline, style) &&
                        editor->Send(Message::StyleGetHotSpot, style),
                    "Rebol URL/email copy the complete global Link style as in the original");
    }
    void Whitespace(EditorFrame* frame) {
        auto* editor = frame->Editor();
        auto fonts = editor->Fonts();
        fonts.globalStyles["Whitespace"] = "fore:#0000FF; back:#FF0000; alpha:0";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        Require(static_cast<unsigned>(editor->Send(Message::GetElementColour,
                                                   std::to_underlying(Scintilla::Element::WhiteSpace))) == 0x00ff0000 &&
                    static_cast<unsigned>(editor->Send(Message::GetElementColour,
                                                       std::to_underlying(Scintilla::Element::WhiteSpaceBack))) ==
                        0xff0000ff,
                "original alpha0 makes whitespace foreground transparent while its background remains opaque");
        TestEditor::ResetStream(editor, "a b");
        editor->Send(Message::SetViewWS, std::to_underlying(Scintilla::WhiteSpace::VisibleAlways));
        NativePaint::Complete(editor);
        fonts.globalStyles["Whitespace"] = "fore:invalid; back:#xyz; alpha:45";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        for (const auto element : {Scintilla::Element::WhiteSpace, Scintilla::Element::WhiteSpaceBack})
            Require(!editor->Send(Message::GetElementIsSet, std::to_underlying(element)),
                    "invalid whitespace colors clear the previous override");
        editor->Send(Message::SetZoom, 200);
        fonts.globalStyles["Whitespace"] = "size:1500000000";
        for (const auto* spacing : {"size:-1300000000", "size:-2147483648"}) {
            fonts.globalStyles["Extra Line Spacing"] = spacing;
            editor->SetFontSettings(fonts);
            ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
            Require(editor->Send(Message::GetWhitespaceSize) == 1 && !editor->Send(Message::GetExtraAscent) &&
                        !editor->Send(Message::GetExtraDescent),
                    "overflowing scaled whitespace and line spacing fall back to their pixel minima");
        }
    }
    void Caret(EditorFrame* frame) {
        auto* editor = frame->Editor();
        const auto colour = [editor](Scintilla::Element element) {
            return static_cast<unsigned>(editor->Send(Message::GetElementColour, std::to_underlying(element)));
        };
        auto fonts = editor->Fonts();
        fonts.codeStyle = "fore:#000000; back:#FFFFFF";
        fonts.globalStyles["Caret"] = "fore:#FFFFFF";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        Require(colour(Scintilla::Element::Caret) == 0xff000000 &&
                    colour(Scintilla::Element::CaretAdditional) == 0xff000000,
                "white primary caret falls back to document foreground and absent additional inherits it");
        fonts.globalStyles["Caret"] = "fore:#000000; back:#FFFFFF";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        Require(colour(Scintilla::Element::CaretAdditional) == 0x00ffffff,
                "original low-contrast additional caret retains parsed RGB without opaque alpha");
        fonts.globalStyles["Caret"] = "fore:#FFFFFF; back:#FF0000";
        editor->SetFontSettings(fonts);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        Require(colour(Scintilla::Element::Caret) == 0xff000000 &&
                    colour(Scintilla::Element::CaretAdditional) == 0xff0000ff,
                "contrasting additional caret becomes opaque independently of primary fallback");
        NativePaint::Complete(editor);
#ifdef __WXGTK__
        wxString oldTheme;
        const bool hadTheme = wxGetEnv("GTK_THEME", &oldTheme);
        Require(wxSetEnv("GTK_THEME", "HighContrast"), "activate the process-local high contrast override");
        editor->SetCurrentLineHighlightMode(LineHighlightMode::BackgroundColor);
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        Require(colour(Scintilla::Element::CaretLineBack) == 0, "high contrast suppresses the line tint");
        editor->Send(Message::SetZoom, 150);
        Require(colour(Scintilla::Element::CaretLineBack) == 0, "zoom preserves high contrast line suppression");
        editor->SetCurrentLineHighlightMode(LineHighlightMode::OutlineFrame);
        Require(colour(Scintilla::Element::CaretLineBack) == 0, "changing highlight mode keeps high contrast");
        if (hadTheme)
            wxSetEnv("GTK_THEME", oldTheme);
        else
            wxUnsetEnv("GTK_THEME");
        ApplySyntaxStyles(*editor, SyntaxLanguage::Cpp);
        Require(colour(Scintilla::Element::CaretLineBack) != 0, "leaving high contrast restores the chosen mode");
#endif
    }
    void Associations(EditorFrame* frame) {
        std::println(stderr, "style associations: open default ambiguity");
        const auto sample = wxFileName(directory_, "sample.cpp").GetFullPath();
        {
            wxFFile file(sample, "wb");
            Require(file.Write("int value;\r\n"), "write original extension ambiguity document");
        }
        // Literal lexer outcomes observed in the independent pinned original.
        Require(frame->Open(sample).status == OpenStatus::Opened && frame->Editor()->Send(Message::GetLexer) == 3,
                "Python's cpp override does not outrank the earlier stock C/C++ association");
        settings_->values.favoriteSchemes = "32 1";
        Require(settings_->Save(true), "save original favorite ordering");
        SettingsStore pythonFirst(path_);
        auto favorite = std::make_unique<EditorFrame>(&pythonFirst);
        Require(favorite->Open(sample).status == OpenStatus::Opened && favorite->Editor()->Send(Message::GetLexer) == 2,
                "original Python-first favorites participate in extension ambiguity order");
        favorite.reset();
        settings_->values.favoriteSchemes = "1 32";
        Require(settings_->Save(true), "save original C/C++ favorite ordering");
        SettingsStore cppFirst(path_);
        auto stockFirst = std::make_unique<EditorFrame>(&cppFirst);
        Require(stockFirst->Open(sample).status == OpenStatus::Opened &&
                    stockFirst->Editor()->Send(Message::GetLexer) == 3,
                "original C/C++-first favorites retain stock priority over Python's override");
        stockFirst.reset();
        settings_->values.schemeExtensions[SyntaxLanguage::Cpp] = "review";
        Require(settings_->Save(true), "save replacement extensions");
        SettingsStore replaced(path_);
        auto custom = std::make_unique<EditorFrame>(&replaced);
        Require(custom->Open(sample).status == OpenStatus::Opened && custom->Editor()->Send(Message::GetLexer) == 2,
                "C/C++'s replacement list removes its stock cpp association");
        custom.reset();
    }
    FontSettings QuotedProfile() const {
        const auto path = wxFileName(directory_, "QuotedStyles.ini").GetFullPath();
        wxFFile file(path, "wb");
        Require(file.IsOpened() &&
                    file.Write("[Settings]\nSaveSettings=0\n[C/C++ Source]\nDefault=\"size:12\"\n"
                               "Comment=\"fore:#123456\"\nString=\"\"\n") &&
                    file.Close(),
                "write an owned quoted original style profile");
        const SettingsStore quoted(path);
        const auto& scheme = quoted.values.fonts.Scheme(SyntaxLanguage::Cpp);
        Require(scheme.defaultStyle == "\"size:12\"" && scheme.tokenStyles.at("Comment") == "\"fore:#123456\"" &&
                    scheme.tokenStyles.at("String") == "\"\"",
                "style section values retain original quotes and explicit quoted empty text");
        return quoted.values.fonts;
    }
    void ProfileSettings() {
        {
            const auto freshPath = wxFileName(directory_, "Fresh.ini").GetFullPath();
            SettingsStore fresh(freshPath);
            Require(fresh.Save(true), "fresh color preference saves through the public settings lifecycle");
            IniDocument saved(freshPath);
            Require(saved.Load() && saved.ReadInt("ColorMode", -1, "wxnotepad") == 0,
                    "fresh installations explicitly persist System independently from StyleTheme");
        }
        (void)QuotedProfile();
        {
            wxFFile file(path_, "wb");
            Require(file.IsOpened() &&
                        file.Write("[Settings]\nSaveSettings=0\nSaveBeforeRunningTools=0\n[Global Styles]\n"
                                   "Default Code Style=font:$(Code); size:13.5; weight:600\n"
                                   "Default Text Style=font:$(Text); size:16\n"
                                   "[C/C++ Source]\nDefault=size:+1.5\nComment=italic; fore:#123456\n"
                                   "[Unavailable Language]\nUnknownToken=fore:#112233\n"),
                    "write an existing customized profile");
        }
        SettingsStore settings(path_);
        Require(settings.values.fonts.Scheme(SyntaxLanguage::Cpp).useCode &&
                    settings.values.fonts.Scheme(SyntaxLanguage::Cpp).defaultStyle == "size:+1.5",
                "existing customized Default profile imports original inheritance and relative-size text");
        Require(settings.SwitchStyleTheme(StyleTheme::Dark) &&
                    settings.values.fonts.codeStyle == "font:$(Code); fore:#D4D4D4; back:#1E1E1E" &&
                    !wxFileExists(settings.DarkProfilePath()),
                "missing user Dark file uses distributed original defaults without writing the installation");
        settings.values.fonts.Scheme(SyntaxLanguage::Cpp).useCode = false;
        settings.values.saveBeforeRunningTools = true;
        Require(settings.SwitchStyleTheme(StyleTheme::Default), "dirty Dark profile switches successfully");
        // Independent original-02 capture: omitted UseDefaultCodeStyle keeps
        // the current lexer choice; it does not reset to the compiled default.
        Require(!settings.values.fonts.Scheme(SyntaxLanguage::Cpp).useCode,
                "Default with an omitted inheritance key retains the original current-lexer choice");
        Require(settings.values.fonts.codeStyle.Contains("size:13.5") &&
                    settings.values.fonts.Scheme(SyntaxLanguage::Cpp).defaultStyle == "size:+1.5",
                "default global/per-scheme styles remain separate from dirty Dark styles");
        SettingsStore restarted(path_);
        Require(restarted.values.fonts.theme == StyleTheme::Dark &&
                    !restarted.values.fonts.Scheme(SyntaxLanguage::Cpp).useCode,
                "save-before-switch persists the old theme identity and dirty Dark inheritance with SaveSettings off");
        Require(!restarted.values.saveBeforeRunningTools,
                "save-before-theme-switch writes style settings without saving unrelated dirty tool preferences");
        wxFFile mainFile(path_, "rb");
        wxString mainText;
        Require(mainFile.ReadAll(&mainText, wxConvAuto()) && mainText.Contains("UnknownToken=fore:#112233"),
                "style save retains unavailable-language settings");
    }
    wxString path_;
    wxString directory_;
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(ThemesApp);
