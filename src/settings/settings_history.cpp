#include "settings/settings_store.h"
#include "settings/ini_update.h"
#include "settings/recent_files.h"
#include "search/search_limits.h"
#include <algorithm>
#include <utility>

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
    auto items = document_.ReadHistory(section.name, recentFileCapacity_, true);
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
    const IniDirectoryUpdate update(Path());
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
        for (auto item = local.rbegin(); item != local.rend(); ++item) {
            if (section.IsFileHistory()) {
                RecentFiles::Add(merged, *item, recentFileCapacity_);
            } else {
                std::erase(merged, *item);
                merged.insert(merged.begin(), *item);
            }
        }
        if (!section.IsFileHistory() && merged.size() > SearchLimits::HistoryEntries)
            merged.resize(SearchLimits::HistoryEntries);
    }
    WriteHistory(section, merged);
    return merged;
}
