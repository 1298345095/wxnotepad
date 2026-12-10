#pragma once

#include "settings/auto_save_options.h"
#include <wx/timer.h>
#include <functional>
#include <optional>
#include <vector>

class EditorControl;

class BackupSchedule final : private wxTimer {
public:
    enum class Retention { KeepFiles, CleanManaged };
    using Writer = std::function<wxString(bool automatic)>;

    BackupSchedule(EditorControl& editor, AutoSaveOptions options, Writer write);
    void Configure(AutoSaveOptions options);
    void DocumentChanged();
    void Save(bool automatic);
    void Reset(Retention retention);

private:
    void Notify() override { Save(true); }
    void UpdateTimer(bool restart);
    void StopAndRelease(Retention retention);
    void RemoveManagedFile(const wxString& path) const;

    EditorControl& editor_;
    AutoSaveOptions options_;
    Writer write_;
    uint64_t observedRevision_ = 0;
    std::optional<uint64_t> lastBackupRevision_;
    bool lastBackupManaged_ = false;
    std::vector<wxString> managedPaths_;
};
