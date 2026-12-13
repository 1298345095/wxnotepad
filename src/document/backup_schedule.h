#pragma once

#include "document/document_file.h"
#include "settings/auto_save_options.h"
#include <wx/timer.h>
#include <wx/scopeguard.h>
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

    // Save or Discard can clean managed copies inside a modal Open decision.
    // Protect by identity so opening through another spelling works too.
    [[nodiscard]] auto ProtectLoadSource(const wxString& path) {
        const auto version = path.empty() || managedBackups_.empty() ? std::nullopt : DocumentFiles::ReadVersion(path);
        if (version) loadSources_.push_back(*version);
        return wxMakeGuard([this, added = version.has_value()] {
            if (added) loadSources_.pop_back();
        });
    }

private:
    struct ManagedBackup {
        wxString path;
        DocumentFiles::FileVersion version;
    };
    void Notify() override { Save(true); }
    void UpdateTimer(bool restart);
    void StopAndRelease(Retention retention);
    void RemoveManagedFile(const ManagedBackup& backup) const;

    EditorControl& editor_;
    AutoSaveOptions options_;
    Writer write_;
    uint64_t observedRevision_ = 0;
    std::optional<uint64_t> lastBackupRevision_;
    bool lastBackupManaged_ = false;
    std::vector<ManagedBackup> managedBackups_;
    std::vector<DocumentFiles::FileVersion> loadSources_;
};
