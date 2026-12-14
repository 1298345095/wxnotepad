#include "settings/settings_store.h"
#include "settings/ini_update.h"
#include "settings/recent_files.h"
#include "settings/search_settings.h"
#include "search/search_limits.h"
#include <algorithm>
#include <iterator>
#include <utility>

namespace {
int StoredRecentFiles(const IniDocument& document) {
    return document.ReadInt("SaveRecentFiles", RecentFiles::MinimumCapacity << 1);
}

int StoredCapacity(const IniDocument& document) {
    return std::max(StoredRecentFiles(document) >> 1, RecentFiles::MinimumCapacity);
}
} // namespace

void SettingsStore::HistoryOptions::MergeStored(const IniDocument& document, const HistoryOptions& previous,
                                                const OriginalSettings& current, const OriginalSettings& saved) {
    if (saveFiles == previous.saveFiles) saveFiles = (StoredRecentFiles(document) & 1) != 0;
    if (capacity == previous.capacity) capacity = StoredCapacity(document);
    const bool localSearchEnabled = saveSearch;
    if (saveSearch == previous.saveSearch) saveSearch = document.ReadBool("SaveFindReplace", false);
    const auto changed = dialogOptions ^ previous.dialogOptions;
    const auto stored = document.ReadInt("FindReplaceOption", FindReplaceOption_Default);
    dialogOptions = (dialogOptions & changed) | (stored & ~changed);
    if (saveSearch) {
        const int storedFlags = document.ReadInt("FindReplaceFlag", 0);
        if (!localSearchEnabled)
            searchFlags = storedFlags;
        else if (previous.saveSearch)
            searchFlags = MergeSearchFlags(current, saved, previous.searchFlags, storedFlags);
    }
}

void SettingsStore::HistoryOptions::Write(IniDocument& document, const OriginalSettings& defaults) const {
    document.WriteInt("SaveRecentFiles", (RecentFiles::ClampCapacity(capacity) << 1) | static_cast<int>(saveFiles),
                      RecentFiles::MinimumCapacity << 1);
    document.WriteBool("SaveFindReplace", saveSearch, defaults.saveFindReplace);
    document.WriteInt("FindReplaceOption", dialogOptions, defaults.findReplaceOption);
    // Original FindReplaceOpacityLevel, like OpacityLevel, is Settings2 load-only.
    document.WriteInt("FindReplaceFlag", saveSearch ? searchFlags : defaults.findReplaceFlag, defaults.findReplaceFlag);
}

bool SettingsStore::HistorySection::IsRemoved(const wxString& item) const {
    return std::ranges::any_of(removed, [&](const wxString& entry) {
        return IsFileHistory() ? RecentFiles::Equal(entry, item) : entry == item;
    });
}

void SettingsStore::HistorySection::MarkRemoved(const HistoryEntries& items) {
    for (const auto& item : items)
        if (!IsRemoved(item)) removed.push_back(item);
}

void SettingsStore::HistorySection::EraseRemoved(HistoryEntries& items) const {
    std::erase_if(items, [this](const auto& item) { return IsRemoved(item); });
}

SettingsStore::HistoryEntries SettingsStore::ReadHistory(const HistorySection& section) const {
    if (!section.IsFileHistory()) return document_.ReadHistory(section.name, SearchLimits::HistoryEntries);
    auto items = document_.ReadHistory(section.name, StoredCapacity(document_), true);
    for (auto& path : items)
        path = RecentFiles::ExpandPath(path);
    return items;
}

void SettingsStore::WriteHistory(const HistorySection& section, const HistoryEntries& items) {
    if (!section.IsFileHistory()) {
        document_.ReplaceHistorySection(section.name, items);
        return;
    }
    HistoryEntries portable;
    portable.reserve(items.size());
    for (const auto& path : items)
        portable.push_back(RecentFiles::PortablePath(path, values.relativeFileMRU, values.portableMyDocs));
    document_.ReplaceHistorySection(section.name, portable);
}

void SettingsStore::AddRecentFile(const wxString& path) {
    RecentFiles::Add(values.recentFiles, path, recentFileCapacity_);
}

void SettingsStore::ClearRecentFiles(const wxString& currentPath) {
    if (values.saveRecentFiles) RemoveStoredHistory(recentFiles_);
    RecentFiles::ClearKeepingCurrent(values.recentFiles, currentPath);
}

void SettingsStore::ClearSearchHistory(bool replacement) {
    auto& section = replacement ? recentReplace_ : recentFind_;
    if (values.saveFindReplace) RemoveStoredHistory(section);
    (values.*section.entries).clear();
}

void SettingsStore::RemoveRecentFile(size_t index) {
    if (const auto removed = RecentFiles::RemoveAt(values.recentFiles, index))
        RemoveStoredHistory(recentFiles_, &*removed);
}

void SettingsStore::RemoveStoredHistory(HistorySection& section, const wxString* singleFile) {
    IniDocument latest(Path());
    IniDirectoryUpdate update(Path());
    const bool loaded = update.Load(latest);
    if (loaded) document_ = std::move(latest);
    auto stored = ReadHistory(section);
    if (singleFile) {
        section.MarkRemoved({*singleFile});
        if (!loaded) return;
        section.EraseRemoved(stored);
        WriteHistory(section, stored);
        if (update.Commit(document_)) ConfirmHistoryRemovals(section);
        return;
    }
    if (loaded) {
        document_.ReplaceHistorySection(section.name, {});
        if (update.Commit(document_)) {
            if (savedValues_) ((*savedValues_).*section.entries).clear();
            section.removed.clear();
            return;
        }
    }
    // Retry only the entries known at Clear. A blanket clear here would erase
    // entries another instance added between the failed write and the retry.
    section.MarkRemoved(stored);
    section.MarkRemoved(values.*section.entries);
    if (savedValues_) section.MarkRemoved((*savedValues_).*section.entries);
}

void SettingsStore::ConfirmHistoryRemovals(HistorySection& section) {
    if (section.removed.empty()) return;
    if (savedValues_) section.EraseRemoved((*savedValues_).*section.entries);
    section.removed.clear();
}

std::optional<SettingsStore::HistoryEntries> SettingsStore::MergeHistory(const HistorySection& section, bool enabled) {
    const auto& local = values.*section.entries;
    if (section.removed.empty() && (!enabled || local.empty())) return std::nullopt;
    auto merged = ReadHistory(section);
    section.EraseRemoved(merged);
    if (enabled) {
        const HistoryEntries empty;
        const auto& previous = savedValues_ ? (*savedValues_).*section.entries : empty;
        if (section.removed.empty() && local == previous && merged != local) return merged;
        const int capacity =
            section.IsFileHistory() ? StoredCapacity(document_) : static_cast<int>(SearchLimits::HistoryEntries);
        const auto equal = [&](const wxString& left, const wxString& right) {
            return section.IsFileHistory() ? RecentFiles::Equal(left, right) : left == right;
        };
        const auto stored = [&](const wxString& item) {
            return std::ranges::any_of(merged, [&](const auto& old) { return equal(old, item); });
        };
        // Additions and promotions form a prefix. The untouched tail remains
        // in its original relative order, possibly with gaps.
        auto prior = previous.rbegin();
        auto changed = local.rbegin();
        for (; changed != local.rend(); ++changed) {
            prior = std::find_if(prior, previous.rend(), [&](const auto& old) { return equal(old, *changed); });
            if (prior == previous.rend() || section.IsRemoved(*changed)) break;
            ++prior;
        }
        // Replaying an unchanged file list would look up and rotate every
        // entry. If the saved list is already the untouched tail, only the
        // new prefix needs to move to the front.
        const bool tailInPlace =
            section.IsFileHistory() && std::equal(changed.base(), local.end(), merged.begin(), merged.end(), equal);
        auto start = changed;
        if (!tailInPlace) {
            // Keep MergeSave order when everything fits. Otherwise replay only
            // local changes so shared old entries cannot evict a peer's new ones.
            const auto additions =
                std::count_if(changed, local.rend(), [&](const auto& item) { return !stored(item); });
            if (std::ssize(merged) + additions <= capacity) start = local.rbegin();
        }
        for (auto item = start; item != local.rend(); ++item) {
            if (item < changed && !stored(*item)) continue;
            if (section.IsFileHistory()) {
                RecentFiles::Add(merged, *item, capacity);
            } else {
                std::erase(merged, *item);
                merged.insert(merged.begin(), *item);
            }
        }
        if (merged.size() > static_cast<size_t>(capacity)) merged.resize(capacity);
    }
    WriteHistory(section, merged);
    return merged;
}
