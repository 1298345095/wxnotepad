#include "settings/settings_store.h"
#include "editor/date_time.h"
#include "settings/environment_expansion.h"
#include "settings/style_profile_io.h"
#include "text/utf16_prefix.h"
#include <utility>
#include "search/search_limits.h"
#include "settings/recent_files.h"
#include <ScintillaTypes.h>
#include <wx/ffile.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <string>
#include <algorithm>
#include <cctype>
#ifdef __WXMSW__
#include <shlobj.h>
#include <filesystem>
#endif

namespace {
wxString ConfigurationPath() {
    wxFileName executable(wxStandardPaths::Get().GetExecutablePath());
#ifdef __WXMSW__
    // Notepad4 resolves an executable symbolic link before FindIniFile.
    std::error_code error;
    const auto realPath = std::filesystem::canonical(executable.GetFullPath().ToStdWstring(), error);
    if (!error) executable.Assign(realPath.wstring());
#endif
    wxString directory = executable.GetPath();
#ifdef __WXMSW__
    // Preserve FindIniFile's installation detection and LocalAppData fallback.
    const wxString programPath = executable.GetFullPath();
    if (programPath.StartsWith("C:\\Program Files") || programPath.Contains("WinGet") ||
        programPath.Contains("hocolatey")) {
        PWSTR local = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &local))) {
            directory = wxFileName(local, "Notepad4").GetFullPath();
            CoTaskMemFree(local);
        }
    }
#else
    // Native Linux installation directories map to the XDG user config directory.
    const wxString programPath = executable.GetFullPath();
    if (programPath.StartsWith("/usr/") || programPath.StartsWith("/opt/") || programPath.StartsWith("/app/") ||
        programPath.StartsWith("/snap/") || programPath.StartsWith("/bin/")) {
        wxString config;
        if (!wxGetEnv("XDG_CONFIG_HOME", &config) || !wxFileName(config).IsAbsolute())
            config = wxFileName(wxGetHomeDir(), ".config").GetFullPath();
        directory = wxFileName(config, "Notepad4").GetFullPath();
    }
#endif
    wxFileName::Mkdir(directory, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    const wxString path = wxFileName(directory, "Notepad4.ini").GetFullPath();
    if (!wxFileExists(path)) {
        const wxString source = wxFileName(executable.GetPath(), "Notepad4.ini-default").GetFullPath();
        if (wxFileExists(source)) wxCopyFile(source, path, false);
    }
    if (!wxFileExists(path) || wxFileName(path).GetSize() < 2) {
        const bool newConfiguration = !wxFileExists(path);
        wxFFile output(path, "wb");
        if (output.IsOpened()) {
            const auto initial = newConfiguration ? "[Notepad4]\r\n[wxnotepad]\r\nColorMode=0\r\n" : "[Notepad4]\r\n";
            output.Write(wxString(wxUniChar(0xFEFF)) + initial, wxMBConvUTF16LE());
        }
    }
    return path;
}
wxString ParseOriginalIniString(wxString value, size_t maxUtf16Units) {
    value.Trim().Trim(false);
    if (value.length() >= 2 &&
        ((value.StartsWith("\"") && value.EndsWith("\"")) || (value.StartsWith("'") && value.EndsWith("'"))))
        value = value.Mid(1, value.length() - 2);
    // IniGetString's original WCHAR buffers reserve one UTF-16 unit for NUL.
    return Utf16::Prefix(value, maxUtf16Units);
}
void ReadSchemeTabs(const IniDocument& document, OriginalSettings& values) {
    for (size_t index = 0; index < values.indentation.schemeTabs.size(); ++index) {
        const auto language = static_cast<SyntaxLanguage>(index);
        if (SyntaxSettingsLanguage(language) != language) continue;
        const auto* section = SyntaxSettingsSection(language);
        auto& tabs = values.indentation.schemeTabs[index];
        tabs.tabWidth =
            std::clamp(document.ReadInt("TabWidth", tabs.tabWidth, section), 1, OriginalSettingLimits::MaxTabWidth);
        tabs.indentWidth = std::clamp(document.ReadInt("IndentWidth", tabs.indentWidth, section), 0,
                                      OriginalSettingLimits::MaxTabWidth);
        tabs.tabsAsSpaces = document.ReadInt("TabsAsSpaces", tabs.tabsAsSpaces, section) != 0;
        tabs.useGlobal = document.ReadInt("UseGlobalTabSettings", tabs.useGlobal, section) != 0;
    }
}
void ReadSchemeExtensions(const IniDocument& document, OriginalSettings& values) {
    for (const auto& scheme : SyntaxCatalog()) {
        if (SyntaxSettingsLanguage(scheme.language) != scheme.language) continue;
        if (const auto extension = document.FindValue(SyntaxSettingsSection(scheme.language), "File Extensions");
            extension && !extension->empty())
            values.schemeExtensions[scheme.language] = *extension;
    }
}
} // namespace

SettingsStore::SettingsStore() : SettingsStore(ConfigurationPath()) {
}

int SettingsStore::OriginalRunCommandWidth(int screenWidth, int screenHeight) const {
    const auto section = wxString::Format("Window Position %dx%d", screenWidth, screenHeight);
    const int matching = document_.ReadInt("RunDlgSizeX", 0, section);
    if (matching > 0) return matching;
    // Imported Windows monitor dimensions may not exist on the current desktop.
    // Reuse the first saved original width without creating a new monitor schema.
    for (const auto& name : document_.SectionNames()) {
        if (!name.StartsWith("Window Position ")) continue;
        const int width = document_.ReadInt("RunDlgSizeX", 0, name);
        if (width > 0) return width;
    }
    return 0;
}

SettingsStore::SettingsStore(const wxString& path) : document_(path) {
    const OriginalSettings defaults;
    const bool loaded = document_.Load();
    values.saveSettings = document_.ReadBool("SaveSettings", defaults.saveSettings);
    values.autoSave.flags = document_.ReadInt("AutoSaveOption", defaults.autoSave.flags);
    values.autoSave.periodMilliseconds =
        static_cast<uint32_t>(document_.ReadInt("AutoSavePeriod", defaults.autoSave.periodMilliseconds));
    values.saveBeforeRunningTools = document_.ReadBool("SaveBeforeRunningTools", defaults.saveBeforeRunningTools);
    const auto openWith = document_.ReadString("OpenWithDir", {});
    if (!openWith.empty()) values.openWithDirectory = RecentFiles::ExpandPath(openWith);
    const auto favorites = document_.ReadString("Favorites", {});
    if (!favorites.empty()) values.favoritesDirectory = RecentFiles::ExpandPath(ExpandWindowsEnvironment(favorites));
    values.runCommandWidthDIP = std::max(0, document_.ReadInt("RunDlgSizeX", defaults.runCommandWidthDIP, "wxnotepad"));
    auto& print = values.printing;
    print.header = static_cast<PrintHeader>(
        std::clamp(document_.ReadInt("PrintHeader", std::to_underlying(print.header)),
                   std::to_underlying(PrintHeader::FilenameAndDateTime), std::to_underlying(PrintHeader::Blank)));
    print.footer = static_cast<PrintFooter>(
        std::clamp(document_.ReadInt("PrintFooter", std::to_underlying(print.footer)),
                   std::to_underlying(PrintFooter::PageNumber), std::to_underlying(PrintFooter::Blank)));
    print.colour = static_cast<Scintilla::PrintOption>(std::clamp(
        document_.ReadInt("PrintColorMode", std::to_underlying(print.colour)),
        std::to_underlying(Scintilla::PrintOption::Normal), std::to_underlying(Scintilla::PrintOption::ScreenColours)));
    print.zoom =
        std::clamp(document_.ReadInt("PrintZoom", print.zoom), Scintilla::MinZoomLevel, Scintilla::MaxZoomLevel);
    for (size_t index = 0; index < PrintMarginKeys.size(); ++index)
        print.margins[index] = std::max(document_.ReadInt(PrintMarginKeys[index], print.margins[index]), -1);
    values.uiLanguage = UILanguage::Normalize(document_.ReadInt("UILanguage", defaults.uiLanguage, "Settings2"));
    values.reuseWindow = document_.ReadBool("ReuseWindow", defaults.reuseWindow, "Settings2");
    values.singleFileInstance = document_.ReadBool("SingleFileInstance", defaults.singleFileInstance, "Settings2");
    values.stickyWindowPosition = document_.ReadBool("StickyWindowPosition", false, "Settings2");
    values.multiFileArg = document_.ReadBool("MultiFileArg", defaults.multiFileArg, "Settings2");
    if (const auto value = document_.FindValue("DefaultDirectory", "Settings2"))
        values.defaultDirectory = ParseOriginalIniString(*value, OriginalSettingLimits::DirectoryPathUtf16Units);
    values.readOnlyMode = document_.ReadBool("ReadOnlyMode", defaults.readOnlyMode, "Settings2");
    const int recent = document_.ReadInt("SaveRecentFiles", RecentFiles::MinimumCapacity << 1);
    values.saveRecentFiles = (recent & 1) != 0;
    values.maxRecentFiles = std::max(recent >> 1, RecentFiles::MinimumCapacity);
    recentFileCapacity_ = values.maxRecentFiles;
    values.relativeFileMRU = document_.ReadBool("RelativeFileMRU", true, "Settings2");
    values.portableMyDocs = document_.ReadBool("PortableMyDocs", values.relativeFileMRU, "Settings2");
    if (values.saveRecentFiles) values.recentFiles = ReadRecentFiles();
    values.showMenu = document_.ReadBool("ShowMenu", defaults.showMenu);
    values.showToolbar = document_.ReadBool("ShowToolbar", defaults.showToolbar);
    values.alwaysOnTop = document_.ReadBool("AlwaysOnTop", defaults.alwaysOnTop);
    values.minimizeToTray = document_.ReadBool("MinimizeToTray", defaults.minimizeToTray);
    values.transparentMode = static_cast<TransparentMode>(
        document_.ReadInt("TransparentMode", std::to_underlying(defaults.transparentMode)));
    const int opacity = document_.ReadInt("OpacityLevel", defaults.opacityLevel, "Settings2");
    values.opacityLevel = opacity >= 0 && opacity <= 100 ? opacity : defaults.opacityLevel;
    values.autoScaleToolbar = document_.ReadInt("AutoScaleToolbar", defaults.autoScaleToolbar);
    values.toolbarButtons = document_.ReadString("ToolbarButtons", defaults.toolbarButtons);
    values.toolbarImage = document_.ReadString("ToolbarImage", {}, "Settings2");
    values.showStatusbar = document_.ReadBool("ShowStatusbar", defaults.showStatusbar);
    values.fullScreenMode = document_.ReadInt("FullScreenMode", defaults.fullScreenMode);
    values.escapeFunction = static_cast<EscapeFunction>(
        std::clamp(document_.ReadInt("EscFunction", std::to_underlying(defaults.escapeFunction)),
                   std::to_underlying(EscapeFunction::None), std::to_underlying(EscapeFunction::Exit)));
    values.pathNameFormat = static_cast<TitlePathNameFormat>(std::clamp(
        document_.ReadInt("PathNameFormat", std::to_underlying(defaults.pathNameFormat)),
        std::to_underlying(TitlePathNameFormat::NameOnly), std::to_underlying(TitlePathNameFormat::FullPath)));
    values.wordWrap = document_.ReadBool("WordWrap", defaults.wordWrap);
    values.wordWrapMode =
        std::clamp(document_.ReadInt("WordWrapMode", defaults.wordWrapMode), std::to_underlying(Scintilla::Wrap::Word),
                   std::to_underlying(Scintilla::Wrap::Auto));
    values.wordWrapIndent = static_cast<WrapContinuationIndent>(std::clamp(
        document_.ReadInt("WordWrapIndent", std::to_underlying(defaults.wordWrapIndent)),
        std::to_underlying(WrapContinuationIndent::None), std::to_underlying(WrapContinuationIndent::DeepIndent)));
    values.wordWrapSelectSubLine = document_.ReadBool("WordWrapSelectSubLine", defaults.wordWrapSelectSubLine);
    values.endAtLastLine = std::clamp(document_.ReadInt("EndAtLastLine", defaults.endAtLastLine), 0, 4);
    values.autoShrinkScrollWidth =
        document_.ReadBool("AutoShrinkScrollWidth", defaults.autoShrinkScrollWidth, "wxnotepad");
    values.showLineNumbers = document_.ReadBool("ShowLineNumbers", defaults.showLineNumbers);
    values.showBookmarkMargin = document_.ReadBool("ShowBookmarkMargin", defaults.showBookmarkMargin);
    values.changeHistoryMarker = document_.ReadInt("ChangeHistoryMarker", defaults.changeHistoryMarker);
    values.matchBraces = document_.ReadBool("MatchBraces", defaults.matchBraces);
    values.showCodeFolding = document_.ReadBool("ShowCodeFolding", defaults.showCodeFolding);
    values.highlightCurrentBlock = document_.ReadBool("HighlightCurrentBlock", defaults.highlightCurrentBlock);
    values.viewWhiteSpace = document_.ReadBool("ViewWhiteSpace", defaults.viewWhiteSpace);
    values.showIndentGuides = document_.ReadBool("ShowIndentGuides", defaults.showIndentGuides);
    values.simpleIndentGuides = document_.ReadBool("SimpleIndentGuides", defaults.simpleIndentGuides, "Settings2");
    values.viewEOLs = document_.ReadBool("ViewEOLs", defaults.viewEOLs);
    values.showUnicodeControlCharacter =
        document_.ReadBool("ShowUnicodeControlCharacter", defaults.showUnicodeControlCharacter);
    const int callTipMode = document_.ReadInt("ShowCallTip", std::to_underlying(defaults.showCallTip));
    if (callTipMode >= std::to_underlying(ColorCallTipMode::Off) &&
        callTipMode <= std::to_underlying(ColorCallTipMode::ABGR))
        values.showCallTip = static_cast<ColorCallTipMode>(callTipMode);
    values.showWordWrapSymbols = document_.ReadBool("ShowWordWrapSymbols", defaults.showWordWrapSymbols);
    const int wrapSymbols = std::clamp(document_.ReadInt("WordWrapSymbols", defaults.wordWrapSymbols), 0, 32);
    values.wordWrapSymbols = std::min(wrapSymbols % 10, 2) + (wrapSymbols / 10) * 10;
    values.autoSelect = document_.ReadBool("AutoSelect", defaults.autoSelect, "Styles");
    values.defaultScheme = document_.ReadInt("DefaultScheme", defaults.defaultScheme, "Styles");
    values.favoriteSchemes = document_.ReadString("FavoriteSchemes", {}, "Styles");
    values.noCgiGuess = document_.ReadBool("NoCGIGuess", defaults.noCgiGuess, "Settings2");
    values.noHtmlGuess = document_.ReadBool("NoHTMLGuess", defaults.noHtmlGuess, "Settings2");
    values.noAutoDetection = document_.ReadBool("NoAutoDetection", defaults.noAutoDetection, "Settings2");
    values.fixLineEndings = document_.ReadBool("FixLineEndings", defaults.fixLineEndings);
    values.fixTrailingBlanks = document_.ReadBool("FixTrailingBlanks", defaults.fixTrailingBlanks);
    values.fileWatching.mode = static_cast<FileWatchingMode>(
        std::clamp(document_.ReadInt("FileWatchingMode", std::to_underlying(defaults.fileWatching.mode)),
                   std::to_underlying(FileWatchingMode::None), std::to_underlying(FileWatchingMode::AutoReload)));
    values.fileWatching.checkInterval =
        document_.ReadInt("FileCheckInterval", defaults.fileWatching.checkInterval, "Settings2");
    values.fileWatching.autoReloadDelay =
        document_.ReadInt("AutoReloadTimeout", defaults.fileWatching.autoReloadDelay, "Settings2");
    values.fileWatching.flags = document_.ReadInt("FileWatchingOption", defaults.fileWatching.flags);
    values.fileWatching.resetOnNewFile = document_.ReadBool("ResetFileWatching", defaults.fileWatching.resetOnNewFile);
    values.encoding.defaultEncoding =
        NormalizeEncodingSetting(document_.ReadInt("DefaultEncoding", defaults.encoding.defaultEncoding));
    values.encoding.skipUnicodeDetection =
        document_.ReadBool("SkipUnicodeDetection", defaults.encoding.skipUnicodeDetection);
    values.encoding.loadANSIasUTF8 = document_.ReadBool("LoadANSIasUTF8", defaults.encoding.loadANSIasUTF8);
    values.encoding.loadASCIIasUTF8 = document_.ReadBool("LoadASCIIasUTF8", defaults.encoding.loadASCIIasUTF8);
    values.encoding.loadNFOasOEM = document_.ReadBool("LoadNFOasOEM", defaults.encoding.loadNFOasOEM);
    values.encoding.noEncodingTags = document_.ReadBool("NoEncodingTags", defaults.encoding.noEncodingTags);
    values.encoding.noFileVariables =
        document_.ReadBool("NoFileVariables", defaults.encoding.noFileVariables, "Settings2");
    values.zoomLevel = std::clamp(document_.ReadInt("ZoomLevel", defaults.zoomLevel), Scintilla::MinZoomLevel,
                                  Scintilla::MaxZoomLevel);
    values.renderingTechnology = std::clamp(document_.ReadInt("RenderingTechnology", defaults.renderingTechnology),
                                            std::to_underlying(Scintilla::Technology::Default),
                                            std::to_underlying(Scintilla::Technology::DirectWrite1));
    values.bidirectional = static_cast<Scintilla::Bidirectional>(std::clamp(
        document_.ReadInt("Bidirectional", std::to_underlying(defaults.bidirectional)),
        std::to_underlying(Scintilla::Bidirectional::Disabled), std::to_underlying(Scintilla::Bidirectional::R2L)));
    values.fontQuality = std::clamp(document_.ReadInt("FontQuality", defaults.fontQuality),
                                    std::to_underlying(Scintilla::FontQuality::QualityDefault),
                                    std::to_underlying(Scintilla::FontQuality::QualityLcdOptimized));
    values.useInlineIME = document_.ReadBool("UseInlineIME", defaults.useInlineIME);
#ifdef __WXMSW__
    values.editLayoutRTL = document_.ReadBool("EditLayoutRTL", defaults.editLayoutRTL);
#endif
    values.windowLayoutRTL = document_.ReadBool("WindowLayoutRTL", defaults.windowLayoutRTL);
    int caretStyle = document_.ReadInt("CaretStyle", defaults.caret.lineWidth);
    values.caret.blockAfterSelection = caretStyle >= 100;
    caretStyle %= 100;
    values.caret.overstrikeBlock = caretStyle >= 10;
    values.caret.lineWidth = std::clamp(caretStyle % 10, 0, 3);
    values.caret.blinkPeriod = document_.ReadInt("CaretBlinkPeriod", defaults.caret.blinkPeriod);
    const int currentLine = document_.ReadInt("HighlightCurrentLine", defaults.highlightCurrentLine);
    values.highlightCurrentLine = std::clamp(currentLine % 10, 0, 2) + (currentLine >= 10 ? 10 : 0);
    values.longLinesLimit = std::clamp(document_.ReadInt("LongLinesLimit", defaults.longLinesLimit), 0,
                                       OriginalSettingLimits::MaxLongLineColumn);
    values.markLongLines = document_.ReadBool("MarkLongLines", defaults.markLongLines);
    values.longLineMode = std::clamp(document_.ReadInt("LongLineMode", defaults.longLineMode), 1, 2);
    values.selectOption = document_.ReadInt("SelectOption", defaults.selectOption);
    auto& completion = values.completion;
    const auto& defaultCompletion = defaults.completion;
    completion.completeOption = document_.ReadInt("AutoCompleteOption", defaultCompletion.completeOption);
    const int scopes = document_.ReadInt("AutoCompleteScope", WordCompletionLimits::DefaultScopes);
    completion.completeScope = scopes & WordCompletionLimits::ScopeMask;
    completion.scanWordScope = scopes >> WordCompletionLimits::ScanScopeShift;
    completion.scanWordsTimeout =
        std::max(document_.ReadInt("AutoCScanWordsTimeout", defaultCompletion.scanWordsTimeout),
                 WordCompletionLimits::MinScanTimeoutMs);
    completion.ignoreCase = document_.ReadBool("AutoCIgnoreCase", defaultCompletion.ignoreCase);
    completion.latexInputMethod = document_.ReadBool("LaTeXInputMethod", defaultCompletion.latexInputMethod);
    completion.visibleItemCount =
        std::max(document_.ReadInt("AutoCVisibleItemCount", defaultCompletion.visibleItemCount),
                 WordCompletionLimits::MinVisibleRows);
    completion.minWordLength = std::max(document_.ReadInt("AutoCMinWordLength", defaultCompletion.minWordLength),
                                        WordCompletionLimits::MinWordLength);
    completion.minNumberLength = std::max(document_.ReadInt("AutoCMinNumberLength", defaultCompletion.minNumberLength),
                                          WordCompletionLimits::MinNumberLength);
    completion.fillUpMask = document_.ReadInt("AutoCFillUpMask", defaultCompletion.fillUpMask);
    const auto punctuation = document_.ReadString("AutoCFillUpPunctuation", defaultCompletion.fillUpPunctuation)
                                 .Left(WordCompletionLimits::MaxPunctuationCharacters);
    completion.fillUpPunctuation.clear();
    for (const wxUniChar ch : punctuation)
        if (ch.GetValue() < 128 && std::ispunct(static_cast<unsigned char>(ch.GetValue())))
            completion.fillUpPunctuation += ch;
    values.autoInsertMask = document_.ReadInt("AutoInsertMask", defaults.autoInsertMask);
    values.asmLineCommentChar = static_cast<AsmLineCommentChar>(
        std::clamp(document_.ReadInt("AsmLineCommentChar", std::to_underlying(defaults.asmLineCommentChar)),
                   std::to_underlying(AsmLineCommentChar::Semicolon), std::to_underlying(AsmLineCommentChar::At)));
    values.markOccurrences = document_.ReadInt("MarkOccurrences", defaults.markOccurrences);
    values.saveFindReplace = document_.ReadBool("SaveFindReplace", defaults.saveFindReplace);
    values.findReplaceOption = document_.ReadInt("FindReplaceOption", defaults.findReplaceOption);
    const int findOpacity = document_.ReadInt("FindReplaceOpacityLevel", defaults.findReplaceOpacityLevel, "Settings2");
    values.findReplaceOpacityLevel =
        findOpacity >= 0 && findOpacity <= 100 ? findOpacity : defaults.findReplaceOpacityLevel;
    if (values.saveFindReplace) {
        values.findReplaceFlag = document_.ReadInt("FindReplaceFlag", defaults.findReplaceFlag);
        values.recentFind = document_.ReadHistory("Recent Find", SearchLimits::HistoryEntries);
        values.recentReplace = document_.ReadHistory("Recent Replace", SearchLimits::HistoryEntries);
    }
    values.lineSelection = document_.ReadInt("LineSelection", defaults.lineSelection);
    values.defaultEOLMode = std::clamp(document_.ReadInt("DefaultEOLMode", defaults.defaultEOLMode), 0, 2);
    values.warnLineEndings = document_.ReadBool("WarnLineEndings", defaults.warnLineEndings);
    values.indentation.globalTabs.tabWidth = std::clamp(
        document_.ReadInt("TabWidth", defaults.indentation.globalTabs.tabWidth), 1, OriginalSettingLimits::MaxTabWidth);
    values.indentation.globalTabs.indentWidth =
        std::clamp(document_.ReadInt("IndentWidth", defaults.indentation.globalTabs.indentWidth), 0,
                   OriginalSettingLimits::MaxTabWidth);
    values.indentation.globalTabs.tabsAsSpaces =
        document_.ReadBool("TabsAsSpaces", defaults.indentation.globalTabs.tabsAsSpaces);
    values.indentation.tabIndents = document_.ReadBool("TabIndents", defaults.indentation.tabIndents);
    values.indentation.autoIndent = document_.ReadBool("AutoIndent", defaults.indentation.autoIndent);
    values.indentation.detectIndentation =
        document_.ReadBool("DetectIndentation", defaults.indentation.detectIndentation);
    values.indentation.backspaceUnindents =
        static_cast<uint8_t>(document_.ReadInt("BackspaceUnindents", defaults.indentation.backspaceUnindents));
    values.dateTimeShort = ReadDateTimeFormat("DateTimeShort");
    values.dateTimeLong = ReadDateTimeFormat("DateTimeLong");
    ReadSchemeTabs(document_, values);
    const auto theme = static_cast<StyleTheme>(std::clamp(document_.ReadInt("StyleTheme", 0, "Styles"), 0, 1));
    values.fonts = LoadStyleProfile(theme);
    const int legacyMode = wxFileExists(path) ? (theme == StyleTheme::Dark ? 2 : 1) : 0;
    values.colorMode =
        static_cast<ColorMode>(std::clamp(document_.ReadInt("ColorMode", legacyMode, "wxnotepad"), 0, 2));
    loadedFonts_ = values.fonts;
    ReadSchemeExtensions(document_, values);
    loadedExtensions_ = values.schemeExtensions;
    if (loaded) savedValues_ = values;
}

void SettingsStore::WriteExtensions() {
    for (const auto& scheme : SyntaxCatalog()) {
        if (SyntaxSettingsLanguage(scheme.language) != scheme.language) continue;
        const auto value = SyntaxExtensionsFor(scheme.language, values.schemeExtensions);
        if (value != SyntaxExtensionsFor(scheme.language, loadedExtensions_))
            document_.WriteString(SyntaxSettingsSection(scheme.language), value, SyntaxExtensionsFor(scheme.language),
                                  "File Extensions");
    }
}

wxString SettingsStore::DarkProfilePath() const {
    return wxFileName(wxFileName(document_.Path()).GetPath(), "Notepad4 DarkTheme.ini").GetFullPath();
}

FontSettings SettingsStore::LoadStyleProfile(StyleTheme theme) const {
    return StyleProfileIO::Load(theme == StyleTheme::Dark ? DarkProfilePath() : Path(), theme, values.fonts);
}

FontSettings SettingsStore::ResetStyles() {
    return values.fonts.theme == StyleTheme::Dark ? LoadStyleProfile(StyleTheme::Dark) : FontSettings{};
}

bool SettingsStore::ImportStyles(const wxString& path) {
    return StyleProfileIO::Import(path, values.fonts, values.schemeExtensions);
}

bool SettingsStore::ExportStyles(const wxString& path) {
    return StyleProfileIO::Export(path, values.fonts, values.schemeExtensions);
}

bool SettingsStore::SaveStyleProfile() {
    if (values.fonts == loadedFonts_) return true;
    if (values.fonts.theme == StyleTheme::Default) {
        StyleProfileIO::WriteChanges(document_, values.fonts, loadedFonts_);
        return true;
    }
    IniDocument profile(DarkProfilePath());
    if (!profile.Load(wxString::FromUTF8(OriginalDarkProfile()))) return false;
    StyleProfileIO::WriteChanges(profile, values.fonts, loadedFonts_);
    return profile.Save();
}

bool SettingsStore::SwitchStyleTheme(StyleTheme theme) {
    if (theme == values.fonts.theme) return true;
    // Style_OnStyleThemeChanged saves all dirty styles before changing identity,
    // including when the ordinary SaveSettings option is disabled.
    bool saved = true;
    if (values.fonts != loadedFonts_ || values.schemeExtensions != loadedExtensions_) {
        // SaveSettingsNow(true, true) calls Style_Save only. Ordinary view/tool
        // preferences remain unsaved when Save Settings On Exit is disabled.
        const wxLogNull noGuiLog;
        saved = (!wxFileExists(document_.Path()) || wxIsWritable(document_.Path())) && document_.Load();
        if (saved) {
            document_.WriteInt("StyleTheme", std::to_underlying(values.fonts.theme), 0, "Styles");
            document_.WriteInt("DefaultScheme", values.defaultScheme, 0, "Styles");
            document_.WriteBool("AutoSelect", values.autoSelect, true, "Styles");
            document_.WriteString("FavoriteSchemes", values.favoriteSchemes, {}, "Styles");
            WriteExtensions();
            saved = SaveStyleProfile() && document_.Save();
        }
    }
    // The original still changes theme after reporting a style-save failure.
    values.fonts = LoadStyleProfile(theme);
    loadedFonts_ = values.fonts;
    if (saved) loadedExtensions_ = values.schemeExtensions;
    return saved;
}

wxString SettingsStore::ReadDateTimeFormat(const wxString& key) const {
    const auto value = document_.FindValue(key, "Settings2", IniDocument::KeyCase::Insensitive);
    constexpr size_t MaxDateTimeFormatUtf16Units = 255;
    return value ? ParseOriginalIniString(*value, MaxDateTimeFormatUtf16Units) : wxString{};
}

wxString SettingsStore::TimestampTemplate() {
    constexpr size_t TemplateUtf16Capacity = 256;
#ifdef __WXMSW__
    std::array<wchar_t, TemplateUtf16Capacity> value{};
    GetPrivateProfileStringW(L"Settings2", L"TimeStamp", DefaultTimestampTemplate, value.data(),
                             static_cast<DWORD>(value.size()), document_.Path().wc_str());
    return wxString(value.data());
#else
    const wxLogNull noGuiLog;
    if (!document_.Load()) return DefaultTimestampTemplate;
    const auto value = document_.FindValue("TimeStamp", "Settings2", IniDocument::KeyCase::Insensitive);
    return value ? ParseOriginalIniString(*value, TemplateUtf16Capacity - 1) : wxString(DefaultTimestampTemplate);
#endif
}

wxString SettingsStore::SelectionActionTemplate(SelectionAction action) {
    constexpr std::array keys{"GoogleSearchUrl", "BingSearchUrl", "WikiSearchUrl", "CustomAction1", "CustomAction2"};
    const wxString key(keys[std::to_underlying(action)]);
    // EditSelectionAction reads these fields at invocation, using WCHAR[MAX_PATH * 2].
    constexpr size_t TemplateUtf16Capacity = 520;
#ifdef __WXMSW__
    std::array<wchar_t, TemplateUtf16Capacity> value{};
    GetPrivateProfileStringW(L"Settings2", key.wc_str(), L"", value.data(), static_cast<DWORD>(value.size()),
                             document_.Path().wc_str());
    return wxString(value.data());
#else
    const wxLogNull noGuiLog;
    if (!document_.Load()) return {};
    const auto value = document_.FindValue(key, "Settings2", IniDocument::KeyCase::Insensitive);
    return value ? ParseOriginalIniString(*value, TemplateUtf16Capacity - 1) : wxString{};
#endif
}

std::vector<wxString> SettingsStore::ReadRecentFiles() const {
    auto history = document_.ReadHistory("Recent Files", recentFileCapacity_, true);
    for (auto& path : history)
        path = RecentFiles::ExpandPath(path);
    return history;
}

void SettingsStore::WriteRecentFiles(const std::vector<wxString>& history) {
    std::vector<wxString> portable;
    portable.reserve(history.size());
    for (const auto& path : history)
        portable.push_back(RecentFiles::PortablePath(path, values.relativeFileMRU, values.portableMyDocs));
    document_.ReplaceHistorySection("Recent Files", portable);
}

void SettingsStore::AddRecentFile(const wxString& path) {
    RecentFiles::Add(values.recentFiles, path, recentFileCapacity_);
}

void SettingsStore::ClearRecentFiles(const wxString& currentPath) {
    values.recentFiles.clear();
    if (values.saveRecentFiles && document_.Load()) {
        WriteRecentFiles({});
        if (document_.Save() && savedValues_) savedValues_->recentFiles.clear();
    }
    AddRecentFile(currentPath);
}

void SettingsStore::ClearSearchHistory(bool replacement) {
    (replacement ? values.recentReplace : values.recentFind).clear();
    // Original MRUList::Empty(bSaveFindReplace) removes just this section
    // immediately, independently of ordinary preference/exit saving.
    if (values.saveFindReplace && document_.Load()) {
        document_.ReplaceHistorySection(replacement ? "Recent Replace" : "Recent Find", {});
        if (document_.Save() && savedValues_)
            (replacement ? savedValues_->recentReplace : savedValues_->recentFind).clear();
    }
}

void SettingsStore::RemoveRecentFile(size_t index) {
    if (index >= values.recentFiles.size()) return;
    const wxString removed = values.recentFiles[index];
    if (document_.Load()) {
        auto stored = ReadRecentFiles();
        std::erase_if(stored, [&removed](const auto& path) { return RecentFiles::Equal(path, removed); });
        WriteRecentFiles(stored);
        document_.Save();
    }
    values.recentFiles.erase(values.recentFiles.begin() + static_cast<std::ptrdiff_t>(index));
}

void SettingsStore::WriteHistory(const wxString& sectionName, const std::vector<wxString>& history) {
    if (history.empty()) return;
    auto merged = document_.ReadHistory(sectionName, SearchLimits::HistoryEntries);
    for (auto item = history.rbegin(); item != history.rend(); ++item) {
        std::erase(merged, *item);
        merged.insert(merged.begin(), *item);
    }
    if (merged.size() > SearchLimits::HistoryEntries) merged.resize(SearchLimits::HistoryEntries);
    document_.ReplaceHistorySection(sectionName, merged);
}

bool SettingsStore::WritePreferences(const OriginalSettings& defaults) {
    if (!values.stickyWindowPosition) {
        WriteWindowPosition();
        WriteFindReplacePositions();
    } else if (windowPosition_ && windowPosition_->coordinates) {
        // Original SaveSettings rebuilds Settings without the generic monitor
        // hint while sticky is active; the resolution record stays fixed.
        document_.WriteString("WindowPosX", {}, {});
        document_.WriteString("WindowPosY", {}, {});
    }
    if (!SaveStyleProfile()) return false;
    WriteExtensions();
    document_.WriteInt("StyleTheme", std::to_underlying(values.fonts.theme), 0, "Styles");
    document_.WriteString("ColorMode", wxString::Format("%d", std::to_underlying(values.colorMode)), {}, "wxnotepad",
                          true);
    document_.WriteInt("AutoSaveOption", values.autoSave.flags, defaults.autoSave.flags);
    document_.WriteInt("AutoSavePeriod", static_cast<int32_t>(values.autoSave.periodMilliseconds),
                       defaults.autoSave.periodMilliseconds);
    document_.WriteBool("SaveBeforeRunningTools", values.saveBeforeRunningTools, defaults.saveBeforeRunningTools);
    document_.WriteString("OpenWithDir",
                          values.openWithDirectory.empty()
                              ? wxString{}
                              : RecentFiles::PortablePath(values.openWithDirectory, true, values.portableMyDocs,
                                                          RecentFiles::PathKind::Directory),
                          {});
    document_.WriteInt("RunDlgSizeX", values.runCommandWidthDIP, defaults.runCommandWidthDIP, "wxnotepad");
    document_.WriteString("Favorites",
                          values.favoritesDirectory.empty()
                              ? wxString{}
                              : RecentFiles::PortablePath(values.favoritesDirectory, true, values.portableMyDocs,
                                                          RecentFiles::PathKind::Directory),
                          {});
    const auto& print = values.printing;
    const auto& defaultPrint = defaults.printing;
    document_.WriteInt("PrintHeader", std::to_underlying(print.header), std::to_underlying(defaultPrint.header));
    document_.WriteInt("PrintFooter", std::to_underlying(print.footer), std::to_underlying(defaultPrint.footer));
    document_.WriteInt("PrintColorMode", std::to_underlying(print.colour), std::to_underlying(defaultPrint.colour));
    document_.WriteInt("PrintZoom", print.zoom, defaultPrint.zoom);
    for (size_t index = 0; index < PrintMarginKeys.size(); ++index)
        document_.WriteInt(PrintMarginKeys[index], print.margins[index], defaultPrint.margins[index]);
    document_.WriteInt("SaveRecentFiles",
                       static_cast<int>((static_cast<unsigned>(values.maxRecentFiles) << 1) |
                                        static_cast<unsigned>(values.saveRecentFiles)),
                       RecentFiles::MinimumCapacity << 1);
    document_.WriteBool("ShowMenu", values.showMenu, defaults.showMenu);
    document_.WriteBool("ShowToolbar", values.showToolbar, defaults.showToolbar);
    document_.WriteBool("AlwaysOnTop", values.alwaysOnTop, defaults.alwaysOnTop);
    document_.WriteBool("MinimizeToTray", values.minimizeToTray, defaults.minimizeToTray);
    document_.WriteInt("TransparentMode", std::to_underlying(values.transparentMode),
                       std::to_underlying(defaults.transparentMode));
    // Original OpacityLevel is a Settings2 load-only setting. Preserve its
    // literal stored value, including an invalid value using the default at runtime.
    document_.WriteInt("AutoScaleToolbar", values.autoScaleToolbar, defaults.autoScaleToolbar);
    document_.WriteString("ToolbarButtons", values.toolbarButtons, defaults.toolbarButtons);
    document_.WriteBool("ShowStatusbar", values.showStatusbar, defaults.showStatusbar);
    document_.WriteInt("FullScreenMode", values.fullScreenMode, defaults.fullScreenMode);
    document_.WriteInt("EscFunction", std::to_underlying(values.escapeFunction),
                       std::to_underlying(defaults.escapeFunction));
    document_.WriteInt("PathNameFormat", std::to_underlying(values.pathNameFormat),
                       std::to_underlying(defaults.pathNameFormat));
    document_.WriteBool("WordWrap", values.wordWrap, defaults.wordWrap);
    document_.WriteInt("WordWrapMode", values.wordWrapMode, defaults.wordWrapMode);
    document_.WriteInt("WordWrapIndent", std::to_underlying(values.wordWrapIndent),
                       std::to_underlying(defaults.wordWrapIndent));
    document_.WriteBool("WordWrapSelectSubLine", values.wordWrapSelectSubLine, defaults.wordWrapSelectSubLine);
    document_.WriteInt("EndAtLastLine", values.endAtLastLine, defaults.endAtLastLine);
    document_.WriteBool("AutoShrinkScrollWidth", values.autoShrinkScrollWidth, defaults.autoShrinkScrollWidth,
                        "wxnotepad");
    document_.WriteBool("ShowLineNumbers", values.showLineNumbers, defaults.showLineNumbers);
    document_.WriteBool("ShowBookmarkMargin", values.showBookmarkMargin, defaults.showBookmarkMargin);
    document_.WriteInt("ChangeHistoryMarker", values.changeHistoryMarker, defaults.changeHistoryMarker);
    document_.WriteBool("MatchBraces", values.matchBraces, defaults.matchBraces);
    document_.WriteBool("ShowCodeFolding", values.showCodeFolding, defaults.showCodeFolding);
    document_.WriteBool("HighlightCurrentBlock", values.highlightCurrentBlock, defaults.highlightCurrentBlock);
    document_.WriteBool("ViewWhiteSpace", values.viewWhiteSpace, defaults.viewWhiteSpace);
    document_.WriteBool("ShowIndentGuides", values.showIndentGuides, defaults.showIndentGuides);
    document_.WriteBool("ViewEOLs", values.viewEOLs, defaults.viewEOLs);
    document_.WriteBool("ShowUnicodeControlCharacter", values.showUnicodeControlCharacter,
                        defaults.showUnicodeControlCharacter);
    document_.WriteInt("ShowCallTip", std::to_underlying(values.showCallTip), std::to_underlying(defaults.showCallTip));
    document_.WriteBool("ShowWordWrapSymbols", values.showWordWrapSymbols, defaults.showWordWrapSymbols);
    document_.WriteInt("WordWrapSymbols", values.wordWrapSymbols, defaults.wordWrapSymbols);
    document_.WriteBool("AutoSelect", values.autoSelect, defaults.autoSelect, "Styles");
    document_.WriteInt("DefaultScheme", values.defaultScheme, defaults.defaultScheme, "Styles");
    document_.WriteString("FavoriteSchemes", values.favoriteSchemes, {}, "Styles");
    document_.WriteInt("DefaultEncoding", values.encoding.defaultEncoding, defaults.encoding.defaultEncoding);
    document_.WriteBool("SkipUnicodeDetection", values.encoding.skipUnicodeDetection,
                        defaults.encoding.skipUnicodeDetection);
    document_.WriteBool("LoadANSIasUTF8", values.encoding.loadANSIasUTF8, defaults.encoding.loadANSIasUTF8);
    document_.WriteBool("LoadASCIIasUTF8", values.encoding.loadASCIIasUTF8, defaults.encoding.loadASCIIasUTF8);
    document_.WriteBool("LoadNFOasOEM", values.encoding.loadNFOasOEM, defaults.encoding.loadNFOasOEM);
    document_.WriteBool("NoEncodingTags", values.encoding.noEncodingTags, defaults.encoding.noEncodingTags);
    document_.WriteInt("ZoomLevel", values.zoomLevel, defaults.zoomLevel);
#ifdef __WXMSW__
    document_.WriteInt("RenderingTechnology", values.renderingTechnology, defaults.renderingTechnology);
    document_.WriteInt("FontQuality", values.fontQuality, defaults.fontQuality);
    document_.WriteBool("UseInlineIME", values.useInlineIME, defaults.useInlineIME);
    document_.WriteBool("EditLayoutRTL", values.editLayoutRTL, defaults.editLayoutRTL);
#endif
    document_.WriteInt("Bidirectional", std::to_underlying(values.bidirectional),
                       std::to_underlying(defaults.bidirectional));
    document_.WriteBool("WindowLayoutRTL", values.windowLayoutRTL, defaults.windowLayoutRTL);
    document_.WriteInt("CaretStyle",
                       values.caret.lineWidth + (values.caret.overstrikeBlock ? 10 : 0) +
                           (values.caret.blockAfterSelection ? 100 : 0),
                       defaults.caret.lineWidth);
    document_.WriteInt("CaretBlinkPeriod", values.caret.blinkPeriod, defaults.caret.blinkPeriod);
    document_.WriteInt("HighlightCurrentLine", values.highlightCurrentLine, defaults.highlightCurrentLine);
    document_.WriteInt("LongLinesLimit", values.longLinesLimit, defaults.longLinesLimit);
    document_.WriteBool("MarkLongLines", values.markLongLines, defaults.markLongLines);
    document_.WriteInt("LongLineMode", values.longLineMode, defaults.longLineMode);
    document_.WriteBool("FixLineEndings", values.fixLineEndings, defaults.fixLineEndings);
    document_.WriteBool("FixTrailingBlanks", values.fixTrailingBlanks, defaults.fixTrailingBlanks);
    document_.WriteInt("FileWatchingMode", std::to_underlying(values.fileWatching.mode),
                       std::to_underlying(defaults.fileWatching.mode));
    document_.WriteInt("FileCheckInterval", values.fileWatching.checkInterval, defaults.fileWatching.checkInterval,
                       "Settings2");
    document_.WriteInt("AutoReloadTimeout", values.fileWatching.autoReloadDelay, defaults.fileWatching.autoReloadDelay,
                       "Settings2");
    document_.WriteInt("FileWatchingOption", values.fileWatching.flags, defaults.fileWatching.flags);
    document_.WriteBool("ResetFileWatching", values.fileWatching.resetOnNewFile, defaults.fileWatching.resetOnNewFile);
    document_.WriteInt("SelectOption", values.selectOption, defaults.selectOption);
    const auto& completion = values.completion;
    const auto& defaultCompletion = defaults.completion;
    document_.WriteInt("AutoCompleteOption", completion.completeOption, defaultCompletion.completeOption);
    document_.WriteInt("AutoCompleteScope",
                       completion.completeScope | (completion.scanWordScope << WordCompletionLimits::ScanScopeShift),
                       WordCompletionLimits::DefaultScopes);
    document_.WriteInt("AutoCScanWordsTimeout", completion.scanWordsTimeout, defaultCompletion.scanWordsTimeout);
    document_.WriteBool("AutoCIgnoreCase", completion.ignoreCase, defaultCompletion.ignoreCase);
    document_.WriteBool("LaTeXInputMethod", completion.latexInputMethod, defaultCompletion.latexInputMethod);
    document_.WriteInt("AutoCVisibleItemCount", completion.visibleItemCount, defaultCompletion.visibleItemCount);
    document_.WriteInt("AutoCMinWordLength", completion.minWordLength, defaultCompletion.minWordLength);
    document_.WriteInt("AutoCMinNumberLength", completion.minNumberLength, defaultCompletion.minNumberLength);
    document_.WriteInt("AutoCFillUpMask", completion.fillUpMask, defaultCompletion.fillUpMask);
    document_.WriteString("AutoCFillUpPunctuation", completion.fillUpPunctuation, defaultCompletion.fillUpPunctuation);
    document_.WriteInt("AutoInsertMask", values.autoInsertMask, defaults.autoInsertMask);
    document_.WriteInt("AsmLineCommentChar", std::to_underlying(values.asmLineCommentChar),
                       std::to_underlying(defaults.asmLineCommentChar));
    document_.WriteInt("MarkOccurrences", values.markOccurrences, defaults.markOccurrences);
    document_.WriteBool("SaveFindReplace", values.saveFindReplace, defaults.saveFindReplace);
    document_.WriteInt("FindReplaceOption", values.findReplaceOption, defaults.findReplaceOption);
    // Original FindReplaceOpacityLevel, like OpacityLevel, is Settings2 load-only.
    document_.WriteInt("FindReplaceFlag", values.saveFindReplace ? values.findReplaceFlag : defaults.findReplaceFlag,
                       defaults.findReplaceFlag);
    document_.WriteInt("LineSelection", values.lineSelection, defaults.lineSelection);
    document_.WriteInt("DefaultEOLMode", values.defaultEOLMode, defaults.defaultEOLMode);
    document_.WriteBool("WarnLineEndings", values.warnLineEndings, defaults.warnLineEndings);
    document_.WriteBool("TabsAsSpaces", values.indentation.globalTabs.tabsAsSpaces,
                        defaults.indentation.globalTabs.tabsAsSpaces);
    document_.WriteBool("TabIndents", values.indentation.tabIndents, defaults.indentation.tabIndents);
    document_.WriteBool("AutoIndent", values.indentation.autoIndent, defaults.indentation.autoIndent);
    document_.WriteBool("DetectIndentation", values.indentation.detectIndentation,
                        defaults.indentation.detectIndentation);
    document_.WriteInt("TabWidth", values.indentation.globalTabs.tabWidth, defaults.indentation.globalTabs.tabWidth);
    document_.WriteInt("IndentWidth", values.indentation.globalTabs.indentWidth,
                       defaults.indentation.globalTabs.indentWidth);
    document_.WriteInt("BackspaceUnindents", values.indentation.backspaceUnindents,
                       defaults.indentation.backspaceUnindents);
    for (size_t index = 0; index < values.indentation.schemeTabs.size(); ++index) {
        WriteSchemeTabs(index);
    }
    return true;
}

namespace {
FindReplacePosition ReadFindReplacePosition(const IniDocument& document, const wxString& section) {
    return {{document.ReadInt("FindReplaceDlgPosX", 0, section), document.ReadInt("FindReplaceDlgPosY", 0, section)},
            std::max(0, document.ReadInt("FindReplaceDlgSizeX", 0, section))};
}
} // namespace

bool SettingsStore::HasPendingChanges() const {
    if (savePending_ || !savedValues_ || values.saveSettings != savedValues_->saveSettings) return true;
    if (values.saveFindReplace &&
        (values.recentFind != savedValues_->recentFind || values.recentReplace != savedValues_->recentReplace))
        return true;
    if (values.saveRecentFiles && values.recentFiles != savedValues_->recentFiles) return true;
    // Keep the existing save/error path when runtime preferences did change,
    // even if ordinary preference persistence is currently disabled.
    if (!values.saveSettings) return values != *savedValues_;
    if (values != *savedValues_) {
        // History has its own independent save policy, including explicit F7.
        auto preferences = values;
        preferences.recentFiles = savedValues_->recentFiles;
        preferences.recentFind = savedValues_->recentFind;
        preferences.recentReplace = savedValues_->recentReplace;
        if (preferences != *savedValues_) return true;
    }
    if (values.stickyWindowPosition) return false;
    if (windowPosition_) {
        const auto& current = *windowPosition_;
        const auto saved = LoadWindowPosition(current.screen, current.coordinates);
        if (!saved || saved->normal.GetSize() != current.normal.GetSize() || saved->maximized != current.maximized ||
            (current.coordinates && (saved->normal.GetPosition() != current.normal.GetPosition() ||
                                     LastWindowPosition() != current.normal.GetPosition())))
            return true;
    }
    return std::ranges::any_of(findReplacePositions_, [this](const auto& entry) {
        return entry.second != ReadFindReplacePosition(document_, entry.first);
    });
}

void SettingsStore::RememberSavedValues(bool explicitSave) {
    auto recentFiles = savedValues_ ? std::move(savedValues_->recentFiles) : std::vector<wxString>{};
    auto recentFind = savedValues_ ? std::move(savedValues_->recentFind) : std::vector<wxString>{};
    auto recentReplace = savedValues_ ? std::move(savedValues_->recentReplace) : std::vector<wxString>{};
    savedValues_ = values;
    if (explicitSave || !values.saveRecentFiles) savedValues_->recentFiles = std::move(recentFiles);
    if (explicitSave || !values.saveFindReplace) {
        savedValues_->recentFind = std::move(recentFind);
        savedValues_->recentReplace = std::move(recentReplace);
    }
}

bool SettingsStore::Save(bool explicitSave) {
    // A clean automatic save needs no filesystem access. Explicit saves still
    // read/merge/create the file, and changed saves retain failure/retry handling.
    if (!explicitSave && !HasPendingChanges()) return true;
    savePending_ = true;
    const OriginalSettings defaults;
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    // Merge the implemented fields into the current file, retaining other fields
    // and sections, including settings added by subsequent parity slices.
    if (!document_.Load()) return false;
    document_.WriteBool("SaveSettings", values.saveSettings, defaults.saveSettings);
    if (values.saveSettings || explicitSave) {
        if (!WritePreferences(defaults)) return false;
    }
    // Original SaveAllSettings merges the MRUs on exit independently of
    // SaveSettings. Save Settings Now writes flags but not MRU sections.
    if (!explicitSave && values.saveFindReplace) {
        WriteHistory("Recent Find", values.recentFind);
        WriteHistory("Recent Replace", values.recentReplace);
    }
    // MRUList::MergeSave re-reads disk and adds this process oldest to newest.
    // It saves independently of SaveSettings and leaves stored history alone when disabled.
    if (!explicitSave && values.saveRecentFiles && !values.recentFiles.empty()) {
        auto merged = ReadRecentFiles();
        for (auto item = values.recentFiles.rbegin(); item != values.recentFiles.rend(); ++item)
            RecentFiles::Add(merged, *item, recentFileCapacity_);
        values.recentFiles = std::move(merged);
        WriteRecentFiles(values.recentFiles);
    }
    const bool saved = document_.Save();
    if (saved && (values.saveSettings || explicitSave)) {
        loadedFonts_ = values.fonts;
        loadedExtensions_ = values.schemeExtensions;
    }
    if (saved) {
        RememberSavedValues(explicitSave);
        savePending_ = false;
    }
    return saved;
}

bool SettingsStore::SaveUILanguage(int language) {
    // The language command reports failure itself. Suppress deferred wxLogGui
    // errors from file operations so they cannot add a second modal dialog.
    const wxLogNull noGuiLog;
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    if (!document_.Load()) return false;
    const auto normalized = UILanguage::Normalize(language);
    document_.WriteInt("UILanguage", normalized, -1, "Settings2");
    if (!document_.Save()) return false;
    values.uiLanguage = normalized;
    if (savedValues_) savedValues_->uiLanguage = normalized;
    return true;
}

bool SettingsStore::SaveWindowRouting(bool reuseWindow, bool singleFileInstance) {
    const wxLogNull noGuiLog;
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    if (!document_.Load()) return false;
    const OriginalSettings defaults;
    // Original commands write their own key immediately. An independent window
    // can have changed the other preference since this process loaded its INI.
    if (reuseWindow != values.reuseWindow)
        document_.WriteBool("ReuseWindow", reuseWindow, defaults.reuseWindow, "Settings2");
    if (singleFileInstance != values.singleFileInstance)
        document_.WriteBool("SingleFileInstance", singleFileInstance, defaults.singleFileInstance, "Settings2");
    if (!document_.Save()) return false;
    values.reuseWindow = reuseWindow;
    values.singleFileInstance = singleFileInstance;
    if (savedValues_) {
        savedValues_->reuseWindow = reuseWindow;
        savedValues_->singleFileInstance = singleFileInstance;
    }
    return true;
}

wxPoint SettingsStore::LastWindowPosition() const {
    return {document_.ReadInt("WindowPosX", 0), document_.ReadInt("WindowPosY", 0)};
}

std::optional<WindowPosition> SettingsStore::LoadWindowPosition(wxSize screen, bool coordinates) const {
    const auto section = coordinates ? wxString::Format("Window Position %dx%d", screen.x, screen.y)
                                     : wxString("wxnotepad Wayland Window");
    const int width = document_.ReadInt("WindowSizeX", 0, section);
    const int height = document_.ReadInt("WindowSizeY", 0, section);
    if (width <= 0 || height <= 0) return std::nullopt;
    if (coordinates && (!document_.FindValue("WindowPosX", section) || !document_.FindValue("WindowPosY", section)))
        return std::nullopt;
    return WindowPosition{
        {document_.ReadInt("WindowPosX", 0, section), document_.ReadInt("WindowPosY", 0, section), width, height},
        document_.ReadBool("WindowMaximized", false, section),
        coordinates,
        screen};
}

void SettingsStore::CaptureWindowPosition(const WindowPosition& position) {
    windowPosition_ = position;
}

void SettingsStore::WriteWindowPosition() {
    if (!windowPosition_) return;
    const auto& position = *windowPosition_;
    const auto section = position.coordinates
                             ? wxString::Format("Window Position %dx%d", position.screen.x, position.screen.y)
                             : wxString("wxnotepad Wayland Window");
    if (position.coordinates) {
        document_.WriteString("WindowPosX", wxString::Format("%d", position.normal.x), {}, section, true);
        document_.WriteString("WindowPosY", wxString::Format("%d", position.normal.y), {}, section, true);
        document_.WriteString("WindowPosX", wxString::Format("%d", position.normal.x), {}, "Settings", true);
        document_.WriteString("WindowPosY", wxString::Format("%d", position.normal.y), {}, "Settings", true);
    }
    document_.WriteString("WindowSizeX", wxString::Format("%d", position.normal.width), {}, section, true);
    document_.WriteString("WindowSizeY", wxString::Format("%d", position.normal.height), {}, section, true);
    document_.WriteBool("WindowMaximized", position.maximized, false, section);
}

bool SettingsStore::SaveStickyWindowPosition(bool sticky) {
    const wxLogNull noGuiLog;
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    if (!document_.Load()) return false;
    document_.WriteBool("StickyWindowPosition", sticky, false, "Settings2");
    if (!document_.Save()) return false;
    values.stickyWindowPosition = sticky;
    if (savedValues_) savedValues_->stickyWindowPosition = sticky;
    return true;
}

FindReplacePosition SettingsStore::LoadFindReplacePosition(wxSize screen) const {
    const auto section = wxString::Format("Window Position %dx%d", screen.x, screen.y);
    if (const auto found = findReplacePositions_.find(section); found != findReplacePositions_.end())
        return found->second;
    return ReadFindReplacePosition(document_, section);
}

void SettingsStore::CaptureFindReplacePosition(wxSize screen, const FindReplacePosition& position, bool coordinates) {
    auto saved = position;
    // Wayland can remember size, but must not overwrite portable absolute
    // offsets with compositor-chosen coordinates.
    if (!coordinates) saved.offset = LoadFindReplacePosition(screen).offset;
    findReplacePositions_[wxString::Format("Window Position %dx%d", screen.x, screen.y)] = saved;
}

void SettingsStore::WriteFindReplacePositions() {
    for (const auto& [section, position] : findReplacePositions_) {
        document_.WriteInt("FindReplaceDlgPosX", position.offset.x, 0, section);
        document_.WriteInt("FindReplaceDlgPosY", position.offset.y, 0, section);
        document_.WriteInt("FindReplaceDlgSizeX", position.clientWidthDialogUnits, 0, section);
    }
}

bool SettingsStore::ClearWindowPositionHistory() {
    if (values.stickyWindowPosition) return false;
    const wxLogNull noGuiLog;
    if (!document_.Load()) return false;
    for (const auto& section : document_.SectionNames())
        if (section.Lower().StartsWith("window position") || section == "wxnotepad Wayland Window")
            document_.ReplaceHistorySection(section, {});
    // Run's port-specific DIP width is outside the shared original resolution records.
    document_.WriteInt("RunDlgSizeX", 0, 0, "wxnotepad");
    if (!document_.Save()) return false;
    values.runCommandWidthDIP = 0;
    windowPosition_.reset();
    findReplacePositions_.clear();
    return true;
}

int SettingsStore::MessageSuppression(const wxString& key) {
    if (!document_.Load()) return 0;
    return document_.ReadInt(key, 0, "Suppressed Messages");
}

bool SettingsStore::SuppressMessage(const wxString& key) {
    if (!document_.Load()) return false;
    document_.WriteInt(key, 1, 0, "Suppressed Messages");
    return document_.Save();
}

void SettingsStore::WriteSchemeTabs(size_t index) {
    const auto language = static_cast<SyntaxLanguage>(index);
    if (SyntaxSettingsLanguage(language) != language) return;
    const auto& tabs = values.indentation.schemeTabs[index];
    const auto fallback = OriginalSettings{}.indentation.schemeTabs[index];
    const auto write = [this, index](const wxString& key, int value, int defaultValue) {
        document_.WriteInt(key, value, defaultValue, SyntaxSettingsSection(static_cast<SyntaxLanguage>(index)));
    };
    write("TabWidth", tabs.tabWidth, fallback.tabWidth);
    write("IndentWidth", tabs.indentWidth, fallback.indentWidth);
    write("TabsAsSpaces", tabs.tabsAsSpaces, fallback.tabsAsSpaces);
    write("UseGlobalTabSettings", tabs.useGlobal, fallback.useGlobal);
}

bool SettingsStore::SaveSchemeTabs(SyntaxLanguage language) {
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    if (!document_.Load()) return false;
    const auto index = static_cast<size_t>(std::to_underlying(SyntaxSettingsLanguage(language)));
    WriteSchemeTabs(index);
    if (!document_.Save()) return false;
    if (savedValues_) savedValues_->indentation.schemeTabs[index] = values.indentation.schemeTabs[index];
    return true;
}
