#include "settings/settings_store.h"
#include "editor/date_time.h"
#include "document/document_file.h"
#include "document/encoding/wx_conversion.h"
#include "settings/document_options_io.h"
#include "settings/indentation_io.h"
#include "settings/ini_update.h"
#include "settings/word_completion_io.h"
#include "settings/style_profile_io.h"
#include "text/utf16_prefix.h"
#include "text/ascii_case.h"
#include <utility>
#include "settings/recent_files.h"
#include <ScintillaTypes.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <limits>
#include <string>
#include <algorithm>
#ifdef __WXMSW__
#include <shlobj.h>
#include <filesystem>
#endif

namespace {
constexpr int MissingRunWidth = -1;

wxString WindowPositionSection(wxSize screen) {
    return wxString::Format("Window Position %dx%d", screen.x, screen.y);
}

bool IsResolutionSection(const wxString& section) {
    wxString size;
    if (!LowerAscii(section).StartsWith("window position ", &size)) return false;
    const auto digits = [](const wxString& value) {
        return !value.empty() && value.find_first_not_of("0123456789") == wxString::npos;
    };
    return digits(size.BeforeFirst('x')) && digits(size.AfterFirst('x'));
}

int ReadFindReplaceWidth(const IniDocument& document, const wxString& section) {
    return std::max(0, document.ReadInt("FindReplaceDlgSizeX", 0, section));
}

std::optional<std::string> InitialConfiguration(const wxString& directory, bool existing) {
    if (!existing) {
        const wxString source = wxFileName(directory, "wxnotepad.ini-default").GetFullPath();
        if (!wxFileExists(source))
            return EncodingConversion::FromWide(wxMBConvUTF16LE(),
                                                L"\uFEFF[Notepad4]\r\n[wxnotepad]\r\nColorMode=0\r\n");
        // Preserve the template's bytes without inheriting installation permissions.
        auto bytes = IniDocument::ReadBytes(source);
        if (!bytes || bytes->size() >= sizeof(char16_t)) return bytes;
    }
    return EncodingConversion::FromWide(wxMBConvUTF16LE(), L"\uFEFF[Notepad4]\r\n");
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
            directory = wxFileName(local, "wxnotepad").GetFullPath();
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
        directory = wxFileName(config, "wxnotepad").GetFullPath();
    }
#endif
    wxFileName::Mkdir(directory, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    const wxString path = wxFileName(directory, "wxnotepad.ini").GetFullPath();
    const IniDirectoryUpdate update(path);
    if (!update) return path;
    // Keep FindIniFile's short-file rule, but publish the complete header
    // without truncating a hard link or overwriting a concurrent edit.
    if (const auto version = DocumentFiles::ReadVersion(path); version && version->size < sizeof(char16_t)) {
        if (const auto bytes = InitialConfiguration(executable.GetPath(), version->exists)) {
            using enum DocumentFiles::SaveDisposition;
            DocumentFiles::SaveTransaction().Commit(path, *bytes, version->exists ? Replace : CreateNew, version);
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
            values.schemeExtensions[scheme.language] =
                Utf16::Prefix(*extension, StyleProfileLimits::ExtensionCharacters);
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
    document_.IndexValues();
    for (const auto& name : document_.SectionNames()) {
        if (!IsResolutionSection(name)) continue;
        const int width = document_.ReadInt("RunDlgSizeX", 0, name);
        if (width > 0) return width;
    }
    return 0;
}

SettingsStore::SettingsStore(const wxString& path) : document_(path) {
    const OriginalSettings defaults;
    const bool loaded = document_.Load();
    document_.IndexValues();
    values.saveSettings = document_.ReadBool("SaveSettings", defaults.saveSettings);
    values.autoSave = AutoSaveOptionsIO::Read(document_);
    values.saveBeforeRunningTools = document_.ReadBool("SaveBeforeRunningTools", defaults.saveBeforeRunningTools);
    const auto openWith = document_.ReadString("OpenWithDir", {});
    if (!openWith.empty())
        values.openWithDirectory = RecentFiles::ExpandPath(openWith, RecentFiles::PathKind::Directory);
    const auto favorites = document_.ReadString("Favorites", {});
    if (!favorites.empty())
        values.favoritesDirectory = RecentFiles::ExpandPath(favorites, RecentFiles::PathKind::Directory);
    if (const int width = document_.ReadInt("RunDlgSizeX", MissingRunWidth, "wxnotepad"); width >= 0)
        values.runCommandWidthDIP = width;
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
    values.simpleIndentGuides = document_.ReadBool("SimpleIndentGuides", defaults.simpleIndentGuides, "Settings2");
    values.autoSelect = document_.ReadBool("AutoSelect", defaults.autoSelect, "Styles");
    values.defaultScheme = document_.ReadInt("DefaultScheme", defaults.defaultScheme, "Styles");
    values.favoriteSchemes = document_.ReadString("FavoriteSchemes", {}, "Styles");
    values.noCgiGuess = document_.ReadBool("NoCGIGuess", defaults.noCgiGuess, "Settings2");
    values.noHtmlGuess = document_.ReadBool("NoHTMLGuess", defaults.noHtmlGuess, "Settings2");
    values.noAutoDetection = document_.ReadBool("NoAutoDetection", defaults.noAutoDetection, "Settings2");
    EditingPreferencesIO::Read(document_, values);
    values.fileWatching = DocumentOptionsIO::ReadFileWatching(document_);
    values.encoding = DocumentOptionsIO::ReadEncoding(document_);
    values.completion = WordCompletionIO::Read(document_);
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
    IndentationIO::Read(document_, values.indentation);
    values.dateTimeShort = ReadDateTimeFormat("DateTimeShort");
    values.dateTimeLong = ReadDateTimeFormat("DateTimeLong");
    const auto theme = static_cast<StyleTheme>(std::clamp(document_.ReadInt("StyleTheme", 0, "Styles"), 0, 1));
    values.fonts =
        theme == StyleTheme::Default ? StyleProfileIO::Read(document_, theme, values.fonts) : LoadStyleProfile(theme);
    const int legacyMode = wxFileExists(path) ? (theme == StyleTheme::Dark ? 2 : 1) : 0;
    values.colorMode =
        static_cast<ColorMode>(std::clamp(document_.ReadInt("ColorMode", legacyMode, "wxnotepad"), 0, 2));
    loadedFonts_ = values.fonts;
    ReadSchemeExtensions(document_, values);
    loadedExtensions_ = values.schemeExtensions;
    if (loaded) {
        savedValues_ = values;
        persistedPreferences_.emplace(values);
    }
}

void SettingsStore::WriteSchemePreferences(const SchemePreferences* previous) {
    if (!previous || values.defaultScheme != previous->defaultScheme)
        document_.WriteInt("DefaultScheme", values.defaultScheme, 0, "Styles");
    if (!previous || values.autoSelect != previous->autoSelect)
        document_.WriteBool("AutoSelect", values.autoSelect, true, "Styles");
    if (!previous || values.favoriteSchemes != previous->favorites)
        document_.WriteString("FavoriteSchemes", values.favoriteSchemes, {}, "Styles");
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
    return wxFileName(wxFileName(document_.Path()).GetPath(), "wxnotepad DarkTheme.ini").GetFullPath();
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

bool SettingsStore::SaveStyleProfile(IniDirectoryUpdate& update) {
    if (values.fonts == loadedFonts_) return true;
    if (values.fonts.theme == StyleTheme::Default) {
        StyleProfileIO::WriteChanges(document_, values.fonts, loadedFonts_);
        return true;
    }
    IniDocument profile(DarkProfilePath());
    // A custom configuration path can name the dark profile itself. Replacing
    // that entry twice would invalidate the main snapshot after a partial save.
    const auto mainTarget = DocumentFiles::ResolveSaveDestination(Path());
    const auto profileTarget = DocumentFiles::ResolveSaveDestination(profile.Path());
    if (!mainTarget || !profileTarget) return false;
    if (RecentFiles::Equal(*mainTarget, *profileTarget)) {
        StyleProfileIO::WriteChanges(document_, values.fonts, loadedFonts_);
        return true;
    }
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
        IniDirectoryUpdate update(Path());
        saved = (!wxFileExists(Path()) || wxIsWritable(Path())) && document_.Update(update, [&] {
            document_.WriteInt("StyleTheme", std::to_underlying(values.fonts.theme), 0, "Styles");
            WriteSchemePreferences(persistedPreferences_ ? &persistedPreferences_->schemes : nullptr);
            WriteExtensions();
            return SaveStyleProfile(update);
        });
        if (saved) {
            // The old theme was just committed. Returning to the original
            // selection must still count as a change at the next exit.
            if (persistedPreferences_) persistedPreferences_->schemes = SchemePreferences(values);
            if (savedValues_) savedValues_->fonts.theme = values.fonts.theme;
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
    return Utf16::Prefix(value.data(), TemplateUtf16Capacity - 1);
#else
    const wxLogNull noGuiLog;
    IniDocument latest(Path());
    if (!latest.Load()) return DefaultTimestampTemplate;
    const auto value = latest.FindValue("TimeStamp", "Settings2", IniDocument::KeyCase::Insensitive);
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
    return Utf16::Prefix(value.data(), TemplateUtf16Capacity - 1);
#else
    const wxLogNull noGuiLog;
    IniDocument latest(Path());
    if (!latest.Load()) return {};
    const auto value = latest.FindValue(key, "Settings2", IniDocument::KeyCase::Insensitive);
    return value ? ParseOriginalIniString(*value, TemplateUtf16Capacity - 1) : wxString{};
#endif
}

bool SettingsStore::WritePreferences(IniDirectoryUpdate& update, const OriginalSettings& defaults, bool writeAll) {
    const bool pinnedOnDisk = document_.ReadBool("StickyWindowPosition", false, "Settings2");
    if (!values.stickyWindowPosition && !pinnedOnDisk) {
        WriteWindowPosition();
        WriteFindReplacePositions();
    } else if (values.stickyWindowPosition && pinnedOnDisk && windowPosition_ && windowPosition_->coordinates) {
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
    if (!previous || values.fonts.theme != previous->schemes.theme || values.colorMode != previous->colorMode)
        document_.WriteInt("StyleTheme", std::to_underlying(values.fonts.theme), 0, "Styles");
    if (!previous || values.colorMode != previous->colorMode || !document_.FindValue("ColorMode", "wxnotepad"))
        document_.WriteString("ColorMode", wxString::Format("%d", std::to_underlying(values.colorMode)), {},
                              "wxnotepad", true);
    AutoSaveOptionsIO::Write(document_, values.autoSave, previous ? &previous->autoSave : nullptr);
    const auto* tools = previous ? &previous->tools : nullptr;
    if (!tools || values.saveBeforeRunningTools != tools->saveBeforeRunning)
        document_.WriteBool("SaveBeforeRunningTools", values.saveBeforeRunningTools, defaults.saveBeforeRunningTools);
    // Preserve the stored portable spelling until this window actually changes a directory.
    const auto writeDirectory = [&](const char* key, const wxString& directory) {
        document_.WriteString(key,
                              directory.empty() ? wxString{}
                                                : RecentFiles::PortablePath(directory, true, values.portableMyDocs,
                                                                            RecentFiles::PathKind::Directory),
                              {});
    };
    if (!tools || values.openWithDirectory != tools->openWith) writeDirectory("OpenWithDir", values.openWithDirectory);
    if (!tools || values.favoritesDirectory != tools->favorites) writeDirectory("Favorites", values.favoritesDirectory);
    if (!tools || values.runCommandWidthDIP != tools->runWidth)
        document_.WriteInt("RunDlgSizeX", values.runCommandWidthDIP.value_or(MissingRunWidth), MissingRunWidth,
                           "wxnotepad");
    WriteSchemePreferences(previous ? &previous->schemes : nullptr);
    DocumentOptionsIO::WriteEncoding(document_, values.encoding, previous ? &previous->encoding : nullptr);
    EditingPreferencesIO::Write(document_, values, previous ? &previous->editing : nullptr);
    DocumentOptionsIO::WriteFileWatching(document_, values.fileWatching, previous ? &previous->fileWatching : nullptr);
    WordCompletionIO::Write(document_, values.completion, previous ? &previous->completion : nullptr);
    IndentationIO::Write(document_, values.indentation, defaults.indentation,
                         previous ? &previous->indentation : nullptr);
    return true;
}

bool SettingsStore::HasPendingChanges(SearchHistoryEdits edits) const {
    if (savePending_ || !savedValues_ || values.saveSettings != savedValues_->saveSettings) return true;
    if (!recentFiles_.removed.empty() || !recentFind_.removed.empty() || !recentReplace_.removed.empty()) return true;
    if (values.saveFindReplace && (edits.Any() || values.recentFind != savedValues_->recentFind ||
                                   values.recentReplace != savedValues_->recentReplace))
        return true;
    if (values.saveRecentFiles && (promotedFileCount_ || values.recentFiles != savedValues_->recentFiles)) return true;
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

bool SettingsStore::Save(bool explicitSave, SearchHistoryEdits edits) {
    // A clean automatic save needs no filesystem access. Explicit saves still
    // read/merge/create the file, and changed saves retain failure/retry handling.
    if (!explicitSave && !HasPendingChanges(edits)) return true;
    savePending_ = true;
    const OriginalSettings defaults;
    IniDirectoryUpdate update(Path());
    const bool existing = wxFileExists(document_.Path());
    if (existing && !wxIsWritable(document_.Path())) return false;
    // Merge the implemented fields into the current file, retaining other fields
    // and sections, including settings added by subsequent parity slices.
    bool writePreferences = false;
    bool pendingFileTrim = false;
    std::optional<HistoryEntries> mergedFiles;
    const bool saved = document_.Update(update, [&] {
        // Retain a peer's exit policy unless the user changed it locally or explicitly saved.
        const bool localPolicy =
            explicitSave || !existing || !savedValues_ || values.saveSettings != savedValues_->saveSettings;
        const bool saveOnExit =
            localPolicy ? values.saveSettings : document_.ReadBool("SaveSettings", defaults.saveSettings);
        writePreferences = explicitSave || (saveOnExit && values.saveSettings);
        document_.WriteBool("SaveSettings", saveOnExit, defaults.saveSettings);
        HistoryOptions history(values);
        if (!explicitSave && existing && persistedPreferences_ && savedValues_)
            history.MergeStored(document_, persistedPreferences_->history, values, *savedValues_, edits);
        if (writePreferences) {
            if (!WritePreferences(update, defaults, explicitSave || !existing)) return false;
            history.Write(document_, defaults);
        }
        // Original SaveAllSettings merges the MRUs on exit independently of
        // SaveSettings. Save Settings Now writes flags but not MRU sections.
        if (!explicitSave) {
            const bool saveSearch = values.saveFindReplace && history.saveSearch;
            MergeHistory(recentFind_, saveSearch, edits.find);
            MergeHistory(recentReplace_, saveSearch, edits.replace);
            mergedFiles = MergeHistory(recentFiles_, values.saveRecentFiles && history.saveFiles, promotedFileCount_);
        } else if (history.saveFiles) {
            // F7 leaves the MRU section untouched. Even after repeated explicit
            // saves, exit must still apply a smaller limit to the stored list.
            const size_t limit = RecentFiles::ClampCapacity(history.capacity);
            pendingFileTrim = document_.ReadHistory(recentFiles_.name, limit + 1, true).size() > limit;
        }
        return true;
    });
    if (saved && writePreferences) {
        // Keep edits frozen locally until this window unpins. If a peer pinned
        // instead, retire the skipped edits so a later save cannot replay them.
        if (!values.stickyWindowPosition) findReplaceEdits_.clear();
        persistedPreferences_.emplace(values);
        loadedFonts_ = values.fonts;
        loadedExtensions_ = values.schemeExtensions;
    }
    if (saved) {
        if (!explicitSave) {
            if (mergedFiles && values.saveRecentFiles) values.recentFiles = std::move(*mergedFiles);
            if (values.saveRecentFiles) promotedFileCount_ = 0;
            ConfirmHistoryRemovals(recentFiles_);
            ConfirmHistoryRemovals(recentFind_);
            ConfirmHistoryRemovals(recentReplace_);
        }
        RememberSavedValues(explicitSave);
        savePending_ = pendingFileTrim;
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
    wxPoint origin;
    if (coordinates) {
        // Notepad4 falls back to default placement if either axis is CW_USEDEFAULT.
        constexpr int UseDefault = std::numeric_limits<int>::min();
        origin = {document_.ReadInt("WindowPosX", UseDefault, section),
                  document_.ReadInt("WindowPosY", UseDefault, section)};
        if (origin.x == UseDefault || origin.y == UseDefault) return std::nullopt;
    }
    return WindowPosition{wxRect(origin, wxSize(width, height)), document_.ReadBool("WindowMaximized", false, section),
                          coordinates, screen};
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
    IniDirectoryUpdate update(Path());
    IniDocument latest(Path());
    if (!update.Load(latest) || latest.ReadBool("StickyWindowPosition", false, "Settings2")) return false;
    latest.RemoveSections([](const wxString& section) {
        return IsResolutionSection(section) || LowerAscii(section) == "wxnotepad wayland window";
    });
    // Run's port-specific DIP width is outside the shared original resolution records.
    latest.WriteInt("RunDlgSizeX", 0, 0, "wxnotepad");
    if (!update.Commit(latest)) return false;
    document_ = std::move(latest);
    RememberWrittenPreference(&OriginalSettings::runCommandWidthDIP, std::optional<int>{});
    if (persistedPreferences_) persistedPreferences_->tools.runWidth.reset();
    windowPosition_.reset();
    findReplaceEdits_.clear();
    return true;
}

int SettingsStore::MessageSuppression(const wxString& key) {
    IniDocument latest(Path());
    if (!latest.Load()) return 0;
    return latest.ReadInt(key, 0, "Suppressed Messages");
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
