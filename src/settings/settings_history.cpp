#include "settings/settings_store.h"
#include "settings/ini_update.h"
#include "settings/recent_files.h"
#include "settings/search_settings.h"
#include "search/search_limits.h"
#include <algorithm>
#include <iterator>
#include <list>
#include <map>
#include <utility>

namespace {
int StoredRecentFiles(const IniDocument& document) {
    return document.ReadInt("SaveRecentFiles", RecentFiles::MinimumCapacity << 1);
}

int StoredCapacity(const IniDocument& document) {
    return std::max(StoredRecentFiles(document) >> 1, RecentFiles::MinimumCapacity);
}

void MergeFileHistory(std::vector<wxString>& merged, const std::vector<wxString>& local,
                      std::vector<wxString>::const_reverse_iterator changed, int capacity) {
    // A single prepend needs no index when the rest is already in place.
    const bool tailInPlace = std::equal(changed.base(), local.end(), merged.begin(), merged.end(), RecentFiles::Equal);
    if (tailInPlace && local.rend() - changed <= 1) {
        if (changed != local.rend()) RecentFiles::Add(merged, *changed, capacity);
        return;
    }
    // Replay MRUList::Add without scanning and rotating the whole vector
    // per promotion. Only the first occurrence of an imported duplicate
    // moves, retaining its original spelling.
    std::list<wxString> order(merged.begin(), merged.end());
    const auto less = [](const wxString& a, const wxString& b) { return RecentFiles::Compare(a, b) < 0; };
    std::map<wxString, decltype(order.begin()), decltype(less)> positions;
    for (auto it = order.begin(); it != order.end(); ++it)
        positions.try_emplace(*it, it);
    const auto additions =
        std::count_if(changed, local.rend(), [&](const auto& item) { return !positions.contains(item); });
    // Once full, replaying the untouched tail makes a peer's newest file
    // the first one evicted by the next addition.
    const auto start = !tailInPlace && std::ssize(order) + additions < capacity ? local.rbegin() : changed;
    for (auto item = start; item != local.rend(); ++item) {
        const auto found = positions.find(*item);
        if (found != positions.end()) {
            order.splice(order.begin(), order, found->second);
        } else if (item >= changed) {
            order.push_front(*item);
            positions.emplace(*item, order.begin());
            if (std::ssize(order) > capacity) {
                const auto last = positions.find(order.back());
                if (last->second == std::prev(order.end())) positions.erase(last);
                order.pop_back();
            }
        }
    }
    merged.assign(order.begin(), order.end());
}
} // namespace

void SettingsStore::HistoryOptions::MergeStored(const IniDocument& document, const HistoryOptions& previous,
                                                const OriginalSettings& current, const OriginalSettings& saved,
                                                SearchHistoryEdits edits) {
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
            searchFlags = MergeSearchFlags(current, saved, previous.searchFlags, storedFlags, edits);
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

bool SettingsStore::HistorySection::Less::operator()(const wxString& left, const wxString& right) const {
    return files ? RecentFiles::Compare(left, right) < 0 : left < right;
}

void SettingsStore::HistorySection::EraseRemoved(HistoryEntries& items) const {
    std::erase_if(items, [this](const auto& item) { return removed.contains(item); });
}

SettingsStore::HistoryEntries SettingsStore::ReadHistory(const HistorySection& section, bool* truncated) const {
    if (truncated) *truncated = false;
    if (!section.IsFileHistory()) return document_.ReadHistory(section.name, SearchLimits::HistoryEntries);
    const size_t capacity = StoredCapacity(document_);
    auto items = document_.ReadHistory(section.name, capacity + (truncated ? 1 : 0), true);
    if (truncated && items.size() > capacity) {
        *truncated = true;
        items.resize(capacity);
    }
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
    // Reopening several files can restore their original order. Remember the
    // distinct promoted prefix even when a snapshot comparison cannot see it.
    const auto index = RecentFiles::Add(values.recentFiles, path, recentFileCapacity_);
    if (index && *index >= promotedFileCount_)
        promotedFileCount_ = std::min(promotedFileCount_ + 1, values.recentFiles.size());
}

void SettingsStore::ClearRecentFiles(const wxString& currentPath) {
    if (values.saveRecentFiles) RemoveStoredHistory(recentFiles_);
    RecentFiles::ClearKeepingCurrent(values.recentFiles, currentPath);
    promotedFileCount_ = values.recentFiles.size();
}

void SettingsStore::ClearSearchHistory(bool replacement) {
    auto& section = replacement ? recentReplace_ : recentFind_;
    if (values.saveFindReplace) RemoveStoredHistory(section);
    (values.*section.entries).clear();
}

void SettingsStore::RemoveRecentFile(size_t index) {
    const auto& files = values.recentFiles;
    if (index >= files.size()) return;
    // Removing an imported duplicate also removes its promoted copy.
    if (std::any_of(files.begin(), files.begin() + std::min(promotedFileCount_, files.size()),
                    [&](const auto& file) { return RecentFiles::Equal(file, files[index]); }))
        --promotedFileCount_;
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
        section.removed.insert(*singleFile);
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
    const auto markRemoved = [&](const HistoryEntries& items) { section.removed.insert(items.begin(), items.end()); };
    markRemoved(stored);
    markRemoved(values.*section.entries);
    if (savedValues_) markRemoved((*savedValues_).*section.entries);
}

void SettingsStore::ConfirmHistoryRemovals(HistorySection& section) {
    if (section.removed.empty()) return;
    if (savedValues_) section.EraseRemoved((*savedValues_).*section.entries);
    section.removed.clear();
}

std::optional<SettingsStore::HistoryEntries> SettingsStore::MergeHistory(const HistorySection& section, bool enabled,
                                                                         size_t promoted) {
    const auto& local = values.*section.entries;
    if (section.removed.empty() && (!enabled || (local.empty() && !section.IsFileHistory()))) return std::nullopt;
    bool truncated = false;
    auto merged = ReadHistory(section, &truncated);
    // A peer may have filled the file list since this window cleared it.
    // Apply the new limit without importing the peer's files into an empty window.
    if (local.empty() && section.removed.empty()) {
        if (truncated) WriteHistory(section, merged);
        return std::nullopt;
    }
    section.EraseRemoved(merged);
    if (enabled) {
        const HistoryEntries empty;
        const auto& previous = savedValues_ ? (*savedValues_).*section.entries : empty;
        promoted = std::min(promoted, local.size());
        if (!promoted && section.removed.empty() && local == previous && merged != local) {
            // A smaller limit can hide old paths without changing the local
            // list. Commit the peer's current prefix so they stay evicted.
            if (truncated) WriteHistory(section, merged);
            return merged;
        }
        const int capacity =
            section.IsFileHistory() ? StoredCapacity(document_) : static_cast<int>(SearchLimits::HistoryEntries);
        const auto equal = [&](const wxString& left, const wxString& right) {
            return section.IsFileHistory() ? RecentFiles::Equal(left, right) : left == right;
        };
        // Additions and promotions form a prefix. The untouched tail remains
        // in its original relative order, possibly with gaps.
        auto prior = previous.rbegin();
        auto changed = local.rbegin();
        const auto limit = local.rend() - promoted;
        for (; changed != limit; ++changed) {
            prior = std::find_if(prior, previous.rend(), [&](const auto& old) { return equal(old, *changed); });
            if (prior == previous.rend() || section.removed.contains(*changed)) break;
            ++prior;
        }
        if (section.IsFileHistory()) {
            MergeFileHistory(merged, local, changed, capacity);
        } else {
            const auto stored = [&](const wxString& item) { return std::ranges::contains(merged, item); };
            // As with files, keep MergeSave order while there is spare capacity.
            const auto additions =
                std::count_if(changed, local.rend(), [&](const auto& item) { return !stored(item); });
            const auto start = std::ssize(merged) + additions < capacity ? local.rbegin() : changed;
            for (auto item = start; item != local.rend(); ++item) {
                if (item < changed && !stored(*item)) continue;
                std::erase(merged, *item);
                merged.insert(merged.begin(), *item);
            }
            if (merged.size() > static_cast<size_t>(capacity)) merged.resize(capacity);
        }
    }
    WriteHistory(section, merged);
    return merged;
}
