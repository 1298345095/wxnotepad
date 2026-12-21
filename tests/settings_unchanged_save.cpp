#include "settings/settings_store.h"
#include "file_helpers.h"
#include "search/search_limits.h"
#include <wx/wx.h>
#include <wx/ffile.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <print>
#include <stdexcept>
#ifdef __WXMSW__
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace {
class Failure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

void Require(bool condition, const char* message) {
    if (!condition) throw Failure(message);
}

void ConcurrentWriter(bool holdUpdate) {
    const wxString path = "shared.ini";
    if (holdUpdate) {
        IniDocument document(path);
        Require(document.Update([&] {
            document.WriteInt("First", 1, 0, "Suppressed Messages");
            TestFiles::WriteBytes("first-loaded", "");
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!std::filesystem::exists("release-first")) {
                Require(std::chrono::steady_clock::now() < deadline, "first writer was not released");
                wxMilliSleep(10);
            }
        }),
                "first writer commits its change");
    } else {
        SettingsStore settings(path);
        TestFiles::WriteBytes("second-ready", "");
        Require(settings.SuppressMessage("Second"), "second writer commits its change");
    }
}

void UnchangedSave(const wxString& path, const std::filesystem::path& file) {
    // Deliberately retain the user's UTF-8/LF spelling and unknown section.
    const std::string original = "; user comment\n[Settings]\nWordWrap=1\n[Unrelated]\nKeep=value\n";
    TestFiles::WriteBytes(file, original);
    SettingsStore settings(path);
    const auto oldTime = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24);
    std::filesystem::last_write_time(file, oldTime);
    const auto observedTime = std::filesystem::last_write_time(file);
    Require(settings.Save(false), "unchanged automatic save succeeds");
    Require(TestFiles::Bytes(file) == original, "unchanged automatic save retains the exact original bytes");
    Require(std::filesystem::last_write_time(file) == observedTime,
            "unchanged automatic save does not replace the INI");
    settings.values.wordWrap = false;
    settings.values.wordWrap = true;
    Require(settings.Save(false) && TestFiles::Bytes(file) == original &&
                std::filesystem::last_write_time(file) == observedTime,
            "changing a preference back to its loaded value also skips the write");
}

class DenyIniAccess final {
public:
    enum class Operation { Read, Replace };
    explicit DenyIniAccess(const wxString& path, Operation operation = Operation::Read) {
#ifdef __WXMSW__
        const bool denyRead = operation == Operation::Read;
        handle_ = CreateFileW(path.wc_str(), denyRead ? GENERIC_WRITE : GENERIC_READ,
                              denyRead ? FILE_SHARE_WRITE | FILE_SHARE_DELETE : FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(handle_ != INVALID_HANDLE_VALUE, "restrict INI access with the real Windows sharing mode");
#else
        // The replacement is created alongside the readable INI.
        path_ = operation == Operation::Read ? path : wxFileName(path).GetPath();
        Require(stat(path_.fn_str(), &before_) == 0 &&
                    chmod(path_.fn_str(), operation == Operation::Read ? S_IWUSR : S_IRUSR | S_IXUSR) == 0,
                "restrict INI access with the real owner permissions");
#endif
    }
    ~DenyIniAccess() {
#ifdef __WXMSW__
        CloseHandle(handle_);
#else
        chmod(path_.fn_str(), before_.st_mode);
#endif
    }
    DenyIniAccess(const DenyIniAccess&) = delete;
    DenyIniAccess& operator=(const DenyIniAccess&) = delete;

private:
#ifdef __WXMSW__
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    wxString path_;
    struct stat before_{};
#endif
};

void UnchangedHistory(const std::filesystem::path& directory) {
    const auto file = directory / "unquoted-history.ini";
    const auto path = TestFiles::Filename(file);
    const auto recent = TestFiles::Filename(directory / "recent sentinel.txt");
    {
        wxFFile output(path, "wb");
        const wxString text = wxString(wxUniChar(0xfeff)) +
                              "[Settings]\nSaveSettings=0\nSaveRecentFiles=65\n"
                              "[Settings2]\nRelativeFileMRU=0\n[Recent Files]\n01=" +
                              recent + "\n";
        Require(output.IsOpened() && output.Write(text, wxMBConvUTF16LE()) && output.Close(),
                "write the original valid unquoted Unicode history fixture");
    }
    SettingsStore settings(path);
    Require(settings.values.recentFiles == std::vector<wxString>{recent},
            "valid unquoted history loads its complete path before saving");
    Require(settings.Save(true), "explicit preference save leaves history for its independent policy");
    IniDocument stored(path);
    Require(stored.Load() && stored.FindValue("01", "Recent Files") == recent,
            "F7 retains the existing unquoted history representation");
    const auto before = TestFiles::Bytes(file);
    const auto beforeTime = std::filesystem::last_write_time(file);
    {
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "unchanged unquoted history after F7 does not reopen the INI");
    }
    Require(TestFiles::Bytes(file) == before && std::filesystem::last_write_time(file) == beforeTime,
            "unchanged unquoted history retains its exact bytes and modification time");
    Require(SettingsStore(path).values.recentFiles == std::vector<wxString>{recent},
            "restarting after a skipped write retains the complete recent-file history");
    const auto added = TestFiles::Filename(directory / "added.txt");
    settings.AddRecentFile(added);
    Require(settings.Save(false) && stored.Load(), "a real history change still saves the merged history");
    Require(stored.ReadHistory("Recent Files", OriginalSettingLimits::MinRecentFiles, true) ==
                    std::vector<wxString>({added, recent}) &&
                stored.FindValue("02", "Recent Files") == "\"" + recent + "\"",
            "a real history change retains both paths and the established quoted save format");
    settings.RemoveRecentFile(0);
    {
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "an immediately removed recent file does not trigger another INI read");
    }
    settings.AddRecentFile(added);
    settings.RemoveRecentFile(1);
    Require(settings.Save(false) && SettingsStore(path).values.recentFiles == std::vector<wxString>{added},
            "an immediate removal leaves an unrelated new recent file pending");
}

void DuplicateFileRemoval(const std::filesystem::path& directory) {
    const auto path = TestFiles::Filename(directory / "duplicate-files.ini");
    const auto missing = TestFiles::Filename(directory / "missing.txt");
    const auto keep = TestFiles::Filename(directory / "keep.txt");
#ifdef __WXMSW__
    const auto duplicate = missing.Upper();
#else
    const auto duplicate = missing;
#endif
    for (const bool retry : {false, true}) {
        {
            wxFFile output(path, "wb");
            const wxString text = wxString(wxUniChar(0xfeff)) +
                                  "[Settings]\nSaveRecentFiles=65\n[Recent Files]\n01=" + missing + "\n02=" + keep +
                                  "\n03=" + duplicate + "\n";
            Require(output.IsOpened() && output.Write(text, wxMBConvUTF16LE()) && output.Close(),
                    "write duplicate imported paths");
        }
        SettingsStore settings(path);
        if (retry) {
            const DenyIniAccess denied(path);
            settings.RemoveRecentFile(2);
        } else {
            settings.RemoveRecentFile(0);
            Require(SettingsStore(path).values.recentFiles == std::vector<wxString>{keep},
                    "the immediate removal clears all copies from disk");
        }
        Require(settings.values.recentFiles == std::vector<wxString>{keep},
                "the chooser drops duplicate entries for the same missing file");
        Require(settings.Save(false) && SettingsStore(path).values.recentFiles == std::vector<wxString>{keep},
                "an exit save cannot restore another copy of a removed file");
    }
}

void PromotedFiles(const std::filesystem::path& directory) {
    const auto file = directory / "promotions.ini";
    const auto path = TestFiles::Filename(file);
    constexpr int Count = 4000;
    std::string ini = "[Settings]\nSaveRecentFiles=" + std::to_string(Count * 2 + 1) + "\n[Recent Files]\n";
    for (int i = 0; i < Count; ++i)
        ini += std::to_string(i + 1) + "=item" + std::to_string(i) + ".txt\n";
    TestFiles::WriteBytes(file, ini);
    SettingsStore local(path);
    Require(local.values.recentFiles.size() == Count, "load imported paths for promotion");
    const auto promoted = local.values.recentFiles[Count / 2];
    local.AddRecentFile(promoted);
    const auto expected = local.values.recentFiles;
    Require(local.Save(false), "save a promotion in a full file history");
    Require(expected.front() == promoted && SettingsStore(path).values.recentFiles == expected,
            "a promotion retains the order and spelling of the rest of a large file history");

    // Evict a duplicate from the end, then promote its surviving copy.
    ini.replace(ini.rfind("=item"), std::string::npos, "=item1.txt\n");
    TestFiles::WriteBytes(file, ini);
    SettingsStore duplicate(path);
    const auto retained = duplicate.values.recentFiles[1];
    Require(duplicate.values.recentFiles.back() == retained, "the imported history ends with a duplicate");
    duplicate.AddRecentFile(TestFiles::Filename(directory / "new.txt"));
    duplicate.AddRecentFile(retained);
    const auto reordered = duplicate.values.recentFiles;
    Require(duplicate.Save(false) && SettingsStore(path).values.recentFiles == reordered,
            "evicting a duplicate leaves its earlier occurrence available for promotion");
}

void RetryHistoryChanges(const std::filesystem::path& directory) {
    const auto path = TestFiles::Filename(directory / "retry-history.ini");
    const auto first = TestFiles::Filename(directory / "first.txt");
    const auto second = TestFiles::Filename(directory / "second.txt");
    const auto external = TestFiles::Filename(directory / "external.txt");
    SettingsStore settings(path);
    settings.values.saveRecentFiles = true;
    settings.values.saveFindReplace = true;
    settings.AddRecentFile(first);
    settings.AddRecentFile(second);
    settings.values.recentFind = {"old query"};
    settings.values.recentReplace = {"old replacement"};
    Require(settings.Save(false), "seed all three histories");
    {
        const DenyIniAccess denied(path);
        settings.RemoveRecentFile(0);
        settings.ClearSearchHistory(false);
        settings.ClearSearchHistory(true);
        Require(settings.values.recentFiles == std::vector<wxString>{first} && settings.values.recentFind.empty() &&
                    settings.values.recentReplace.empty(),
                "history commands take effect in memory while the INI is unreadable");
    }
    SettingsStore other(path);
    other.AddRecentFile(external);
    other.values.recentFind.insert(other.values.recentFind.begin(), "external query");
    other.values.recentReplace.insert(other.values.recentReplace.begin(), "Old replacement");
    Require(other.Save(false), "another instance saves its entries before the retry");
    settings.values.recentFind = {"new query"};
    Require(settings.Save(true) && SettingsStore(path).values.recentFiles == other.values.recentFiles,
            "an explicit preference save leaves the history commands pending");
    Require(settings.Save(false), "retry history commands and merge new entries");
    const SettingsStore restarted(path);
    Require(restarted.values.recentFiles == std::vector<wxString>({first, external}) &&
                restarted.values.recentFind == std::vector<wxString>({"new query", "external query"}) &&
                restarted.values.recentReplace == std::vector<wxString>{"Old replacement"},
            "retry preserves new local and peer entries, including differently cased replacement text");
    {
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "a completed retry no longer reopens the INI");
    }
    {
        const DenyIniAccess denied(path, DenyIniAccess::Operation::Replace);
        settings.ClearRecentFiles(first);
        Require(!settings.Save(false) && SettingsStore(path).values.recentFiles == restarted.values.recentFiles,
                "a failed replacement keeps the readable INI intact and the clear pending");
    }
    settings.AddRecentFile(second);
    Require(settings.Save(false) && SettingsStore(path).values.recentFiles == std::vector<wxString>({second, first}),
            "a retried clear keeps the current file and a subsequently reopened file");
}

void NoReadAndRetry(const wxString& path, const std::filesystem::path& file) {
    SettingsStore settings(path);
    {
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "unchanged save does not reopen the INI for reading");
        settings.values.wordWrap = false;
        Require(!settings.Save(false), "a real change still rejects an unreadable INI");
    }
    Require(settings.Save(false) && !SettingsStore(path).values.wordWrap,
            "a failed save keeps its change pending for a successful retry");
    Require(TestFiles::Bytes(file).starts_with("\x{ff}\x{fe}"),
            "changed settings retain the established save encoding");
    Require(settings.Save(true), "F7-style explicit save remains available without further changes");
}

void PositionsAndHistories(const wxString& path, const std::filesystem::path& file) {
    SettingsStore settings(path);
    settings.values.saveFindReplace = true;
    settings.values.saveRecentFiles = true;
    const wxSize screen(1920, 1080);
    WindowPosition window{{23, 41, 640, 480}, false, true, screen};
    settings.CaptureWindowPosition(window);
    settings.SetFindReplaceOffset(screen, {31, 53});
    settings.CaptureFindReplaceWidth(screen, 320);
    Require(settings.Save(false), "window and dialog geometry is persisted");
    {
        const DenyIniAccess denied(path);
        settings.CaptureWindowPosition(window);
        settings.CaptureFindReplaceWidth(screen, 320);
        Require(settings.Save(false), "identical captured positions do not reopen the INI");
        window.normal.SetWidth(641);
        settings.CaptureWindowPosition(window);
        Require(!settings.Save(false), "a changed window width still attempts its real save");
    }
    Require(settings.Save(false) && SettingsStore(path).LoadWindowPosition(screen, true)->normal.width == 641,
            "geometry-only failed saves are retried without losing their dirty state");
    settings.values.recentFind = {"pending query"};
    settings.values.recentReplace = {"pending replacement"};
    settings.AddRecentFile(TestFiles::Filename(file.parent_path() / "recent.txt"));
    Require(settings.Save(true), "explicit preference save succeeds while histories are pending");
    Require(SettingsStore(path).values.recentFind.empty(), "explicit save retains the existing no-history policy");
    Require(settings.Save(false), "automatic save still persists histories after F7");
    const SettingsStore restarted(path);
    Require(restarted.values.recentFind == settings.values.recentFind &&
                restarted.values.recentReplace == settings.values.recentReplace &&
                restarted.values.recentFiles == settings.values.recentFiles,
            "search, replacement and file history retain their independent persistence");
    const DenyIniAccess denied(path);
    Require(settings.Save(false), "saved histories do not cause another INI read");
}

void FailedPositionReads(const std::filesystem::path& directory) {
    const auto file = directory / "position-snapshot.ini";
    const auto path = TestFiles::Filename(file);
    TestFiles::WriteBytes(file, "[Settings]\nWindowPosX=50\nWindowPosY=60\n"
                                "[Window Position 800x600]\nRunDlgSizeX=410\nFindReplaceDlgSizeX=320\n");
    const wxSize screen(800, 600);
    SettingsStore settings(path);
    const auto intact = [&] {
        return settings.LastWindowPosition() == wxPoint(50, 60) && settings.OriginalRunCommandWidth(800, 600) == 410 &&
               settings.LoadFindReplacePosition(screen).clientWidthDialogUnits == 320;
    };
    Require(intact(), "load dialog sizes and monitor hint");
    settings.CaptureWindowPosition({{90, 120, 640, 480}, false, true, screen});
    {
        const DenyIniAccess denied(path, DenyIniAccess::Operation::Replace);
        Require(!settings.Save(true) && intact(), "failed replacement must not expose an unsaved monitor hint");
    }
    {
        const DenyIniAccess denied(path);
        Require(!settings.Save(false) && intact(), "failed automatic save retains the last readable dialog sizes");
        Require(settings.MessageSuppression("Missing") == 0 && intact(),
                "failed warning lookup retains the last readable dialog sizes");
        settings.TimestampTemplate();
        settings.SelectionActionTemplate(SelectionAction::Custom1);
        Require(intact(), "failed template lookups retain the last readable dialog sizes");
        settings.values.schemeExtensions[SyntaxLanguage::Python] = "local";
        Require(!settings.SwitchStyleTheme(StyleTheme::Dark) && intact(),
                "failed style save retains the last readable dialog sizes");
    }
    Require(settings.Save(false) && settings.LastWindowPosition() == wxPoint(90, 120),
            "retry publishes the pending position");

    SettingsStore peer(path);
    peer.CaptureFindReplaceWidth(screen, 400);
    Require(peer.Save(false) && peer.SuppressMessage("Warning") && settings.MessageSuppression("Warning") == 1,
            "read the peer's new suppression immediately");
    settings.CaptureFindReplaceWidth(screen, 320);
    Require(settings.Save(false) && SettingsStore(path).LoadFindReplacePosition(screen).clientWidthDialogUnits == 400,
            "warning lookup cannot turn an unchanged local width into an edit");
}

void ConcurrentFindReplaceGeometry(const std::filesystem::path& directory) {
    const auto file = directory / "shared-dialog.ini";
    TestFiles::WriteBytes(file, "[Settings]\nSaveSettings=1\n");
    const auto path = TestFiles::Filename(file);
    const wxSize screen(1920, 1080);
    SettingsStore resized(path);
    SettingsStore moved(path);
    resized.CaptureFindReplaceWidth(screen, 325);
    moved.SetFindReplaceOffset(screen, {31, 53});
    Require(moved.Save(true), "save the second window's explicit dialog position");
    {
        const DenyIniAccess denied(path, DenyIniAccess::Operation::Replace);
        Require(!resized.Save(false), "a failed width save leaves the peer's position intact");
        resized.CaptureFindReplaceWidth(screen, 325);
    }
    Require(resized.Save(false) &&
                SettingsStore(path).LoadFindReplacePosition(screen) == FindReplacePosition{{31, 53}, 325},
            "retrying a width-only save preserves coordinates saved by another window");
    moved.SetFindReplaceOffset(screen, {0, 0});
    moved.CaptureFindReplaceWidth(screen, 0);
    Require(moved.Save(false) &&
                SettingsStore(path).LoadFindReplacePosition(screen) == FindReplacePosition{{0, 0}, 325},
            "resetting offsets and closing at the original width preserves the peer's width");
    resized.CaptureFindReplaceWidth(screen, 360);
    resized.CaptureFindReplaceWidth(screen, 325);
    {
        const DenyIniAccess denied(path);
        Require(resized.Save(false), "reverting a width change skips the write");
    }
    moved.CaptureFindReplaceWidth(screen, 410);
    Require(moved.Save(false) && resized.Save(true) &&
                SettingsStore(path).LoadFindReplacePosition(screen) == FindReplacePosition{{0, 0}, 410},
            "a later explicit save does not replay a committed geometry edit");
}

void ExternalAndExplicit(const wxString& path, const std::filesystem::path& file) {
    SettingsStore settings(path);
    const std::string external = "; external edit\n[Settings]\nWordWrap=0\n[External]\nKeep=untouched\n";
    TestFiles::WriteBytes(file, external);
    Require(settings.Save(false) && TestFiles::Bytes(file) == external,
            "an unchanged local instance leaves external edits untouched");
    settings.values.showToolbar = !settings.values.showToolbar;
    Require(settings.Save(false), "a real local edit still merges the current file");
    Require(TestFiles::Bytes(file).size() > external.size() &&
                SettingsStore(path).values.showToolbar == settings.values.showToolbar,
            "the changed setting is persisted with the established encoding");
    IniDocument loaded(path);
    Require(loaded.Load() && loaded.ReadString("Keep", {}, "External") == "untouched",
            "real saves preserve external unknown sections");
    const auto missing = file.parent_path() / "explicit.ini";
    SettingsStore fresh(TestFiles::Filename(missing));
    Require(fresh.Save(false) && !std::filesystem::exists(missing), "a clean unused store does not create an INI");
    Require(fresh.Save(true) && std::filesystem::is_regular_file(missing), "explicit F7 still creates a missing INI");
}

void ConcurrentViewPreferences(const std::filesystem::path& directory) {
    const auto file = directory / "shared-view.ini";
    TestFiles::WriteBytes(file, "[Settings]\nWordWrap=1\nShowToolbar=1\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.wordWrap = false;
    first.values.zoomLevel = 110;
    Require(first.Save(false), "the first window saves its wrap setting");
    second.values.showToolbar = false;
    Require(second.Save(false), "the second window saves its toolbar setting");
    SettingsStore reopened(path);
    Require(reopened.values.zoomLevel == 110, "saving the toolbar preserves the other window's zoom");
    Require(!reopened.values.wordWrap && !reopened.values.showToolbar,
            "saving the toolbar preserves the other window's wrap change");
    second.values.saveSettings = false;
    second.values.wordWrapMode = std::to_underlying(Scintilla::Wrap::Char);
    Require(second.Save(false) && SettingsStore(path).values.wordWrapMode == reopened.values.wordWrapMode,
            "disabled automatic preference saving retains the stored wrap mode");
    second.values.saveSettings = true;
    Require(second.Save(false), "enabling automatic saving persists deferred changes");
    const SettingsStore enabled(path);
    Require(!enabled.values.wordWrap && enabled.values.wordWrapMode == second.values.wordWrapMode,
            "deferred wrap changes merge independently of other windows' changes");
    Require(second.Save(true) && SettingsStore(path).values.wordWrap,
            "explicit Save Settings Now writes the current window's complete preferences");
}

void ConcurrentSavePolicy(const std::filesystem::path& directory) {
    const auto file = directory / "shared-save-policy.ini";
    const auto path = TestFiles::Filename(file);
    TestFiles::WriteBytes(file, "[Settings]");
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.saveSettings = false;
    Require(first.Save(false), "first window disables exit saving");
    second.values.showToolbar = false;
    Require(second.Save(false), "second window exits with an older policy");
    const SettingsStore disabled(path);
    Require(!disabled.values.saveSettings && disabled.values.showToolbar,
            "a stale window cannot re-enable automatic saving or persist its view after a peer disabled it");
    Require(second.Save(true) && SettingsStore(path).values.saveSettings && !SettingsStore(path).values.showToolbar,
            "explicit save restores the current window's policy and preferences");
    first.values.wordWrap = false;
    Require(first.Save(false) && SettingsStore(path).values.saveSettings && SettingsStore(path).values.wordWrap,
            "an older disabled window cannot turn off a peer's restored policy or save local changes");
}

void ConcurrentStickyPosition(const std::filesystem::path& directory) {
    const auto path = TestFiles::Filename(directory / "shared-sticky.ini");
    const wxSize screen(1920, 1080);
    SettingsStore first(path);
    first.CaptureWindowPosition({{20, 30, 640, 480}, false, true, screen});
    first.SetFindReplaceOffset(screen, {50, 60});
    Require(first.Save(true), "seed shared window positions");
    SettingsStore second(path);
    Require(first.SaveStickyWindowPosition(true), "pin the first window's saved position");
    second.CaptureWindowPosition({{100, 150, 800, 600}, false, true, screen});
    second.SetFindReplaceOffset(screen, {90, 100});
    second.CaptureFindReplaceWidth(screen, 310);
    second.values.showStatusbar = false;
    Require(second.Save(false), "save unrelated settings in a window opened before pinning");
    const SettingsStore pinned(path);
    const auto position = pinned.LoadWindowPosition(screen, true);
    Require(position && position->normal == wxRect(20, 30, 640, 480) &&
                pinned.LoadFindReplacePosition(screen).offset == wxPoint(50, 60) && !pinned.values.showStatusbar,
            "a stale window must not move a pinned window or its search dialog");
    Require(!second.ClearWindowPositionHistory() && SettingsStore(path).LoadWindowPosition(screen, true),
            "a stale clear command cannot erase pinned positions");
    SettingsStore stalePinned(path);
    stalePinned.CaptureWindowPosition(*position);
    first.SetFindReplaceOffset(screen, {12, 23});
    first.CaptureFindReplaceWidth(screen, 350);
    Require(first.Save(true) && SettingsStore(path).LastWindowPosition() == wxPoint(0, 0) &&
                SettingsStore(path).LoadFindReplacePosition(screen) == FindReplacePosition{{50, 60}, 0},
            "a locally pinned save drops the monitor hint and freezes dialog geometry");
    Require(first.SaveStickyWindowPosition(false), "unpin the first window");
    const wxRect moved(2100, 70, 900, 540);
    first.CaptureWindowPosition({moved, false, true, screen});
    Require(first.Save(false) &&
                SettingsStore(path).LoadFindReplacePosition(screen) == FindReplacePosition{{12, 23}, 350},
            "local edits remain available after unpinning");
    for (const bool explicitSave : {false, true}) {
        stalePinned.values.showToolbar = !stalePinned.values.showToolbar;
        Require(stalePinned.Save(explicitSave), "save from the still-pinned window");
        const SettingsStore latest(path);
        const auto record = latest.LoadWindowPosition(screen, true);
        Require(!latest.values.stickyWindowPosition && latest.LastWindowPosition() == moved.GetPosition() && record &&
                    record->normal == moved,
                "a still-pinned window cannot erase a peer's new monitor hint or position");
    }
    second.values.showToolbar = !second.values.showToolbar;
    Require(second.Save(false) &&
                SettingsStore(path).LoadFindReplacePosition(screen) == FindReplacePosition{{12, 23}, 350},
            "a save blocked by a peer's pin cannot replay old dialog geometry after unpinning");
    Require(second.ClearWindowPositionHistory() && !SettingsStore(path).LoadWindowPosition(screen, true),
            "unpinning permits a later clear");
}

void ConcurrentStyleOptions(const std::filesystem::path& directory) {
    const auto folder = directory / "shared-styles";
    std::filesystem::create_directory(folder);
    const auto file = folder / "shared.ini";
    TestFiles::WriteBytes(file, "[Settings]");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.favoriteSchemes = "C/C++ Source";
    first.values.autoSelect = false;
    first.values.defaultScheme = 1;
    first.values.colorMode = ColorMode::Dark;
    Require(first.SwitchStyleTheme(StyleTheme::Dark) && first.Save(false), "save the dark scheme and favorites");
    second.values.wordWrap = !second.values.wordWrap;
    Require(second.Save(false), "save an independent view option");
    const SettingsStore retained(path);
    Require(retained.values.fonts.theme == StyleTheme::Dark && retained.values.colorMode == ColorMode::Dark &&
                retained.values.favoriteSchemes == first.values.favoriteSchemes && !retained.values.autoSelect &&
                retained.values.defaultScheme == 1,
            "an unrelated save preserves another window's color mode, theme and scheme settings");
    second.values.defaultScheme = 2;
    second.values.fonts.codeStyle = "font:Fixture; size:14";
    Require(second.SwitchStyleTheme(StyleTheme::Dark), "switch after changing the old profile");
    const SettingsStore beforeExit(path);
    Require(beforeExit.values.fonts.theme == StyleTheme::Default && beforeExit.values.defaultScheme == 2 &&
                beforeExit.values.favoriteSchemes == first.values.favoriteSchemes && !beforeExit.values.autoSelect,
            "the old theme is saved before switching without reverting peer scheme settings");
    Require(second.Save(false) && SettingsStore(path).values.fonts.theme == StyleTheme::Dark,
            "the exit save records the new theme");
    Require(second.Save(true) && SettingsStore(path).values.favoriteSchemes.empty() &&
                SettingsStore(path).values.autoSelect,
            "explicit save writes local scheme preferences");
}

void ConcurrentToolOptions(const std::filesystem::path& directory) {
    const auto file = directory / "shared-tools.ini";
    const auto path = TestFiles::Filename(file);
    TestFiles::WriteBytes(file, "[Settings]");
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.openWithDirectory = TestFiles::Filename(directory / "open-with");
    first.values.favoritesDirectory = TestFiles::Filename(directory / "favorites");
    first.values.saveBeforeRunningTools = true;
    first.values.runCommandWidthDIP = 500;
    Require(first.Save(false), "save tool options in the first window");
    second.values.showStatusbar = !second.values.showStatusbar;
    Require(second.Save(false), "save status bar in the second window");
    const SettingsStore retained(path);
    Require(retained.values.openWithDirectory == first.values.openWithDirectory &&
                retained.values.favoritesDirectory == first.values.favoritesDirectory &&
                retained.values.saveBeforeRunningTools && retained.values.runCommandWidthDIP == 500,
            "a view edit must preserve tool paths, save policy and Run width from the other window");
    second.values.saveSettings = false;
    second.values.openWithDirectory = TestFiles::Filename(directory / "other");
    Require(second.Save(false) && SettingsStore(path).values.openWithDirectory == first.values.openWithDirectory,
            "disabling automatic settings saves defers tool path changes");
    second.values.saveSettings = true;
    Require(second.Save(false), "save deferred tool path");
    const SettingsStore merged(path);
    Require(merged.values.openWithDirectory == second.values.openWithDirectory &&
                merged.values.favoritesDirectory == first.values.favoritesDirectory &&
                merged.values.saveBeforeRunningTools,
            "changing Open With does not revert Favorites or the tool save policy");
    Require(first.ClearWindowPositionHistory(), "clear the remembered Run width");
    first.values.runCommandWidthDIP = 500;
    Require(first.Save(false) && SettingsStore(path).values.runCommandWidthDIP == 500,
            "after clearing positions, resizing Run back to its old width is a real change");
    Require(second.Save(true) && SettingsStore(path).values.favoritesDirectory.empty() &&
                !SettingsStore(path).values.saveBeforeRunningTools,
            "explicit save writes all local tool options");
}

void ConcurrentDisplayOptions(const std::filesystem::path& directory) {
    const auto file = directory / "shared-display.ini";
    TestFiles::WriteBytes(file, "[Settings]");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.pathNameFormat = TitlePathNameFormat::FullPath;
    first.values.escapeFunction = EscapeFunction::Minimize;
    first.values.windowLayoutRTL = true;
    first.values.bidirectional = Scintilla::Bidirectional::R2L;
#ifdef __WXMSW__
    first.values.renderingTechnology = std::to_underlying(Scintilla::Technology::Default);
    first.values.fontQuality = std::to_underlying(Scintilla::FontQuality::QualityDefault);
    first.values.useInlineIME = false;
    first.values.editLayoutRTL = true;
#endif
    Require(first.Save(false), "first window saves display and input options");
    second.values.showLineNumbers = !second.values.showLineNumbers;
    Require(second.Save(false), "another window changes the line number margin");
    const SettingsStore merged(path);
    Require(merged.values.pathNameFormat == first.values.pathNameFormat &&
                merged.values.escapeFunction == first.values.escapeFunction && merged.values.windowLayoutRTL &&
                merged.values.bidirectional == first.values.bidirectional,
            "a margin change must preserve peer title, Escape and layout preferences");
#ifdef __WXMSW__
    Require(merged.values.renderingTechnology == first.values.renderingTechnology &&
                merged.values.fontQuality == first.values.fontQuality && !merged.values.useInlineIME &&
                merged.values.editLayoutRTL,
            "a margin change must preserve the other window's rendering and input settings");
#endif
    second.values.saveSettings = false;
    second.values.pathNameFormat = TitlePathNameFormat::NameOnly;
    Require(second.Save(false) && SettingsStore(path).values.pathNameFormat == first.values.pathNameFormat,
            "disabled preference saving defers the title format");
    second.values.saveSettings = true;
    Require(second.Save(false) && SettingsStore(path).values.pathNameFormat == second.values.pathNameFormat &&
                SettingsStore(path).values.windowLayoutRTL,
            "merge deferred title changes with the stored layout");
    Require(second.Save(true) && !SettingsStore(path).values.windowLayoutRTL, "explicit save writes the local layout");
}

void ConcurrentDisplayControls(const std::filesystem::path& directory) {
    const auto file = directory / "shared-display-controls.ini";
    TestFiles::WriteBytes(file, "[Settings]\nShowWordWrapSymbols=1\nWordWrapSymbols=12\nHighlightCurrentLine=12\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.fullScreenMode |= FullScreenMode_OnStartup;
    first.values.wordWrapSymbols = 11;      // Before wrap
    first.values.highlightCurrentLine = 11; // Highlight mode
    Require(first.Save(false), "save startup, wrap and highlight choices");
    second.values.fullScreenMode &= ~FullScreenMode_HideTitle;
    second.values.wordWrapSymbols = 32;     // After wrap
    second.values.highlightCurrentLine = 2; // Current subline
    Require(second.Save(false), "save the other controls sharing each display key");
    const auto check = [&](int fullScreen, int symbols, int highlight) {
        const SettingsStore loaded(path);
        const auto& values = loaded.values;
        if (values.fullScreenMode != fullScreen || values.wordWrapSymbols != symbols ||
            values.highlightCurrentLine != highlight) {
            std::println(stderr, "Display controls: full screen={} symbols={} highlight={}", values.fullScreenMode,
                         values.wordWrapSymbols, values.highlightCurrentLine);
            throw Failure("automatic saves preserve independently edited display controls");
        }
    };
    check(FullScreenMode_OnStartup, 31, 1);
    first.values.fullScreenMode = FullScreenMode_Default;
    first.values.wordWrapSymbols = 12;
    first.values.highlightCurrentLine = 12;
    Require(first.Save(false), "reset only the first window's display changes");
    check(0, 32, 2);
    Require(first.Save(true), "explicitly save all display controls");
    check(FullScreenMode_Default, 12, 12);
}

void ConcurrentCheckboxes(const std::filesystem::path& directory) {
    constexpr int backspaceUnindent = 1;
    constexpr int smartBackspace = 2;
    const auto file = directory / "shared-checkboxes.ini";
    TestFiles::WriteBytes(file, "[Settings]\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    const auto changeFirst = [](OriginalSettings& values) {
        values.indentation.backspaceUnindents ^= backspaceUnindent;
        values.autoSave.flags ^= AutoSaveOption::Periodic;
        values.fileWatching.flags ^= FileWatchingOption_LogFile;
        values.completion.completeOption ^= WordCompletionOption::CloseTags;
        values.completion.completeScope ^= WordCompletionScope::Comment;
        values.completion.scanWordScope ^= WordCompletionScope::PlainText;
        values.completion.fillUpMask ^= CompletionFillUp::Tab;
    };
    changeFirst(first.values);
    Require(first.Save(false), "save the first window's checkbox changes");
    second.values.indentation.backspaceUnindents ^= smartBackspace;
    second.values.autoSave.flags ^= AutoSaveOption::ManuallyDelete;
    second.values.fileWatching.flags ^= FileWatchingOption_KeepAtEnd;
    second.values.completion.completeOption ^= WordCompletionOption::EnglishIMEModeOnly;
    second.values.completion.completeScope ^= WordCompletionScope::String;
    second.values.completion.scanWordScope ^= WordCompletionScope::Comment;
    second.values.completion.fillUpMask ^= CompletionFillUp::Enter;
    Require(second.Save(false), "save independent checkbox changes from another window");
    auto expected = second.values;
    changeFirst(expected);
    const SettingsStore merged(path);
    const auto matches = [](const OriginalSettings& actual, const OriginalSettings& wanted) {
        return actual.autoSave == wanted.autoSave && actual.completion == wanted.completion &&
               actual.fileWatching == wanted.fileWatching &&
               actual.indentation.backspaceUnindents == wanted.indentation.backspaceUnindents;
    };
    Require(matches(merged.values, expected),
            "independent backup, file watching, completion and Backspace checkboxes survive automatic saves");

    changeFirst(first.values);
    Require(first.Save(false), "revert the first window's checkboxes");
    Require(matches(SettingsStore(path).values, second.values),
            "resetting individual checkboxes keeps the second window's changes");
    Require(first.Save(true) && matches(SettingsStore(path).values, first.values),
            "explicit save still replaces all checkbox values");
}

void ConcurrentAutoSaveOptions(const std::filesystem::path& directory) {
    const auto file = directory / "shared-auto-save.ini";
    TestFiles::WriteBytes(file, "[Settings]\nAutoSavePeriod=60000\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.autoSave.periodMilliseconds = 120000;
    Require(first.Save(false), "first window saves a longer backup period");
    second.values.wordWrap = !second.values.wordWrap;
    Require(second.Save(false) && SettingsStore(path).values.autoSave == first.values.autoSave,
            "saving word wrap preserves the other window's backup period");

    second.values.saveSettings = false;
    second.values.autoSave.flags |= AutoSaveOption::Periodic;
    Require(second.Save(false) && SettingsStore(path).values.autoSave == first.values.autoSave,
            "disabled preference saving defers the backup flags");
    second.values.saveSettings = true;
    const AutoSaveOptions expected{second.values.autoSave.flags, first.values.autoSave.periodMilliseconds};
    Require(second.Save(false) && SettingsStore(path).values.autoSave == expected,
            "saving deferred backup flags preserves the other window's period");
    first.values.autoSave.periodMilliseconds = AutoSaveOption::DefaultPeriodMilliseconds;
    Require(first.Save(false) && SettingsStore(path).values.autoSave ==
                                     AutoSaveOptions{expected.flags, AutoSaveOption::DefaultPeriodMilliseconds},
            "resetting the backup period preserves the other window's flags");
    Require(second.Save(true) && SettingsStore(path).values.autoSave == second.values.autoSave,
            "explicit save writes this window's complete backup options");
}

void ConcurrentDocumentOptions(const std::filesystem::path& directory) {
    const auto file = directory / "shared-document-options.ini";
    TestFiles::WriteBytes(file, "[Settings]\n[Settings2]\nNoFileVariables=1\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.encoding.loadASCIIasUTF8 = false;
    first.values.fileWatching.mode = FileWatchingMode::ShowMessage;
    Require(first.Save(false), "the first window saves its encoding and file watching preferences");
    second.values.wordWrap = !second.values.wordWrap;
    Require(second.Save(false), "the second window saves an unrelated wrap preference");
    const SettingsStore reopened(path);
    Require(reopened.values.encoding == first.values.encoding &&
                reopened.values.fileWatching == first.values.fileWatching,
            "a wrap change preserves both document preference groups");

    second.values.encoding.noEncodingTags = true;
    second.values.fileWatching.checkInterval = 2500;
    Require(second.Save(false), "save two independent keys from the second window");
    auto encoding = first.values.encoding;
    encoding.noEncodingTags = true;
    auto watching = first.values.fileWatching;
    watching.checkInterval = 2500;
    const SettingsStore merged(path);
    Require(merged.values.encoding == encoding && merged.values.fileWatching == watching,
            "automatic save merges individual keys within each group");

    first.values.encoding.noFileVariables = false;
    Require(first.Save(true), "explicitly save the first window's document options");
    const SettingsStore explicitSave(path);
    Require(explicitSave.values.encoding.noFileVariables && !explicitSave.values.encoding.noEncodingTags &&
                explicitSave.values.fileWatching == first.values.fileWatching,
            "explicit save writes the window's preferences and preserves the load-only file-variable key");
}

void ConcurrentHistoryCleanup(const std::filesystem::path& directory) {
    const auto file = directory / "cleared-histories.ini";
    const auto path = TestFiles::Filename(file);
    const auto original = TestFiles::Filename(directory / "original.txt");
    const auto added = TestFiles::Filename(directory / "added.txt");
    SettingsStore seed(path);
    seed.values.saveRecentFiles = seed.values.saveFindReplace = true;
    seed.AddRecentFile(original);
    seed.values.recentFind = {"old query"};
    seed.values.recentReplace = {"old replacement"};
    Require(seed.Save(false), "seed histories for external cleanup");
    SettingsStore idle(path);
    SettingsStore active(path);
    seed.ClearRecentFiles({});
    seed.ClearSearchHistory(false);
    seed.ClearSearchHistory(true);
    idle.values.showToolbar = !idle.values.showToolbar;
    Require(idle.Save(false), "an unrelated view edit saves after another window clears history");
    const SettingsStore cleared(path);
    Require(cleared.values.recentFiles.empty() && cleared.values.recentFind.empty() &&
                cleared.values.recentReplace.empty(),
            "an idle window must not restore histories cleared by another window");
    active.AddRecentFile(added);
    active.values.recentFind.insert(active.values.recentFind.begin(), "fresh");
    active.values.recentReplace.insert(active.values.recentReplace.begin(), "text");
    Require(active.Save(false), "merge new history after an external clear");
    const SettingsStore merged(path);
    Require(merged.values.recentFiles == std::vector<wxString>{added} &&
                merged.values.recentFind == std::vector<wxString>{"fresh"} &&
                merged.values.recentReplace == std::vector<wxString>{"text"},
            "new items survive a concurrent clear without reviving untouched entries");

    active.AddRecentFile(original);
    active.values.recentFind = {"latest", "fresh"};
    Require(active.Save(false), "prepare existing items for promotion");
    SettingsStore promoted(path);
    active.ClearRecentFiles({});
    active.ClearSearchHistory(false);
    promoted.AddRecentFile(added);
    promoted.values.recentFind = {"fresh", "latest"};
    Require(promoted.Save(false), "save an explicit reuse of older entries after a clear");
    const SettingsStore restored(path);
    Require(restored.values.recentFiles == std::vector<wxString>{added} &&
                restored.values.recentFind == std::vector<wxString>{"fresh"},
            "locally promoted entries survive without restoring the rest of the old list");

    const auto shared = TestFiles::Filename(directory / "reopened-files.ini");
    const auto untouched = TestFiles::Filename(directory / "untouched.txt");
    const auto fresh = TestFiles::Filename(directory / "fresh.txt");
    SettingsStore owner(shared);
    owner.values.saveRecentFiles = true;
    owner.AddRecentFile(untouched);
    owner.AddRecentFile(added);
    owner.AddRecentFile(original);
    Require(owner.Save(false), "seed files for repeated promotions");
    SettingsStore reopened(shared);
    owner.ClearRecentFiles({});
    reopened.AddRecentFile(added);
    reopened.AddRecentFile(original);
    reopened.AddRecentFile(fresh);
    Require(reopened.Save(false) &&
                SettingsStore(shared).values.recentFiles == std::vector<wxString>{fresh, original, added},
            "reopened files survive a peer clear even when their relative order is unchanged");

    owner.ClearRecentFiles({});
    reopened.AddRecentFile(fresh);
    reopened.AddRecentFile(fresh);
    Require(reopened.Save(true) && SettingsStore(shared).values.recentFiles.empty(),
            "F7 leaves a repeated use of the first file pending");
    {
        const DenyIniAccess denied(shared);
        Require(!reopened.Save(false), "a failed automatic save keeps the repeated use pending");
    }
    Require(reopened.Save(false) && SettingsStore(shared).values.recentFiles == std::vector<wxString>{fresh},
            "retry saves only the reopened first file");
    {
        const DenyIniAccess denied(shared);
        Require(reopened.Save(false), "a completed promotion does not reopen the INI");
    }
}

void ConcurrentSearchFlags(const std::filesystem::path& directory) {
    constexpr int boostRegex = 0x20 | 0x80;
    constexpr int emptyReplacement = 32 << 10;
    constexpr int unrelated = 512;
    const auto path = TestFiles::Filename(directory / "shared-search-flags.ini");
    SettingsStore seed(path);
    seed.values.saveFindReplace = true;
    seed.values.recentReplace = {"earlier"};
    Require(seed.Save(false), "enable search history");
    SettingsStore peer(path);
    SettingsStore literal(path);
    peer.values.recentFind = {"x.*"};
    peer.values.findReplaceFlag = boostRegex | emptyReplacement | unrelated;
    Require(peer.Save(false), "submit a regex with an empty replacement");
    literal.values.recentFind = {"a[b"};
    Require(literal.Save(false), "submit a literal without changing local options");
    const SettingsStore restored(path);
    Require(!restored.values.recentFind.empty() && restored.values.recentFind.front() == "a[b" &&
                restored.values.findReplaceFlag == (emptyReplacement | unrelated),
            "the latest literal retains its own search mode and the peer's independent empty replacement");

    SettingsStore replace(path);
    SettingsStore find(path);
    replace.values.recentReplace = {"nonempty", "earlier"};
    replace.values.findReplaceFlag = unrelated;
    Require(replace.Save(false), "submit a nonempty replacement");
    find.values.recentFind = {"[ab]"};
    find.values.findReplaceFlag |= boostRegex;
    Require(find.Save(false) && SettingsStore(path).values.findReplaceFlag == (boostRegex | unrelated),
            "a find-only regex cannot hide another window's new replacement");

    SettingsStore clear(path);
    SettingsStore insert(path);
    clear.values.findReplaceFlag |= emptyReplacement;
    Require(clear.Save(false), "submit another empty replacement");
    insert.values.recentReplace = {"latest", "nonempty", "earlier"};
    Require(insert.Save(false) && SettingsStore(path).values.findReplaceFlag == (boostRegex | unrelated),
            "a new nonempty replacement cancels a peer's stale empty flag even if the local flag was unchanged");

    SettingsStore repeatedFind(path);
    SettingsStore other(path);
    other.values.findReplaceFlag = emptyReplacement | unrelated;
    Require(other.Save(false), "a peer switches back to a literal and an empty replacement");
    Require(repeatedFind.Save(false, {.find = 1}) &&
                SettingsStore(path).values.findReplaceFlag == (boostRegex | emptyReplacement | unrelated),
            "repeating a find restores its mode without replacing the peer's empty replacement");
    SettingsStore repeatedEmpty(path);
    Require(insert.Save(false, {.replace = 1}) &&
                SettingsStore(path).values.findReplaceFlag == (boostRegex | unrelated),
            "repeating a replacement cancels a peer's empty replacement");
    Require(repeatedEmpty.Save(false, {.emptyReplacement = true}) &&
                SettingsStore(path).values.findReplaceFlag == (boostRegex | emptyReplacement | unrelated),
            "submitting an empty replacement again does not require a new history entry");
}

void ConcurrentFullHistory(const std::filesystem::path& directory) {
    const auto path = TestFiles::Filename(directory / "full-histories.ini");
    SettingsStore seed(path);
    seed.values.saveRecentFiles = seed.values.saveFindReplace = true;
    const auto add = [&](SettingsStore& settings, const wxString& name) {
        settings.AddRecentFile(TestFiles::Filename(directory / (name.ToStdString() + ".txt")));
        for (auto list : {&settings.values.recentFind, &settings.values.recentReplace}) {
            std::erase(*list, name);
            list->insert(list->begin(), name);
            if (list->size() > SearchLimits::HistoryEntries) list->pop_back();
        }
    };
    for (int index = 0; index < seed.values.maxRecentFiles; ++index)
        add(seed, wxString::Format("old%d", index));
    Require(seed.Save(false), "fill all three histories");
    SettingsStore first(path);
    SettingsStore second(path);
    add(first, "peer");
    add(second, "local");
    Require(first.Save(false) && second.Save(false), "merge simultaneous additions at capacity");
    add(first, "local");
    const SettingsStore merged(path);
    Require(merged.values.recentFiles == first.values.recentFiles,
            "a full file list evicts the oldest shared item before either window's new file");
    Require(merged.values.recentFind == first.values.recentFind &&
                merged.values.recentReplace == first.values.recentReplace,
            "full search histories evict the oldest shared items before either window's new text");

    SettingsStore promotion(path);
    SettingsStore writer(path);
    add(writer, "new");
    add(promotion, "old20");
    Require(writer.Save(false) && promotion.Save(false), "promote an older item after a peer fills the list");
    SettingsStore next(path);
    add(next, "next");
    Require(next.Save(false), "save the next addition after concurrent promotion");
    add(writer, "old20");
    add(writer, "next");
    const SettingsStore restarted(path);
    Require(restarted.values.recentFiles == writer.values.recentFiles,
            "a stale promotion must not push a peer's new file into the next eviction slot");
    Require(restarted.values.recentFind == writer.values.recentFind &&
                restarted.values.recentReplace == writer.values.recentReplace,
            "a stale promotion must not evict a peer's new query or replacement on the next addition");
}

void ResizeFileHistory(const std::filesystem::path& directory) {
    const auto file = directory / "resize-history.ini";
    const auto path = TestFiles::Filename(file);
    constexpr int originalCapacity = 40;
    constexpr int reducedCapacity = 32;
    std::string ini = "[Settings]\nSaveRecentFiles=" + std::to_string(originalCapacity * 2 + 1) + "\n[Recent Files]\n";
    for (int index = 0; index < originalCapacity; ++index)
        ini += std::to_string(index + 1) + "=item" + std::to_string(index) + ".txt\n";
    TestFiles::WriteBytes(file, ini);
    SettingsStore shrink(path);
    SettingsStore peer(path);
    peer.AddRecentFile(TestFiles::Filename(directory / "peer.txt"));
    Require(peer.Save(false), "a second window adds a file before the reduction");
    auto expected = peer.values.recentFiles;
    Require(expected.size() == originalCapacity, "load the full file history before reducing capacity");
    expected.resize(reducedCapacity);
    shrink.values.maxRecentFiles = reducedCapacity;
    Require(shrink.Save(false) && SettingsStore(path).values.recentFiles == expected,
            "reducing capacity keeps the most recent files");
    SettingsStore grow(path);
    grow.values.maxRecentFiles = originalCapacity;
    Require(grow.Save(false) && SettingsStore(path).values.recentFiles == expected,
            "increasing capacity cannot bring back files evicted by the previous reduction");

    SettingsStore empty(path);
    empty.ClearRecentFiles({});
    SettingsStore writer(path);
    for (int index = 0; index < originalCapacity; ++index)
        writer.AddRecentFile(TestFiles::Filename(directory / ("new" + std::to_string(index) + ".txt")));
    Require(writer.Save(false), "a peer fills the list while the local window has no files");
    expected = writer.values.recentFiles;
    expected.resize(reducedCapacity);
    empty.values.maxRecentFiles = reducedCapacity;
    Require(empty.Save(false) && empty.values.recentFiles.empty(), "reduce capacity without refilling the local list");
    SettingsStore expand(path);
    expand.values.maxRecentFiles = originalCapacity;
    Require(expand.Save(false) && SettingsStore(path).values.recentFiles == expected,
            "an empty window must also persist the eviction of the oldest peer entries");

    TestFiles::WriteBytes(file, ini);
    SettingsStore explicitShrink(path);
    explicitShrink.values.maxRecentFiles = reducedCapacity;
    IniDocument stored(path);
    Require(explicitShrink.Save(true) && explicitShrink.Save(true) && stored.Load() &&
                stored.ReadHistory("Recent Files", originalCapacity).size() == originalCapacity,
            "Save Settings Now updates only the capacity and leaves file history for exit");
    Require(explicitShrink.Save(false) && stored.Load() &&
                stored.ReadHistory("Recent Files", originalCapacity).size() == reducedCapacity,
            "exit still evicts old files after an explicit capacity save");
    SettingsStore regrow(path);
    regrow.values.maxRecentFiles = originalCapacity;
    Require(regrow.Save(false) && SettingsStore(path).values.recentFiles.size() == reducedCapacity,
            "growing the limit after F7 and exit cannot restore evicted paths");

    regrow.ClearRecentFiles({});
    TestFiles::WriteBytes(file, ini);
    regrow.values.maxRecentFiles = reducedCapacity;
    Require(regrow.Save(true), "save a smaller limit after a peer fills the empty history");
    {
        const DenyIniAccess denied(path);
        Require(!regrow.Save(false), "an inaccessible history leaves the trim pending");
    }
    Require(regrow.Save(false) && regrow.values.recentFiles.empty() && stored.Load() &&
                stored.ReadHistory("Recent Files", originalCapacity).size() == reducedCapacity,
            "retry trims the peer's stored list without populating this window");
    {
        const DenyIniAccess denied(path);
        Require(regrow.Save(false), "a completed trim no longer needs to reopen the INI");
    }
}

void ConcurrentHistoryOptions(const std::filesystem::path& directory) {
    const auto file = directory / "shared-history-options.ini";
    const auto path = TestFiles::Filename(file);
    const auto recent = TestFiles::Filename(directory / "remembered.txt");
    SettingsStore seed(path);
    seed.values.saveRecentFiles = seed.values.saveFindReplace = true;
    seed.AddRecentFile(recent);
    seed.values.recentFind = {"remembered"};
    seed.values.recentReplace = {"remembered replacement"};
    Require(seed.Save(false), "seed shared histories");

    SettingsStore first(path);
    SettingsStore second(path);
    first.values.saveRecentFiles = first.values.saveFindReplace = false;
    first.values.findReplaceOption ^= FindReplaceOption_TransparentMode;
    Require(first.Save(false), "first window disables history persistence");
    second.values.maxRecentFiles = 40;
    second.AddRecentFile(TestFiles::Filename(directory / "private.txt"));
    second.values.recentFind.insert(second.values.recentFind.begin(), "private");
    second.values.recentReplace.insert(second.values.recentReplace.begin(), "private replacement");
    second.values.findReplaceFlag = 4;
    second.values.findReplaceOption ^= FindReplaceOption_UseBoostRegex;
    Require(second.Save(false), "second window changes capacity and regex preference");
    const SettingsStore restarted(path);
    Require(!restarted.values.saveRecentFiles && !restarted.values.saveFindReplace &&
                restarted.values.maxRecentFiles == 40 && restarted.values.findReplaceOption == 0,
            "automatic save preserves peer history toggles and merges independent dialog bits");
    IniDocument stored(path);
    Require(stored.Load() && !stored.FindValue("FindReplaceFlag", "Settings") &&
                stored.ReadHistory("Recent Find", 32) == seed.values.recentFind &&
                stored.ReadHistory("Recent Replace", 32) == seed.values.recentReplace &&
                stored.ReadHistory("Recent Files", 40).size() == 1 &&
                stored.ReadHistory("Recent Files", 40).front().EndsWith("remembered.txt"),
            "a stale window does not write new history after persistence was disabled");
    SettingsStore disabled(path);
    Require(second.Save(true) && SettingsStore(path).values.saveRecentFiles &&
                SettingsStore(path).values.saveFindReplace &&
                SettingsStore(path).values.findReplaceOption == second.values.findReplaceOption,
            "explicit Save Settings Now still writes local history preferences");
    disabled.values.findReplaceFlag = 2;
    disabled.values.wordWrap = !disabled.values.wordWrap;
    Require(disabled.Save(false) && SettingsStore(path).values.findReplaceFlag == second.values.findReplaceFlag,
            "a search submitted with history disabled cannot override another window's remembered flags");

    SettingsStore expanded(path);
    for (int index = 0; index < expanded.values.maxRecentFiles; ++index)
        expanded.AddRecentFile(TestFiles::Filename(directory / (std::to_string(index) + ".txt")));
    Require(expanded.Save(false), "populate the expanded file history");
    seed.values.showToolbar = !seed.values.showToolbar;
    Require(seed.Save(false) && SettingsStore(path).values.recentFiles.size() == 40,
            "a window opened with the old capacity cannot truncate another window's expanded list");
    Require(SettingsStore(path).values.recentFiles == expanded.values.recentFiles,
            "an unrelated save cannot bring back evicted files or displace newer entries");
}

void ConcurrentEditingPreferences(const std::filesystem::path& directory) {
    const auto file = directory / "shared-editing.ini";
    TestFiles::WriteBytes(file, "[Settings]");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.fixLineEndings = true;
    first.values.defaultEOLMode = 2;
    first.values.longLinesLimit = 132;
    first.values.caret.lineWidth = 3;
    first.values.caret.overstrikeBlock = true;
    first.values.selectOption ^= SelectOption_EnableMultipleSelection;
    first.values.autoInsertMask ^= AutoInsertMask_Brace;
    first.values.markOccurrences |= MarkOccurrenceOption_MatchCase;
    Require(first.Save(false), "first window saves its editing preferences");
    second.values.wordWrap = !second.values.wordWrap;
    Require(second.Save(false), "second window saves an unrelated view preference");
    const SettingsStore retained(path);
    Require(retained.values.fixLineEndings && retained.values.defaultEOLMode == 2 &&
                retained.values.longLinesLimit == 132 && retained.values.caret == first.values.caret &&
                retained.values.selectOption == first.values.selectOption &&
                retained.values.autoInsertMask == first.values.autoInsertMask &&
                retained.values.markOccurrences == first.values.markOccurrences,
            "a view change must not revert editing preferences saved by another window");

    second.values.saveSettings = false;
    second.values.fixTrailingBlanks = true;
    second.values.caret.blockAfterSelection = true;
    second.values.caret.blinkPeriod = 600;
    second.values.selectOption ^= SelectOption_CopySelectionAsFindText;
    second.values.autoInsertMask ^= AutoInsertMask_SingleQuote;
    second.values.markOccurrences |= MarkOccurrenceOption_WholeWord;
    Require(second.Save(false) && !SettingsStore(path).values.fixTrailingBlanks, "defer editing preferences");
    second.values.saveSettings = true;
    Require(second.Save(false), "save deferred editing preferences");
    const SettingsStore merged(path);
    auto caret = first.values.caret;
    caret.blinkPeriod = 600;
    caret.blockAfterSelection = true;
    Require(merged.values.fixLineEndings && merged.values.fixTrailingBlanks && merged.values.caret == caret &&
                merged.values.selectOption == (first.values.selectOption ^ SelectOption_CopySelectionAsFindText) &&
                merged.values.autoInsertMask == (first.values.autoInsertMask ^ AutoInsertMask_SingleQuote) &&
                merged.values.markOccurrences == (first.values.markOccurrences | MarkOccurrenceOption_WholeWord),
            "merge independent caret components and option bits even after deferring automatic saves");
    Require(second.Save(true) && SettingsStore(path).values.caret == second.values.caret &&
                SettingsStore(path).values.selectOption == second.values.selectOption,
            "explicit Save Settings Now writes the complete local editing preferences");
}

void ConcurrentCompletionPreferences(const std::filesystem::path& directory) {
    const auto file = directory / "shared-completion.ini";
    TestFiles::WriteBytes(file, "[Settings]\nAutoCVisibleItemCount=8\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    first.values.completion.visibleItemCount = 24;
    first.values.completion.completeScope = WordCompletionScope::Comment;
    Require(first.Save(false), "first window saves completion rows and scope");
    second.values.wordWrap = !second.values.wordWrap;
    Require(second.Save(false) && SettingsStore(path).values.completion == first.values.completion,
            "saving word wrap preserves the other window's completion preferences");

    second.values.saveSettings = false;
    second.values.completion.scanWordScope = WordCompletionScope::String;
    second.values.completion.fillUpPunctuation = "!";
    Require(second.Save(false) && SettingsStore(path).values.completion == first.values.completion,
            "disabled automatic saving defers edits to completion");
    second.values.saveSettings = true;
    auto expected = first.values.completion;
    expected.scanWordScope = WordCompletionScope::String;
    expected.fillUpPunctuation = "!";
    Require(second.Save(false) && SettingsStore(path).values.completion == expected,
            "a deferred scan scope merges with the other window's completion scope");
    first.values.completion.completeScope = WordCompletionScope::All;
    expected.completeScope = WordCompletionScope::All;
    Require(first.Save(false) && SettingsStore(path).values.completion == expected,
            "resetting the completion scope preserves the other window's scan scope and punctuation");
    Require(second.Save(true) && SettingsStore(path).values.completion == second.values.completion,
            "explicit save writes the current window's complete word completion preferences");
}

void ConcurrentPrintPreferences(const std::filesystem::path& directory) {
    const auto file = directory / "shared-print.ini";
    TestFiles::WriteBytes(file, "[Settings]\nPrintZoom=90\nPrintMarginLeft=10\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    auto expected = first.values.printing;
    expected.zoom = 120;
    expected.margins[0] = 30;
    first.values.printing = expected;
    Require(first.Save(false), "first window saves print zoom and left margin");
    second.values.wordWrap = !second.values.wordWrap;
    Require(second.Save(false) && SettingsStore(path).values.printing == expected,
            "changing word wrap preserves another window's print preferences");

    second.values.saveSettings = false;
    second.values.printing.margins[1] = 40;
    second.values.printing.footer = PrintFooter::Blank;
    Require(second.Save(false) && SettingsStore(path).values.printing == expected,
            "disabled automatic saving defers print changes");
    second.values.saveSettings = true;
    {
        const DenyIniAccess denied(path);
        Require(!second.Save(false), "an inaccessible INI leaves print changes pending");
    }
    expected.margins[1] = 40;
    expected.footer = PrintFooter::Blank;
    Require(second.Save(false) && SettingsStore(path).values.printing == expected,
            "retry merges the changed footer and top margin independently of the zoom and left margin");
    Require(second.Save(true) && SettingsStore(path).values.printing == second.values.printing,
            "explicit save writes the current window's complete print preferences");
}

void ConcurrentIndentation(const std::filesystem::path& directory) {
    const auto file = directory / "shared-indentation.ini";
    TestFiles::WriteBytes(file, "[Settings]\n");
    const auto path = TestFiles::Filename(file);
    SettingsStore first(path);
    SettingsStore second(path);
    constexpr auto language = SyntaxLanguage::Python;
    first.values.indentation.TabsFor(language).tabWidth = 8;
    Require(first.SaveSchemeTabs(language), "first window saves Python tab width immediately");
    second.values.showToolbar = !second.values.showToolbar;
    Require(second.Save(false), "second window saves toolbar visibility");
    SettingsStore reopened(path);
    Require(reopened.values.indentation.TabsFor(language).tabWidth == 8, "toolbar save preserves Python tab width");
    second.values.indentation.TabsFor(language).indentWidth = 3;
    {
        const DenyIniAccess denied(path);
        Require(!second.SaveSchemeTabs(language), "failed scheme save retains pending indentation");
    }
    Require(second.SaveSchemeTabs(language), "retry the immediate scheme save");
    first.values.indentation.globalTabs.tabWidth = 7;
    Require(first.Save(false), "first window saves global width");
    second.values.saveSettings = false;
    second.values.indentation.globalTabs.indentWidth = 2;
    Require(second.Save(false), "defer the global indent change while saving is disabled");
    second.values.saveSettings = true;
    Require(second.Save(false), "save deferred indentation");
    const SettingsStore merged(path);
    const auto& indentation = merged.values.indentation;
    Require(indentation.TabsFor(language).tabWidth == 8 && indentation.TabsFor(language).indentWidth == 3 &&
                indentation.globalTabs.tabWidth == 7 && indentation.globalTabs.indentWidth == 2,
            "global and scheme fields merge independently across immediate and automatic saves");
    Require(second.Save(true) && SettingsStore(path).values.indentation == second.values.indentation,
            "explicit save writes the full local indentation configuration");
}

void ViewNormalization(const std::filesystem::path& directory) {
    const auto file = directory / "view-normalization.ini";
    const std::string original = "[Settings]\nEndAtLastLine=1\n";
    TestFiles::WriteBytes(file, original);
    const auto path = TestFiles::Filename(file);
    SettingsStore settings(path);
    {
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "an unchanged imported default does not reopen the INI");
    }
    Require(TestFiles::Bytes(file) == original, "an unchanged imported default retains its original representation");
    SettingsStore other(path);
    settings.values.showToolbar = false;
    IniDocument stored(path);
    Require(settings.Save(false) && stored.Load() && !stored.FindValue("EndAtLastLine", "Settings"),
            "a real preference save removes an unchanged explicitly stored default");
    other.values.endAtLastLine = 3;
    Require(other.Save(false), "another window saves a distinct scroll mode");
    settings.values.showStatusbar = false;
    Require(settings.Save(false) && stored.Load() && stored.ReadInt("EndAtLastLine", -1) == 3,
            "normalization preserves the other window's changed scroll mode");
    {
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "a completed merged save still skips unchanged INI access");
    }
    Require(settings.Save(true) && stored.Load() && !stored.FindValue("EndAtLastLine", "Settings"),
            "explicit save still writes this window's complete view preferences");
}

void PreferenceGroups(const std::filesystem::path& directory) {
    const auto path = TestFiles::Filename(directory / "preference-groups.ini");
    const auto check = [&](auto group, auto field, const auto& value, const char* message) {
        SettingsStore settings(path);
        auto& preference = std::invoke(group, settings.values).*field;
        Require(preference != value, "each preference sample changes its loaded value");
        preference = value;
        Require(settings.Save(false), "an isolated nested preference change is saved automatically");
        const SettingsStore restarted(path);
        Require(std::invoke(group, restarted.values).*field == value, message);
        const DenyIniAccess denied(path);
        Require(settings.Save(false), "the saved nested preference does not trigger another INI read");
    };
    check(&OriginalSettings::printing, &PrintOptions::header, PrintHeader::Blank, "print header survives restart");
    check(&OriginalSettings::printing, &PrintOptions::footer, PrintFooter::Blank, "print footer survives restart");
    check(&OriginalSettings::printing, &PrintOptions::colour, Scintilla::PrintOption::BlackOnWhite,
          "print colour mode survives restart");
    check(&OriginalSettings::printing, &PrintOptions::zoom, 110, "print zoom survives restart");
    check(&OriginalSettings::printing, &PrintOptions::margins, std::array{10, 20, 30, 40},
          "all print margins survive restart");
    check(&OriginalSettings::fileWatching, &FileWatchingOptions::mode, FileWatchingMode::ShowMessage,
          "file monitoring mode survives restart");
    check(&OriginalSettings::fileWatching, &FileWatchingOptions::checkInterval, 1100,
          "file monitoring interval survives restart");
    check(&OriginalSettings::fileWatching, &FileWatchingOptions::autoReloadDelay, 1200,
          "automatic reload delay survives restart");
    check(&OriginalSettings::fileWatching, &FileWatchingOptions::flags, FileWatchingOption_LogFile,
          "file monitoring flags survive restart");
    check(&OriginalSettings::fileWatching, &FileWatchingOptions::resetOnNewFile, true,
          "file monitoring reset preference survives restart");
    check(&OriginalSettings::autoSave, &AutoSaveOptions::flags, AutoSaveOption::Default | AutoSaveOption::Periodic,
          "automatic backup flags survive restart");
    check(&OriginalSettings::autoSave, &AutoSaveOptions::periodMilliseconds, 6000U,
          "automatic backup period survives restart");
    check(&OriginalSettings::encoding, &EncodingOptions::defaultEncoding,
          EncodingSetting(EncodingChoice(FileEncoding::Utf16Be, true)), "default file encoding survives restart");
    check(&OriginalSettings::encoding, &EncodingOptions::skipUnicodeDetection, false,
          "Unicode detection preference survives restart");
    check(&OriginalSettings::encoding, &EncodingOptions::loadANSIasUTF8, false,
          "ANSI loading preference survives restart");
    check(&OriginalSettings::encoding, &EncodingOptions::loadASCIIasUTF8, false,
          "ASCII loading preference survives restart");
    check(&OriginalSettings::encoding, &EncodingOptions::loadNFOasOEM, false,
          "NFO loading preference survives restart");
    check(&OriginalSettings::encoding, &EncodingOptions::noEncodingTags, true,
          "encoding tag preference survives restart");
    check(&OriginalSettings::caret, &CaretAppearance::lineWidth, 2, "caret width survives restart");
    check(&OriginalSettings::caret, &CaretAppearance::overstrikeBlock, true,
          "overwrite caret preference survives restart");
    check(&OriginalSettings::caret, &CaretAppearance::blockAfterSelection, true,
          "selection caret preference survives restart");
    check(&OriginalSettings::caret, &CaretAppearance::blinkPeriod, 500, "caret blink interval survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::ignoreCase, true,
          "completion case preference survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::latexInputMethod, true,
          "LaTeX input preference survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::completeOption, WordCompletionOption::CloseTags,
          "completion flags survive restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::completeScope, WordCompletionScope::PlainText,
          "completion scope survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::scanWordScope, WordCompletionScope::Comment,
          "completion scanning scope survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::scanWordsTimeout, 600,
          "completion scanning timeout survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::visibleItemCount, 20,
          "completion list size survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::minWordLength, 2,
          "completion minimum word length survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::minNumberLength, 4,
          "completion minimum number length survives restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::fillUpMask, CompletionFillUp::Enter,
          "completion acceptance keys survive restart");
    check(&OriginalSettings::completion, &WordCompletionSettings::fillUpPunctuation, wxString("@"),
          "completion punctuation survives restart");
    const auto globalTabs = [](auto& values) -> auto& { return values.indentation.globalTabs; };
    check(globalTabs, &OriginalTabs::tabWidth, 8, "global tab width survives restart");
    check(globalTabs, &OriginalTabs::indentWidth, 2, "global indent width survives restart");
    check(globalTabs, &OriginalTabs::tabsAsSpaces, true, "global tabs-as-spaces preference survives restart");
}

void ClearedWindowHistory(const std::filesystem::path& directory) {
    const auto file = directory / "clear-window-history.ini";
    const auto path = TestFiles::Filename(file);
    TestFiles::WriteBytes(file,
                          "[wxnotepad]\nRunDlgSizeX=450\n[Window Position 800x600]\nWindowSizeX=640\n"
                          "WindowSizeY=480\nWindowPosX=11\nWindowPosY=22\n"
                          "[WXNOTEPAD WAYLAND WINDOW]\nWindowSizeX=900\nWindowSizeY=700\n"
                          "[Window Position Backup]\nKeep=custom\nRunDlgSizeX=123\n[Window Positioning]\nKeep=other\n"
                          "[window position 1024X768]\nRunDlgSizeX=400\n");
    SettingsStore settings(path);
    Require(settings.OriginalRunCommandWidth(1920, 1080) == 400,
            "the fallback Run width uses a real resolution, ignoring similarly named sections");
    for (const auto operation : {DenyIniAccess::Operation::Read, DenyIniAccess::Operation::Replace}) {
        const DenyIniAccess denied(path, operation);
        Require(!settings.ClearWindowPositionHistory() && settings.LoadWindowPosition({800, 600}, true) &&
                    settings.values.runCommandWidthDIP == 450,
                "a failed clear keeps the last readable window history available in memory");
    }
    Require(settings.values.runCommandWidthDIP == 450 && settings.ClearWindowPositionHistory() &&
                !settings.values.runCommandWidthDIP && !SettingsStore(path).values.runCommandWidthDIP,
            "clearing window history persists the width reset");
    IniDocument stored(path);
    Require(stored.Load() && !stored.FindValue("WindowSizeX", "Window Position 800x600") &&
                !stored.FindValue("RunDlgSizeX", "Window Position 1024x768") &&
                !stored.FindValue("WindowSizeX", "wxnotepad Wayland Window") &&
                stored.FindValue("Keep", "Window Position Backup") == "custom" &&
                stored.FindValue("Keep", "Window Positioning") == "other",
            "clear removes only resolution and Wayland records, regardless of section name case");
    std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() - std::chrono::hours(24));
    const auto clearedTime = std::filesystem::last_write_time(file);
    Require(settings.Save(false) && std::filesystem::last_write_time(file) == clearedTime,
            "automatic save after clearing window history does not rewrite the INI");
    settings.values.showToolbar = !settings.values.showToolbar;
    Require(settings.ClearWindowPositionHistory() && settings.Save(false) &&
                SettingsStore(path).values.showToolbar == settings.values.showToolbar,
            "clearing window history leaves unrelated preference changes pending");
}

void ManyWindowPositions(const std::filesystem::path& directory) {
    const auto file = directory / "many-positions.ini";
    const auto path = TestFiles::Filename(file);
    constexpr int Count = 1200;
    std::string ini;
    for (int i = 0; i < Count; ++i)
        ini += "[Window Position " + std::to_string(800 + i) + "x600]\nWindowSizeX=640\n";
    ini += "RunDlgSizeX=420\n[Window Position Backup]\nKeep=custom\n";
    TestFiles::WriteBytes(file, ini);
    SettingsStore settings(path);
    Require(settings.SuppressMessage("Notice"), "update settings before reading the original Run width");
    Require(settings.OriginalRunCommandWidth(2560, 1440) == 420, "find the last imported Run width after a write");
    Require(settings.ClearWindowPositionHistory(), "clear a large set of window positions");
    IniDocument stored(path);
    Require(stored.Load() && stored.SectionNames().size() == 2 &&
                stored.FindValue("Keep", "Window Position Backup") == "custom" &&
                stored.FindValue("Notice", "Suppressed Messages") == "1",
            "clearing many position records keeps unrelated sections");
}

void LoadOnlyPreference(const std::filesystem::path& directory) {
    const auto file = directory / "load-only.ini";
    const auto path = TestFiles::Filename(file);
    TestFiles::WriteBytes(file, "[Settings2]\nNoFileVariables=1\n");
    SettingsStore settings(path);
    Require(settings.values.encoding.noFileVariables, "the original load-only file-variable preference is read");
    settings.values.encoding.noFileVariables = false;
    Require(settings.Save(false) && SettingsStore(path).values.encoding.noFileVariables,
            "a temporary runtime override preserves the stored load-only preference");
    const DenyIniAccess denied(path);
    Require(settings.Save(false), "a saved runtime override does not repeatedly reopen the INI");
}
} // namespace

class UnchangedSettingsApp final : public wxApp {
public:
    bool OnInit() override { return true; }
    int OnRun() override {
        try {
            const wxLogNull quiet;
            if (argc == 2 && (argv[1] == "hold-update" || argv[1] == "suppress-message")) {
                ConcurrentWriter(argv[1] == "hold-update");
                return 0;
            }
            const auto file = TestFiles::TemporaryDirectory("unchanged-settings.ini");
            const auto path = TestFiles::Filename(file);
            if (argc == 2 && argv[1] == "--read-only")
                TestFiles::WriteBytes(file, "[Settings]\nWordWrap=1\n");
            else
                UnchangedSave(path, file);
            NoReadAndRetry(path, file);
            UnchangedHistory(file.parent_path());
            RetryHistoryChanges(file.parent_path());
            DuplicateFileRemoval(file.parent_path());
            PromotedFiles(file.parent_path());
            PositionsAndHistories(path, file);
            FailedPositionReads(file.parent_path());
            ConcurrentFindReplaceGeometry(file.parent_path());
            ExternalAndExplicit(path, file);
            ConcurrentViewPreferences(file.parent_path());
            ConcurrentSavePolicy(file.parent_path());
            ConcurrentStickyPosition(file.parent_path());
            ConcurrentStyleOptions(file.parent_path());
            ConcurrentToolOptions(file.parent_path());
            ConcurrentDisplayOptions(file.parent_path());
            ConcurrentDisplayControls(file.parent_path());
            ConcurrentAutoSaveOptions(file.parent_path());
            ConcurrentCheckboxes(file.parent_path());
            ConcurrentDocumentOptions(file.parent_path());
            ConcurrentHistoryCleanup(file.parent_path());
            ConcurrentSearchFlags(file.parent_path());
            ConcurrentFullHistory(file.parent_path());
            ResizeFileHistory(file.parent_path());
            ConcurrentHistoryOptions(file.parent_path());
            ConcurrentEditingPreferences(file.parent_path());
            ConcurrentCompletionPreferences(file.parent_path());
            ConcurrentPrintPreferences(file.parent_path());
            ConcurrentIndentation(file.parent_path());
            ViewNormalization(file.parent_path());
            PreferenceGroups(file.parent_path());
            ClearedWindowHistory(file.parent_path());
            ManyWindowPositions(file.parent_path());
            LoadOnlyPreference(file.parent_path());
            std::puts("PASS: unchanged settings skip INI reads and writes; real changes and explicit saves remain");
            return 0;
        } catch (const std::exception& error) {
            std::println(stderr, "FAIL: {}", error.what());
            return 1;
        }
    }
};
wxIMPLEMENT_APP(UnchangedSettingsApp);
