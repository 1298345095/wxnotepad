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
        Reset(Retention::CleanManaged);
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

void BackupSchedule::Reset(Retention retention) {
    Stop();
    observedRevision_ = lastBackupRevision_ = editor_.DocumentRevision();
    if (retention == Retention::CleanManaged) {
        for (const auto& path : managedPaths_)
            RemoveManagedFile(path);
    }
    managedPaths_.clear();
}

void BackupSchedule::Save(bool automatic) {
    const auto revision = editor_.DocumentRevision();
    if (automatic && revision == lastBackupRevision_) return;
    const auto path = write_(automatic);
    if (path.empty()) return;
    lastBackupRevision_ = revision;
    if (!automatic) return; // Manual backups are never rotated or removed.
    if (managedPaths_.size() == AutoSaveOption::MaximumManagedBackups) {
        RemoveManagedFile(managedPaths_.front());
        managedPaths_.erase(managedPaths_.begin());
    }
    managedPaths_.push_back(path);
}
