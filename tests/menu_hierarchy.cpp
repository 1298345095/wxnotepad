#include "syntax_menu_helpers.h"
#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include <print>
#include <array>
#include "settings/settings_store.h"
#include <wx/menu.h>
#include <wx/modalhook.h>
#include <stdexcept>

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
wxMenu* Submenu(wxMenu* menu, const char* label) {
    for (auto* item : menu->GetMenuItems())
        if (item->GetItemLabelText() == label && item->GetSubMenu()) return item->GetSubMenu();
    throw std::runtime_error(std::string("missing submenu: ") + label);
}
void Order(wxMenu* menu, std::initializer_list<const char*> names) {
    auto expected = names.begin();
    for (auto* item : menu->GetMenuItems()) {
        if (item->IsSeparator()) continue;
        if (expected == names.end() || item->GetItemLabelText() != *expected) {
            std::println(stderr, "menu item '{}', expected '{}'", item->GetItemLabelText().utf8_str().data(),
                         expected == names.end() ? "<end>" : *expected);
            throw std::runtime_error("delivered commands retain original within-group order");
        }
        ++expected;
    }
    Require(expected == names.end(), "all delivered commands appear in their original group");
}
void Groups(wxMenu* menu, std::initializer_list<const char*> firstItems) {
    auto expected = firstItems.begin();
    bool previousSeparator = true;
    for (auto* item : menu->GetMenuItems()) {
        if (item->IsSeparator()) {
            Require(!previousSeparator, "menus have no leading or adjacent separators");
        } else if (previousSeparator) {
            Require(expected != firstItems.end() && item->GetItemLabelText() == *expected,
                    "original menu groups start at the expected command");
            ++expected;
        }
        previousSeparator = item->IsSeparator();
    }
    Require(!previousSeparator && expected == firstItems.end(), "all original menu groups are present");
}
void CheckMenu(EditorFrame* frame) {
    auto* bar = frame->GetMenuBar();
    constexpr std::array<const char*, 7> names = {{"File", "Edit", "Search", "View", "Scheme", "Settings", "Tools"}};
    Require(bar->GetMenuCount() == std::size(names), "delivered menus follow the original groups");
    for (size_t index = 0; index < std::size(names); ++index)
        Require(bar->GetMenuLabelText(index) == names[index], "original top-level menu order");
    Order(bar->GetMenu(0), {"New",
                            "New Window",
                            "Open...",
                            "Open As",
                            "Save",
                            "Save As...",
                            "Save Backup",
                            "Save Copy...",
                            "Save with Original Time",
                            "File Mode",
                            "Revert",
                            "Reload",
                            "Encoding",
                            "Line Endings",
                            "Page Setup...",
                            "Print...",
                            "Properties...",
                            "Open Containing Folder",
                            "Create Desktop Link",
                            "Update File Time",
                            "Favorites",
                            "Recent (History)...",
                            "Exit"});
    Groups(bar->GetMenu(0), {"New", "File Mode", "Encoding", "Page Setup...", "Properties...", "Favorites", "Exit"});
    // Notepad4.rc 89b8b36: Favorites shares the group immediately before Recent (History).
    Order(Submenu(bar->GetMenu(0), "Favorites"), {"Open Favorites...", "Add Current File...", "Manage..."});
    Order(Submenu(bar->GetMenu(0), "Open As"),
          {"Open As GBK...", "Open As UTF-16LE...", "Open As Windows-1252...", "Open As DOS-437..."});
    Order(bar->GetMenu(1),
          {"Undo", "Redo", "Cut", "Copy", "Paste", "Delete", "Select All", "Swap", "Clear Document", "Clear Clipboard",
           "Copy to Clipboard", "Selection", "Enclose Selection", "Lines", "Convert", "Insert", "Special"});
    auto* conversion = Submenu(bar->GetMenu(1), "Convert");
    Order(conversion, {"Upper Case", "Lower Case", "Invert Case", "Title Case", "Sentence Case", "Tabify Selection",
                       "Untabify Selection", "Tabify Indent", "Untabify Indent", "To Hexadecimal", "To Decimal",
                       "To Binary", "To Octet"});
    Groups(conversion, {"Upper Case", "Tabify Selection", "To Hexadecimal"});
    auto* clipboard = Submenu(bar->GetMenu(1), "Copy to Clipboard");
    Order(clipboard, {"File Name", "File Name and Ext.", "Full Path Name", "Copy All", "Copy Add", "Copy as RTF",
                      "Window Position"});
    Groups(clipboard, {"File Name", "Copy All", "Window Position"});
    Order(Submenu(bar->GetMenu(1), "Selection"),
          {"Duplicate", "Toggle Line Comment", "Toggle Block Comment", "Indent", "Unindent", "Strip Trailing Blanks",
           "Strip First Character", "Strip Last Character", "Strip Leading Blanks", "Merge Blank Lines",
           "Remove Blank Lines", "Merge Duplicate Lines", "Remove Duplicate Lines", "Pad With Spaces",
           "Compress Whitespace"});
    Order(Submenu(bar->GetMenu(1), "Lines"),
          {"Move Up", "Move Down", "Transpose", "Sort Lines...", "Modify Lines...", "Align Lines...", "Duplicate Line",
           "Cut Line", "Copy Line", "Delete Line", "Join Lines", "Split Lines", "Column Wrap...", "Join Paragraphs"});
    // Notepad4.rc 89b8b36: the character-information commands follow Hex to Character.
    Order(Submenu(bar->GetMenu(1), "Special"),
          {"Character to Hex", "Hex to Character", "Show Hex Code", "Show Character Info", "Escape C Chars",
           "Unescape C Chars", "Delete Line Left", "Delete Line Right", "Delete Word Left", "Delete Word Right",
           "Update Timestamps"});
    Order(Submenu(bar->GetMenu(1), "Insert"),
          {"Complete Word", "HTML/XML Tag...", "New GUID", "Unicode Control Character", "File Name",
           "File Name and Extension", "Full Path Name", "Current Date", "Current Date Time", "UTC Date Time",
           "Unix Timestamp", "Other Timestamps", "Time/Date (Short Form)", "Time/Date (Long Form)",
           "Encoding Identifier", "Script Shebang Line"});
    Groups(Submenu(bar->GetMenu(1), "Insert"),
           {"Complete Word", "HTML/XML Tag...", "File Name", "Current Date", "Encoding Identifier"});
    Order(Submenu(bar->GetMenu(0), "Line Endings"),
          {"Windows (CR+LF)", "Unix/macOS (LF)", "Classic Mac OS (CR)", "Default..."});
    // Notepad4.rc at 89b8b36: the three source-codec commands precede
    // Default Encoding and With Encoding, retaining their original separator.
    auto* reload = Submenu(bar->GetMenu(0), "Reload");
    Order(reload, {"As UTF-8", "As ANSI", "As OEM", "Default Encoding", "With Encoding...", "With File Variables",
                   "Large File Mode"});
    Require(reload->GetMenuItemCount() == 9 && reload->FindItemByPosition(3)->IsSeparator() &&
                reload->FindItemByPosition(6)->IsSeparator(),
            "Reload retains the original separator between quick reload and the encoding chooser");
    Order(bar->GetMenu(2),
          {"Find...", "Save Find Text", "Find Next", "Find Previous", "Replace...", "Replace Next",
           "Find Matching Brace", "Select to Matching Brace", "Select Word", "Select Lines (Expand Selection)",
           "Select Lines in Current Block", "Select to Document Start", "Select to Document End", "Select to Next",
           "Select to Previous", "Bookmarks", "Goto"});
    Order(bar->GetMenu(3), {"Default Code Font...",
                            "Default Text Font...",
                            "Caret Style",
                            "Word Wrap",
                            "Long Line Marker",
                            "Indentation Guides",
                            "Show Whitespace",
                            "Show Line Endings",
                            "Show Wrap Symbols",
                            "Unicode Control Character",
                            "Visual Brace Matching",
                            "Highlight Current Block",
                            "Highlight Current Line",
                            "Mark Occurrences",
                            "Show CallTip",
                            "Line Numbers",
                            "Bookmark Margin",
                            "Change History Marker",
                            "Show Code Folding",
                            "Toggle Folds",
                            "Zoom",
#ifdef __WXMSW__
                            "Toggle Full Screen"});
#else
                            "Toggle Full Screen [Esc]"});
#endif
    auto* folds = Submenu(bar->GetMenu(3), "Toggle Folds");
    Order(folds, {"Default Levels", "All Levels", "Current Block", "Current Level", "Level 1", "Level 2", "Level 3",
                  "Level 4", "Level 5", "Level 6", "Level 7", "Level 8", "Level 9", "Level 10"});
    Require(folds->GetMenuItemCount() == 15 && folds->FindItemByPosition(4)->IsSeparator(),
            "Toggle Folds separates its four general commands from the ten numeric levels");
    Order(Submenu(bar->GetMenu(2), "Goto"),
          {"Goto Line...", "Goto Block Start", "Goto Block End", "Goto Previous Block", "Goto Next Block",
           "Goto Previous Sibling Block", "Goto Next Sibling Block", "Goto Selection Start", "Goto Selection End"});
    Order(bar->GetMenu(5), {"Insert Tabs as Spaces",
                            "Tab Settings...",
                            "Word Wrap Settings...",
                            "Long Line Settings...",
                            "Auto Completion Settings...",
                            "Auto Completion Ignore Case",
                            "Enable LaTeX Input Method",
                            "Auto Indent",
                            "Select and Edit Options",
                            "Appearance",
                            "Window Options",
                            "Window Title Display",
                            "Single File Instance",
                            "File Change Notification...",
                            "AutoSave Settings...",
                            "Extra Esc Key Function",
                            "Other Settings",
                            "Advanced Settings",
                            "Save Settings On Exit",
                            "Save Settings Now"});
    Groups(bar->GetMenu(5), {"Insert Tabs as Spaces", "Appearance", "Single File Instance", "Advanced Settings"});
    auto* appearance = Submenu(bar->GetMenu(5), "Appearance");
    // Pinned Notepad4.rc: Window Options precedes Window Title Display, and
    // Single File Instance starts the following group before File Change Notification.
    auto* windowOptions = Submenu(bar->GetMenu(5), "Window Options");
    if (windowOptions->FindItemByPosition(0)->IsEnabled())
        Order(windowOptions, {"Always On Top", "Minimize to Tray", "Reuse Window", "Sticky Window Position",
                              "Clear Position History"});
    else
        Order(windowOptions, {"Always On Top", "Always On Top is unavailable on this desktop.", "Minimize to Tray",
                              "Reuse Window", "Sticky Window Position", "Clear Position History"});
    Groups(windowOptions, {"Always On Top", "Reuse Window"});
    Order(Submenu(bar->GetMenu(5), "Window Title Display"),
          {"File Name Only", "File Name and Directory", "Full Path Name", "Text Excerpt"});
    // Pinned Notepad4.rc: customize and automatic scaling follow Show Toolbar.
    if (bar->IsEnabled(bar->FindMenuItem("Settings", "Transparent Mode")))
        Order(appearance,
              {"Color Mode", "Show Menu", "Show Toolbar", "Customize Toolbar...", "Auto Scale Toolbar",
               "Use Large Toolbar", "Show Statusbar", "Transparent Mode", "Transparent on Losing Focus",
               "Full Screen Mode", "Scroll Past Last Line", "Auto-Shrink Horizontal Scrollbar", "Language"});
    else
        Order(appearance, {"Color Mode", "Show Menu", "Show Toolbar", "Customize Toolbar...", "Auto Scale Toolbar",
                           "Use Large Toolbar", "Show Statusbar", "Transparent Mode", "Transparent on Losing Focus",
                           "Window transparency is unavailable on this desktop.", "Full Screen Mode",
                           "Scroll Past Last Line", "Auto-Shrink Horizontal Scrollbar", "Language"});
    Groups(appearance, {"Color Mode", "Transparent Mode", "Language"});
    Order(Submenu(bar->GetMenu(5), "Other Settings"), {"Remember Recent Files", "Remember Search Options"});
    Order(Submenu(bar->GetMenu(5), "Extra Esc Key Function"), {"None", "Minimize wxnotepad", "Exit wxnotepad"});
    auto* advanced = Submenu(bar->GetMenu(5), "Advanced Settings");
#ifdef __WXMSW__
    // Pinned Notepad4.rc: Font Quality follows Rendering Technology and has
    // its own Default command, separate from Scheme / Style Theme / Default.
    Order(advanced, {"Rendering Technology", "Font Quality", "RTL Layout (GDI)", "Bidirectional (Direct2D)",
                     "Use Inline Mode IME", "System Integration...", "Open wxnotepad.ini"});
    Order(Submenu(advanced, "RTL Layout (GDI)"), {"Edit Window", "Other Window"});
    Order(Submenu(advanced, "Bidirectional (Direct2D)"), {"None", "Left to Right", "Right to Left"});
    Order(Submenu(advanced, "Rendering Technology"), {"Legacy GDI", "Direct2D"});
    Order(Submenu(advanced, "Font Quality"), {"Default", "None", "Standard", "ClearType"});
#else
    Order(advanced, {"RTL Layout", "Bidirectional", "Open wxnotepad.ini"});
    Order(Submenu(advanced, "RTL Layout"), {"Other Window"});
    Order(Submenu(advanced, "Bidirectional"), {"None", "Left to Right", "Right to Left"});
#endif
    Order(Submenu(bar->GetMenu(5), "Select and Edit Options"),
          {"Enable Multiple Selection", "Copy Selection As Find Text", "Copy Paste Buffer As Find Text",
           "Undo Redo Remember Selection", "Line Selection Mode"});
    Order(Submenu(Submenu(bar->GetMenu(5), "Select and Edit Options"), "Line Selection Mode"),
          {"None", "Visual Studio", "Old Visual Studio", "Normal"});
    Order(bar->GetMenu(6), {"Save Before Running Tools",
#ifdef __WXMSW__
                            "Run as Administrator",
#endif
                            "Restart", "Open in New Window", "Execute Document", "Open Document With...",
                            "Run Command...", "Action on Selection", "Base64", "Text Transliteration", "Web Tools"});
#ifdef __WXMSW__
    Groups(bar->GetMenu(6),
           {"Save Before Running Tools", "Run as Administrator", "Execute Document", "Action on Selection"});
#else
    Groups(bar->GetMenu(6), {"Save Before Running Tools", "Restart", "Execute Document", "Action on Selection"});
#endif
    // Notepad4.rc 89b8b36: calculation separates open-target and search actions.
    auto* selection = Submenu(bar->GetMenu(6), "Action on Selection");
    Order(selection,
          {"Open File, Folder, Link, etc.", "Open Containing Folder", "Calculate Expression", "Search with Google",
           "Search with Bing", "Search on Wikipedia", "Custom Action 1", "Custom Action 2"});
    Groups(selection,
           {"Open File, Folder, Link, etc.", "Calculate Expression", "Search with Google", "Custom Action 1"});
    auto* transliteration = Submenu(bar->GetMenu(6), "Text Transliteration");
    Order(transliteration,
          {"Halfwidth Form to Fullwidth", "Fullwidth Form to Halfwidth", "Chinese Traditional to Simplified",
           "Chinese Simplified to Traditional", "Japanese Katakana to Hiragana", "Japanese Hiragana to Katakana",
#ifdef __WXMSW__
           "Korean Hanja to Hangul", "Korean Hangul Decomposition", "Bengali to Latin", "Cyrillic to Latin",
           "Devanagari to Latin", "Malayalam to Latin"
#endif
          });
    Groups(transliteration,
           {"Halfwidth Form to Fullwidth", "Chinese Traditional to Simplified", "Japanese Katakana to Hiragana",
#ifdef __WXMSW__
            "Korean Hanja to Hangul", "Bengali to Latin"
#endif
           });
    Order(Submenu(bar->GetMenu(6), "Web Tools"),
          {"CSS/JS/JSON Compress", "CSS/JS/JSON Pretty", "Evaluate JS Expression", "Escape HTML/XML Chars",
           "Unescape HTML/XML Chars", "URL Encode", "URL Component Encode", "URL Decode"});
    Groups(Submenu(bar->GetMenu(6), "Web Tools"), {"CSS/JS/JSON Compress", "Evaluate JS Expression", "URL Encode"});
    auto* schemes = bar->GetMenu(4);
    Order(schemes, {"Syntax Scheme...", "Customize Schemes...", "Favorite Schemes...", "Use Default Code Style",
                    "Automatic", "Text File", "CSV File...", "CSS Style Sheet", "JavaScript", "Web Source Code",
                    "Markdown", "Math", "Shell Script", "Visual Basic", "XML Document"});
    Groups(schemes, {"Syntax Scheme...", "Use Default Code Style", "Automatic"});
    Order(Submenu(appearance, "Color Mode"), {"System", "Light", "Dark"});
    Order(Submenu(schemes, "Text File"), {"Text File", "2nd Text File"});
    Order(Submenu(schemes, "CSS Style Sheet"),
          {"CSS Style Sheet", "SCSS Style Sheet", "Less Style Sheet", "HSS Style Sheet"});
    Order(Submenu(schemes, "JavaScript"), {"JavaScript", "JavaScript JSX", "TypeScript", "TypeScript TSX"});
    Order(Submenu(schemes, "Web Source Code"),
          {"Web Source Code", "PHP Page", "JSP Page", "JSP XML", "ASP.NET (C#)", "ASP.NET (VB.NET)", "ASP (VBScript)",
           "ASP (JScript)", "Apache Config"});
    Order(Submenu(schemes, "Markdown"), {"GitHub GFM", "GitLab GLFM", "Pandoc"});
    Order(Submenu(schemes, "Math"), {"Mathematica", "MATLAB", "Octave", "Scilab"});
    Order(Submenu(schemes, "Visual Basic"), {"Visual Basic", "VBA / VB 6.0", "VBScript"});
    Order(Submenu(schemes, "Shell Script"), {"Shell Script", "C Shell", "M4 Macro"});
    Order(Submenu(schemes, "XML Document"),
          {"XML Document", "XML Schema", "XSLT Stylesheet", "XML DTD", "Property List", "SVG Document"});
    const int execute = bar->FindMenuItem("Tools", "Execute Document");
    const int openWith = bar->FindMenuItem("Tools", "Open Document With...");
    const int saveTools = bar->FindMenuItem("Tools", "Save Before Running Tools");
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!bar->IsEnabled(execute) && bar->IsEnabled(openWith), "only Execute Document requires a named file");
    Require(bar->FindItem(saveTools)->IsCheckable() && !bar->IsChecked(saveTools),
            "save-before-tools is visible and defaults off");
    Order(Submenu(bar->GetMenu(6), "Base64"),
          {"Standard Encode", "URL Safe Encode", "Encode as HTML Embedded Image", "Decode", "Decode as Hex"});
}
void SchemeSelections(EditorFrame* frame) {
    class CsvOptionsClose final : public wxModalDialogHook {
    public:
        CsvOptionsClose() { Register(); }
        int Enter(wxDialog* dialog) override {
            if (dialog->GetTitle() == "CSV Options") wxTheApp->CallAfter([dialog] { dialog->Close(); });
            return wxID_NONE;
        }
    } csvOptions;
    auto* bar = frame->GetMenuBar();
    const int automatic = bar->FindMenuItem("Scheme", "Automatic");
    const auto check = [frame, bar, automatic](std::optional<SyntaxLanguage> selected) {
        Require(bar->IsChecked(automatic) == !selected.has_value(), "Automatic reflects the language override");
        Require(frame->DocumentLanguageOverride() == selected, "the exact delivered scheme remains selected");
        for (const auto& definition : SyntaxCatalog()) {
            if (!definition.menu.caption && definition.language != SyntaxLanguage::Csv) continue;
            const auto title = definition.menu.caption
                                   ? wxMenuItem::GetLabelText(wxGetTranslation(definition.menu.caption))
                                   : LanguageName(definition.language) + "...";
            const int id = TestSyntax::QuickSchemeCommand(*bar->GetMenu(4), title);
            Require(id != wxNOT_FOUND && bar->FindItem(id)->IsCheckable(),
                    "each original quick choice has its selectable native leaf");
            Require(bar->IsChecked(id) == (selected == definition.language),
                    "quick-choice marks reflect the current scheme across all families");
        }
    };
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    check(std::nullopt);
    for (const auto& definition : SyntaxCatalog()) {
        TestSyntax::SelectScheme(frame, LanguageName(definition.language));
        check(definition.language);
    }
    NativeSearch::Command(frame, automatic);
    check(std::nullopt);
}
void Actions(EditorFrame* frame, SettingsStore& settings) {
    using Scintilla::Message;
    auto* editor = frame->Editor();
    auto* bar = frame->GetMenuBar();
    const auto command = [frame, bar](const char* menu, const char* label) {
        const int id = bar->FindMenuItem(menu, label);
        Require(id != wxNOT_FOUND, "moved native command exists");
        NativeSearch::Command(frame, id);
    };
    editor->Send(Message::SetText, 0, reinterpret_cast<intptr_t>("alpha\r\nbeta\r\n"));
    editor->Send(Message::EmptyUndoBuffer);
    editor->Send(Message::SetSavePoint);
    editor->Send(Message::SetSel, 1, 4);
    const auto encoding = frame->DocumentEncoding();
    const auto saveFind = settings.values.saveFindReplace;
    CheckMenu(frame);
    SchemeSelections(frame);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(NativeSearch::Text(editor) == "alpha\r\nbeta\r\n" && editor->Send(Message::GetAnchor) == 1 &&
                editor->Send(Message::GetCurrentPos) == 4 && !editor->Send(Message::CanUndo) &&
                frame->DocumentEncoding() == encoding && settings.values.saveFindReplace == saveFind,
            "inspecting every menu leaves bytes, selection, encoding, history and preferences unchanged");
    command("Search", "Goto Selection Start");
    NativeSearch::Selection(editor, 1, 4, "Goto retains selected bytes while changing active boundary");
    Require(editor->Send(Message::GetCurrentPos) == 1, "selection-start navigation retains original handler");
    command("Edit", "Duplicate Line");
    Require(NativeSearch::Text(editor) == "alpha\r\nalpha\r\nbeta\r\n", "moved line action retains actual edit");
    editor->Send(Message::Undo);
    NativeKeys::Shortcut(frame, 'D', true);
    Require(NativeSearch::Text(editor) == "alpha\r\nalpha\r\nbeta\r\n",
            "actual Ctrl+D dispatch reaches moved line action");
    editor->Send(Message::Undo);
    command("File", "Unix/macOS (LF)");
    Require(NativeSearch::Text(editor) == "alpha\nbeta\n", "moved EOL action converts actual bytes");
    Require(bar->IsChecked(bar->FindMenuItem("File", "Unix/macOS (LF)")), "moved EOL checked state follows editor");
    editor->Send(Message::Undo);
    command("File", "Read Only Mode");
    command("Edit", "Duplicate Line");
    Require(NativeSearch::Text(editor) == "alpha\r\nbeta\r\n", "moved line action retains read-only behavior");
    command("File", "Read Only Mode");
    editor->Send(Message::SetSel, 0, 5);
    command("Edit", "Delete");
    Require(NativeSearch::Text(editor) == "\r\nbeta\r\n", "main-menu Delete uses the existing editor command");
    editor->Send(Message::Undo);
    editor->Send(Message::SetSel, 0, 0);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(!bar->IsEnabled(bar->FindMenuItem("Edit", "Upper Case")) &&
                !bar->IsEnabled(bar->FindMenuItem("Edit", "Character to Hex")) &&
                !bar->IsEnabled(bar->FindMenuItem("Edit", "Split Lines")),
            "moved conversion and line actions retain empty-selection disabled state");
    command("Settings", "Remember Search Options");
    Require(settings.values.saveFindReplace != saveFind &&
                bar->IsChecked(bar->FindMenuItem("Settings", "Remember Search Options")) ==
                    settings.values.saveFindReplace,
            "moved search preference retains value and checked state");
    command("Settings", "Remember Search Options");
}
class MenuApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new EditorFrame(&settings_);
        frame->ShowWithoutActivating();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "owned native window must be presented");
                Actions(frame, settings_);
                result_ = 0;
                std::puts("PASS: original delivered menu hierarchy");
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    SettingsStore settings_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(MenuApp);
