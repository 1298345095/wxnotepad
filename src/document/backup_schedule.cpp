#include "document/backup_schedule.h"
#include "editor/editor_control.h"
#include <wx/filefn.h>
#include <wx/log.h>
#include <algorithm>
#include <filesystem>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

BackupSchedule::BackupSchedule(EditorControl& editor, AutoSaveOptions options, Writer write)
    : editor_(editor), options_(options), write_(std::move(write)) {
}

void BackupSchedule::UpdateTimer(bool restart) {
    // AutoSave_Start repeats from the first edit. Later edits do not restart the period.
    if (!(options_.flags & AutoSaveOption::Periodic) || !options_.periodMilliseconds) {
        Stop();
    } else if (restart || !IsRunning()) {
        const auto maximumPeriod = static_cast<uint32_t>(std::numeric_limits<int>::max());
        Start(static_cast<int>(std::min(options_.periodMilliseconds, maximumPeriod)));
    }
}

void BackupSchedule::Configure(AutoSaveOptions options) {
    const bool periodChanged = options.periodMilliseconds != options_.periodMilliseconds;
    options_ = options;
    if (options_.flags & AutoSaveOption::Periodic)
        UpdateTimer(periodChanged);
    else
        StopAndRelease(Retention::CleanManaged);
}

void BackupSchedule::DocumentChanged() {
    const auto revision = editor_.DocumentRevision();
    if (revision == observedRevision_) return;
    observedRevision_ = revision;
    UpdateTimer(false);
}

void BackupSchedule::RemoveManagedFile(const ManagedBackup& backup) const {
    if ((options_.flags & AutoSaveOption::ManuallyDelete) || std::ranges::contains(loadSources_, backup.version))
        return;
    const wxLogNull quiet;
    // Save As, Save Copy or another writer can reuse the managed name.
    if (DocumentFiles::ReadEntryVersion(backup.path) == backup.version) wxRemoveFile(backup.path);
}

void BackupSchedule::StopAndRelease(Retention retention) {
    Stop();
    if (retention == Retention::CleanManaged && !(options_.flags & AutoSaveOption::ManuallyDelete)) {
        for (const auto& backup : managedBackups_)
            RemoveManagedFile(backup);
        if (lastBackupManaged_) lastBackupRevision_.reset();
    }
    managedBackups_.clear();
    lastBackupManaged_ = false;
}

void BackupSchedule::Reset(Retention retention) {
    StopAndRelease(retention);
    observedRevision_ = editor_.DocumentRevision();
    lastBackupRevision_ = observedRevision_;
}

void BackupSchedule::Save(bool automatic) try {
    const auto revision = editor_.DocumentRevision();
    const auto displaced = [](const ManagedBackup& backup) {
        const auto current = DocumentFiles::ReadEntryVersion(backup.path);
        if (current) return *current != backup.version;
        // Version queries also reject directories and links. Confirm a change
        // of entry type without following a link or assuming a read error is loss.
        namespace fs = std::filesystem;
#ifdef __WXMSW__
        const fs::path path(backup.path.ToStdWstring());
#else
        const fs::path path(backup.path.utf8_string());
#endif
        std::error_code error;
        const auto entry = fs::symlink_status(path, error);
        // A parent replaced by a file (ENOTDIR) or a link loop (ELOOP)
        // also leaves no reachable backup at the managed path.
        if (entry.type() == fs::file_type::not_found || error == std::errc::too_many_symbolic_link_levels) return true;
        return !error && entry.type() != fs::file_type::unknown && !fs::is_regular_file(entry);
    };
    const bool managed = !(options_.flags & AutoSaveOption::ManuallyDelete);
    if (automatic && revision == lastBackupRevision_) {
        // A manual backup or a deliberate release still covers the revision.
        // Retry a managed copy that disappeared after successful registration.
        if (!managed || !lastBackupManaged_ || !displaced(managedBackups_.back())) return;
    }
    // Allocate rotation storage before creating a file or retiring an old
    // recovery point. Move the returned path into its preallocated slot.
    if (automatic) managedBackups_.reserve(AutoSaveOption::MaximumManagedBackups);
    auto backup = write_(automatic);
    // The name may already refer to another file by the time the writer
    // returns. Only a confirmed copy covers this revision or enters rotation.
    if (!backup || DocumentFiles::ReadEntryVersion(backup->path) != backup->version) return;
    if (automatic) {
        // Free stale slots before rotating out a usable recovery point.
        if (managed && managedBackups_.size() == AutoSaveOption::MaximumManagedBackups)
            std::erase_if(managedBackups_, displaced);
        if (managedBackups_.size() == AutoSaveOption::MaximumManagedBackups) {
            RemoveManagedFile(managedBackups_.front());
            managedBackups_.erase(managedBackups_.begin());
        }
        managedBackups_.push_back(std::move(*backup));
    }
    lastBackupRevision_ = revision;
    lastBackupManaged_ = automatic;
} catch (const std::bad_alloc&) {
    editor_.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::BadAlloc));
} catch (const std::length_error&) {
    editor_.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::Failure));
}
