#include "settings/settings_store.h"
#include "editor/date_time.h"
#include "settings/environment_expansion.h"
#include "settings/indentation_io.h"
#include "settings/ini_update.h"
#include "settings/word_completion_io.h"
#include "settings/style_profile_io.h"
#include "text/utf16_prefix.h"
#include <utility>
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
#ifdef __WXMSW__
#include <shlobj.h>
#include <filesystem>
#endif

namespace {
wxString WindowPositionSection(wxSize screen) {
    return wxString::Format("Window Position %dx%d", screen.x, screen.y);
}

int ReadFindReplaceWidth(const IniDocument& document, const wxString& section) {
    return std::max(0, document.ReadInt("FindReplaceDlgSizeX", 0, section));
}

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
    const IniDirectoryUpdate update(path);
    if (!update) return path;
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
void ReadSchemeExtensions(const IniDocument& document, OriginalSettings& values) {
    for (const auto& scheme : SyntaxCatalog()) {
        if (!HasOwnSyntaxSettingsSection(scheme.language)) continue;
        if (const auto extension = document.FindValue(SyntaxSettingsSection(scheme.language), "File Extensions");
            extension && !extension->empty())
            values.schemeExtensions[scheme.language] = *extension;
    }
}
} // namespace

SettingsStore::SettingsStore() : SettingsStore(ConfigurationPath()) {
}

int SettingsStore::OriginalRunCommandWidth(int screenWidth, int screenHeight) const {
    const auto section = WindowPositionSection({screenWidth, screenHeight});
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
    values.printing = PrintOptionsIO::Read(document_);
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
    if (values.saveRecentFiles) values.recentFiles = ReadHistory(recentFiles_);
    ViewPreferencesIO::Read(document_, values);
    const int opacity = document_.ReadInt("OpacityLevel", defaults.opacityLevel, "Settings2");
    values.opacityLevel = opacity >= 0 && opacity <= 100 ? opacity : defaults.opacityLevel;
    values.toolbarImage = document_.ReadString("ToolbarImage", {}, "Settings2");
    values.escapeFunction = static_cast<EscapeFunction>(
        std::clamp(document_.ReadInt("EscFunction", std::to_underlying(defaults.escapeFunction)),
                   std::to_underlying(EscapeFunction::None), std::to_underlying(EscapeFunction::Exit)));
    values.pathNameFormat = static_cast<TitlePathNameFormat>(std::clamp(
        document_.ReadInt("PathNameFormat", std::to_underlying(defaults.pathNameFormat)),
        std::to_underlying(TitlePathNameFormat::NameOnly), std::to_underlying(TitlePathNameFormat::FullPath)));
    values.simpleIndentGuides = document_.ReadBool("SimpleIndentGuides", defaults.simpleIndentGuides, "Settings2");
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
    values.longLinesLimit = std::clamp(document_.ReadInt("LongLinesLimit", defaults.longLinesLimit), 0,
                                       OriginalSettingLimits::MaxLongLineColumn);
    values.markLongLines = document_.ReadBool("MarkLongLines", defaults.markLongLines);
    values.longLineMode = std::clamp(document_.ReadInt("LongLineMode", defaults.longLineMode), 1, 2);
    values.selectOption = document_.ReadInt("SelectOption", defaults.selectOption);
    values.completion = WordCompletionIO::Read(document_);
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
        values.recentFind = ReadHistory(recentFind_);
        values.recentReplace = ReadHistory(recentReplace_);
    }
    values.lineSelection = document_.ReadInt("LineSelection", defaults.lineSelection);
    values.defaultEOLMode = std::clamp(document_.ReadInt("DefaultEOLMode", defaults.defaultEOLMode), 0, 2);
    values.warnLineEndings = document_.ReadBool("WarnLineEndings", defaults.warnLineEndings);
    IndentationIO::Read(document_, values.indentation);
    values.dateTimeShort = ReadDateTimeFormat("DateTimeShort");
    values.dateTimeLong = ReadDateTimeFormat("DateTimeLong");
    const auto theme = static_cast<StyleTheme>(std::clamp(document_.ReadInt("StyleTheme", 0, "Styles"), 0, 1));
    values.fonts = LoadStyleProfile(theme);
    const int legacyMode = wxFileExists(path) ? (theme == StyleTheme::Dark ? 2 : 1) : 0;
    values.colorMode =
        static_cast<ColorMode>(std::clamp(document_.ReadInt("ColorMode", legacyMode, "wxnotepad"), 0, 2));
    loadedFonts_ = values.fonts;
    ReadSchemeExtensions(document_, values);
    loadedExtensions_ = values.schemeExtensions;
    if (loaded) {
        savedValues_ = values;
        persistedPreferences_.emplace(values, values.printing, values.indentation);
    }
}

void SettingsStore::WriteExtensions() {
    for (const auto& scheme : SyntaxCatalog()) {
        if (!HasOwnSyntaxSettingsSection(scheme.language)) continue;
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

bool SettingsStore::SaveStyleProfile(const IniDirectoryUpdate& update) {
    if (values.fonts == loadedFonts_) return true;
    if (values.fonts.theme == StyleTheme::Default) {
        StyleProfileIO::WriteChanges(document_, values.fonts, loadedFonts_);
        return true;
    }
    IniDocument profile(DarkProfilePath());
    if (!update.Load(profile, wxString::FromUTF8(OriginalDarkProfile()))) return false;
    StyleProfileIO::WriteChanges(profile, values.fonts, loadedFonts_);
    return update.Commit(profile);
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
        const IniDirectoryUpdate update(Path());
        saved = (!wxFileExists(Path()) || wxIsWritable(Path())) && update.Load(document_);
        if (saved) {
            document_.WriteInt("StyleTheme", std::to_underlying(values.fonts.theme), 0, "Styles");
            document_.WriteInt("DefaultScheme", values.defaultScheme, 0, "Styles");
            document_.WriteBool("AutoSelect", values.autoSelect, true, "Styles");
            document_.WriteString("FavoriteSchemes", values.favoriteSchemes, {}, "Styles");
            WriteExtensions();
            saved = SaveStyleProfile(update) && update.Commit(document_);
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

bool SettingsStore::WritePreferences(const IniDirectoryUpdate& update, const OriginalSettings& defaults,
                                     bool writeAll) {
    if (!values.stickyWindowPosition) {
        WriteWindowPosition();
        WriteFindReplacePositions();
    } else if (windowPosition_ && windowPosition_->coordinates) {
        // Original SaveSettings rebuilds Settings without the generic monitor
        // hint while sticky is active; the resolution record stays fixed.
        document_.WriteString("WindowPosX", {}, {});
        document_.WriteString("WindowPosY", {}, {});
    }
    if (!SaveStyleProfile(update)) return false;
    WriteExtensions();
    const auto* previous = !writeAll && persistedPreferences_ ? &*persistedPreferences_ : nullptr;
    ViewPreferencesIO::Write(document_, values, previous ? &previous->view : nullptr);
    PrintOptionsIO::Write(document_, values.printing, previous ? &previous->printing : nullptr);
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
    document_.WriteInt("SaveRecentFiles",
                       static_cast<int>((static_cast<unsigned>(values.maxRecentFiles) << 1) |
                                        static_cast<unsigned>(values.saveRecentFiles)),
                       RecentFiles::MinimumCapacity << 1);
    document_.WriteInt("EscFunction", std::to_underlying(values.escapeFunction),
                       std::to_underlying(defaults.escapeFunction));
    document_.WriteInt("PathNameFormat", std::to_underlying(values.pathNameFormat),
                       std::to_underlying(defaults.pathNameFormat));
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
    WordCompletionIO::Write(document_, values.completion, defaults.completion);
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
    IndentationIO::Write(document_, values.indentation, defaults.indentation,
                         previous ? &previous->indentation : nullptr);
    return true;
}

bool SettingsStore::HasPendingChanges() const {
    if (savePending_ || !savedValues_ || values.saveSettings != savedValues_->saveSettings) return true;
    if (!recentFiles_.removed.empty() || !recentFind_.removed.empty() || !recentReplace_.removed.empty()) return true;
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
    return !findReplaceEdits_.empty();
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
    const IniDirectoryUpdate update(Path());
    const bool existing = wxFileExists(document_.Path());
    if (existing && !wxIsWritable(document_.Path())) return false;
    // Merge the implemented fields into the current file, retaining other fields
    // and sections, including settings added by subsequent parity slices.
    if (!update.Load(document_)) return false;
    document_.WriteBool("SaveSettings", values.saveSettings, defaults.saveSettings);
    if (values.saveSettings || explicitSave) {
        if (!WritePreferences(update, defaults, explicitSave || !existing)) return false;
    }
    // Original SaveAllSettings merges the MRUs on exit independently of
    // SaveSettings. Save Settings Now writes flags but not MRU sections.
    std::optional<HistoryEntries> mergedFiles;
    if (!explicitSave) {
        MergeHistory(recentFind_, values.saveFindReplace);
        MergeHistory(recentReplace_, values.saveFindReplace);
        mergedFiles = MergeHistory(recentFiles_, values.saveRecentFiles);
    }
    const bool saved = update.Commit(document_);
    if (saved && (values.saveSettings || explicitSave)) {
        if (!values.stickyWindowPosition) findReplaceEdits_.clear();
        persistedPreferences_.emplace(values, values.printing, values.indentation);
        loadedFonts_ = values.fonts;
        loadedExtensions_ = values.schemeExtensions;
    }
    if (saved) {
        if (!explicitSave) {
            if (mergedFiles && values.saveRecentFiles) values.recentFiles = std::move(*mergedFiles);
            ConfirmHistoryRemovals(recentFiles_);
            ConfirmHistoryRemovals(recentFind_);
            ConfirmHistoryRemovals(recentReplace_);
        }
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
    const auto normalized = UILanguage::Normalize(language);
    if (!document_.Update([&] { document_.WriteInt("UILanguage", normalized, -1, "Settings2"); })) return false;
    RememberWrittenPreference(&OriginalSettings::uiLanguage, normalized);
    return true;
}

bool SettingsStore::SaveWindowRouting(bool reuseWindow, bool singleFileInstance) {
    const wxLogNull noGuiLog;
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    // Original commands write their own key immediately. An independent window
    // can have changed the other preference since this process loaded its INI.
    const bool saved = document_.Update([&] {
        const OriginalSettings defaults;
        if (reuseWindow != values.reuseWindow)
            document_.WriteBool("ReuseWindow", reuseWindow, defaults.reuseWindow, "Settings2");
        if (singleFileInstance != values.singleFileInstance)
            document_.WriteBool("SingleFileInstance", singleFileInstance, defaults.singleFileInstance, "Settings2");
    });
    if (!saved) return false;
    if (reuseWindow != values.reuseWindow) RememberWrittenPreference(&OriginalSettings::reuseWindow, reuseWindow);
    if (singleFileInstance != values.singleFileInstance)
        RememberWrittenPreference(&OriginalSettings::singleFileInstance, singleFileInstance);
    return true;
}

wxPoint SettingsStore::LastWindowPosition() const {
    return {document_.ReadInt("WindowPosX", 0), document_.ReadInt("WindowPosY", 0)};
}

std::optional<WindowPosition> SettingsStore::LoadWindowPosition(wxSize screen, bool coordinates) const {
    const auto section = coordinates ? WindowPositionSection(screen) : wxString("wxnotepad Wayland Window");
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
    const auto section =
        position.coordinates ? WindowPositionSection(position.screen) : wxString("wxnotepad Wayland Window");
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
    if (!document_.Update([&] { document_.WriteBool("StickyWindowPosition", sticky, false, "Settings2"); }))
        return false;
    RememberWrittenPreference(&OriginalSettings::stickyWindowPosition, sticky);
    return true;
}

FindReplacePosition SettingsStore::LoadFindReplacePosition(wxSize screen) const {
    const auto section = WindowPositionSection(screen);
    FindReplacePosition position{
        {document_.ReadInt("FindReplaceDlgPosX", 0, section), document_.ReadInt("FindReplaceDlgPosY", 0, section)},
        ReadFindReplaceWidth(document_, section)};
    if (const auto found = findReplaceEdits_.find(section); found != findReplaceEdits_.end()) {
        const auto& edit = found->second;
        if (edit.offset) position.offset = *edit.offset;
        if (edit.width) position.clientWidthDialogUnits = edit.width->current;
    }
    return position;
}

void SettingsStore::SetFindReplaceOffset(wxSize screen, wxPoint offset) {
    findReplaceEdits_[WindowPositionSection(screen)].offset = offset;
}

void SettingsStore::CaptureFindReplaceWidth(wxSize screen, int widthDialogUnits) {
    const auto section = WindowPositionSection(screen);
    auto& edit = findReplaceEdits_[section];
    const int original = edit.width ? edit.width->original : ReadFindReplaceWidth(document_, section);
    if (widthDialogUnits != original) {
        edit.width.emplace(original, widthDialogUnits);
    } else {
        edit.width.reset();
        if (!edit.offset) findReplaceEdits_.erase(section);
    }
}

void SettingsStore::WriteFindReplacePositions() {
    for (const auto& [section, edit] : findReplaceEdits_) {
        if (edit.offset) {
            document_.WriteInt("FindReplaceDlgPosX", edit.offset->x, 0, section);
            document_.WriteInt("FindReplaceDlgPosY", edit.offset->y, 0, section);
        }
        if (edit.width) document_.WriteInt("FindReplaceDlgSizeX", edit.width->current, 0, section);
    }
}

bool SettingsStore::ClearWindowPositionHistory() {
    if (values.stickyWindowPosition) return false;
    const wxLogNull noGuiLog;
    const bool saved = document_.Update([&] {
        for (const auto& section : document_.SectionNames())
            if (section.Lower().StartsWith("window position") || section == "wxnotepad Wayland Window")
                document_.ReplaceHistorySection(section, {});
        // Run's port-specific DIP width is outside the shared original resolution records.
        document_.WriteInt("RunDlgSizeX", 0, 0, "wxnotepad");
    });
    if (!saved) return false;
    RememberWrittenPreference(&OriginalSettings::runCommandWidthDIP, 0);
    windowPosition_.reset();
    findReplaceEdits_.clear();
    return true;
}

int SettingsStore::MessageSuppression(const wxString& key) {
    if (!document_.Load()) return 0;
    return document_.ReadInt(key, 0, "Suppressed Messages");
}

bool SettingsStore::SuppressMessage(const wxString& key) {
    return document_.Update([&] { document_.WriteInt(key, 1, 0, "Suppressed Messages"); });
}

bool SettingsStore::SaveSchemeTabs(SyntaxLanguage language) {
    if (wxFileExists(document_.Path()) && !wxIsWritable(document_.Path())) return false;
    const bool saved = document_.Update([&] {
        IndentationIO::WriteScheme(document_, values.indentation, language,
                                   persistedPreferences_ ? &persistedPreferences_->indentation : nullptr);
    });
    if (!saved) return false;
    if (persistedPreferences_)
        persistedPreferences_->indentation.TabsFor(language) = values.indentation.TabsFor(language);
    if (savedValues_) savedValues_->indentation.TabsFor(language) = values.indentation.TabsFor(language);
    return true;
}
