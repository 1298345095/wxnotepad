#include "document/backup_schedule.h"
#include "editor/editor_control.h"
#include <wx/filefn.h>
#include <wx/log.h>
#include <algorithm>
#include <limits>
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

void BackupSchedule::RemoveManagedFile(const wxString& path) const {
    if (options_.flags & AutoSaveOption::ManuallyDelete) return;
    const wxLogNull quiet;
    wxRemoveFile(path);
}

void BackupSchedule::StopAndRelease(Retention retention) {
    Stop();
    if (retention == Retention::CleanManaged && !(options_.flags & AutoSaveOption::ManuallyDelete)) {
        for (const auto& path : managedPaths_)
            RemoveManagedFile(path);
        if (lastBackupManaged_) lastBackupRevision_.reset();
    }
    managedPaths_.clear();
    lastBackupManaged_ = false;
}

void BackupSchedule::Reset(Retention retention) {
    StopAndRelease(retention);
    observedRevision_ = editor_.DocumentRevision();
    lastBackupRevision_ = observedRevision_;
}

void BackupSchedule::Save(bool automatic) {
    const auto revision = editor_.DocumentRevision();
    if (automatic && revision == lastBackupRevision_) return;
    const auto path = write_(automatic);
    if (path.empty()) return;
    lastBackupRevision_ = revision;
    lastBackupManaged_ = automatic;
    if (!automatic) return; // Manual backups are never rotated or removed.
    if (managedPaths_.size() == AutoSaveOption::MaximumManagedBackups) {
        RemoveManagedFile(managedPaths_.front());
        managedPaths_.erase(managedPaths_.begin());
    }
    managedPaths_.push_back(path);
}
