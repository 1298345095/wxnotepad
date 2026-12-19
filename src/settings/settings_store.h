#pragma once

#include "settings/original_settings.h"
#include "settings/ini_document.h"
#include "syntax/syntax_catalog.h"
#include "settings/window_position.h"
#include "search/search_history_edits.h"
#include <set>

class IniDirectoryUpdate;

class SettingsStore final {
public:
    SettingsStore();
    explicit SettingsStore(const wxString& path);
    OriginalSettings values;
    const wxString& Path() const { return document_.Path(); }
    bool Save(bool explicitSave, SearchHistoryEdits edits = {});
    bool SwitchStyleTheme(StyleTheme theme);
    FontSettings LoadStyleProfile(StyleTheme theme) const;
    bool ImportStyles(const wxString& path);
    bool ExportStyles(const wxString& path);
    FontSettings ResetStyles();
    wxString DarkProfilePath() const;
    bool SaveUILanguage(int language);
    bool SaveWindowRouting(bool reuseWindow, bool singleFileInstance);
    wxPoint LastWindowPosition() const;
    std::optional<WindowPosition> LoadWindowPosition(wxSize screen, bool coordinates) const;
    void CaptureWindowPosition(const WindowPosition& position);
    bool SaveStickyWindowPosition(bool sticky);
    bool ClearWindowPositionHistory();
    FindReplacePosition LoadFindReplacePosition(wxSize screen) const;
    void SetFindReplaceOffset(wxSize screen, wxPoint offset);
    void CaptureFindReplaceWidth(wxSize screen, int widthDialogUnits);
    int OriginalRunCommandWidth(int screenWidth, int screenHeight) const;
    wxString SelectionActionTemplate(SelectionAction action);
    wxString TimestampTemplate();
    bool SaveSchemeTabs(SyntaxLanguage language);
    int MessageSuppression(const wxString& key);
    bool SuppressMessage(const wxString& key);
    void AddRecentFile(const wxString& path);
    void ClearRecentFiles(const wxString& currentPath);
    void ClearSearchHistory(bool replacement);
    void RemoveRecentFile(size_t index);

private:
    IniDocument document_;
    std::optional<OriginalSettings> savedValues_;
    struct HistoryOptions {
        explicit HistoryOptions(const OriginalSettings& settings)
            : saveFiles(settings.saveRecentFiles), capacity(settings.maxRecentFiles),
              saveSearch(settings.saveFindReplace), dialogOptions(settings.findReplaceOption),
              searchFlags(settings.findReplaceFlag) {}
        void MergeStored(const IniDocument& document, const HistoryOptions& previous, const OriginalSettings& current,
                         const OriginalSettings& saved, SearchHistoryEdits edits);
        void Write(IniDocument& document, const OriginalSettings& defaults) const;
        bool saveFiles;
        int capacity;
        bool saveSearch;
        int dialogOptions;
        int searchFlags;
    };
    struct SchemePreferences {
        explicit SchemePreferences(const OriginalSettings& settings)
            : theme(settings.fonts.theme), autoSelect(settings.autoSelect), defaultScheme(settings.defaultScheme),
              favorites(settings.favoriteSchemes) {}
        StyleTheme theme;
        bool autoSelect;
        int defaultScheme;
        wxString favorites;
    };
    struct ToolPreferences {
        explicit ToolPreferences(const OriginalSettings& settings)
            : saveBeforeRunning(settings.saveBeforeRunningTools), openWith(settings.openWithDirectory),
              favorites(settings.favoritesDirectory), runWidth(settings.runCommandWidthDIP) {}
        bool saveBeforeRunning;
        wxString openWith;
        wxString favorites;
        std::optional<int> runWidth;
    };

    // SaveSettings off can acknowledge runtime changes without writing these INI keys.
    struct PersistedPreferences {
        explicit PersistedPreferences(const OriginalSettings& settings)
            : view(static_cast<const ViewPreferences&>(settings)),
              editing(static_cast<const EditingPreferences&>(settings)), history(settings), schemes(settings),
              colorMode(settings.colorMode), tools(settings), printing(settings.printing),
              indentation(settings.indentation), autoSave(settings.autoSave), completion(settings.completion),
              encoding(settings.encoding), fileWatching(settings.fileWatching) {}
        ViewPreferences view;
        EditingPreferences editing;
        HistoryOptions history;
        SchemePreferences schemes;
        ColorMode colorMode;
        ToolPreferences tools;
        PrintOptions printing;
        IndentationPreferences indentation;
        AutoSaveOptions autoSave;
        WordCompletionSettings completion;
        EncodingOptions encoding;
        FileWatchingOptions fileWatching;
    };
    std::optional<PersistedPreferences> persistedPreferences_;
    bool savePending_ = false;
    bool HasPendingChanges(SearchHistoryEdits edits) const;
    void RememberSavedValues(bool explicitSave);
    template <typename T> void RememberWrittenPreference(T OriginalSettings::* member, T value) {
        values.*member = value;
        if (savedValues_) (*savedValues_).*member = value;
    }
    std::optional<WindowPosition> windowPosition_;
    void WriteWindowPosition();
    struct FindReplacePositionEdit {
        struct WidthChange {
            int original;
            int current;
        };
        std::optional<wxPoint> offset;
        std::optional<WidthChange> width;
    };
    std::map<wxString, FindReplacePositionEdit> findReplaceEdits_;
    void WriteFindReplacePositions();
    FontSettings loadedFonts_;
    SyntaxExtensions loadedExtensions_;
    void WriteExtensions();
    void WriteSchemePreferences(const SchemePreferences* previous);
    bool SaveStyleProfile(IniDirectoryUpdate& update);
    bool WritePreferences(IniDirectoryUpdate& update, const OriginalSettings& defaults, bool writeAll);
    int recentFileCapacity_ = OriginalSettingLimits::MinRecentFiles;
    size_t promotedFileCount_ = 0;
    wxString ReadDateTimeFormat(const wxString& key) const;
    using HistoryEntries = std::vector<wxString>;
    struct HistorySection {
        const char* name;
        HistoryEntries OriginalSettings::* entries;
        bool IsFileHistory() const { return entries == &OriginalSettings::recentFiles; }
        struct Less {
            bool files;
            bool operator()(const wxString& left, const wxString& right) const;
        };
        std::set<wxString, Less> removed{Less{IsFileHistory()}};
        void EraseRemoved(HistoryEntries& items) const;
    };
    HistorySection recentFiles_{"Recent Files", &OriginalSettings::recentFiles};
    HistorySection recentFind_{"Recent Find", &OriginalSettings::recentFind};
    HistorySection recentReplace_{"Recent Replace", &OriginalSettings::recentReplace};
    HistoryEntries ReadHistory(const HistorySection& section, bool* truncated = nullptr) const;
    void WriteHistory(const HistorySection& section, const HistoryEntries& items);
    void RemoveStoredHistory(HistorySection& section, const wxString* singleFile = nullptr);
    void ConfirmHistoryRemovals(HistorySection& section);
    std::optional<HistoryEntries> MergeHistory(const HistorySection& section, bool enabled, size_t promoted);
};
