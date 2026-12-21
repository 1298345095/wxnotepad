#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <wx/string.h>

class wxFile;

namespace DocumentFiles {
enum class SaveDisposition { Replace, CreateNew };

struct FileVersion {
    bool exists = false;
    uintmax_t device = 0;
    uintmax_t file = 0;
    uint64_t lastWrite = 0;
    uintmax_t size = 0;
    bool operator==(const FileVersion&) const = default;
};
// A missing destination is distinct from a failed metadata query.
std::optional<FileVersion> ReadVersion(const wxString& path);
std::optional<FileVersion> ReadVersion(const wxFile& file);
bool CopyReplacedSource(const wxString& source, const wxString& destination, const FileVersion& saved);
// Inspect the entry a rename or removal would affect, without following a final link.
std::optional<FileVersion> ReadEntryVersion(const wxString& path);

struct ReadOnlyState {
    bool readOnly = false;
    bool flag = false;
    wxString changeError;
};

ReadOnlyState ReadReadOnlyState(const wxString& path);
wxString ToggleReadOnly(const wxString& path);
struct WriteTimeUpdate {
    FileVersion before;
    std::optional<FileVersion> after;
};
std::optional<WriteTimeUpdate> UpdateWriteTime(const wxString& path);
// Save Copy deliberately creates its destination before cleanup or an encoding
// decision. A cancelled copy leaves a new empty file and retains existing bytes.
wxString PrepareSaveCopy(const wxString& destination);
// Anchor a literal document name before loading or forwarding it to another process.
wxString AbsoluteDocumentPath(const wxString& path);
// Compare supplied names without expanding variables or following links.
int ComparePathNames(const wxString& left, const wxString& right);
// Resolve the directory entry used by a save, including a final symbolic link.
std::optional<wxString> ResolveSaveDestination(const wxString& destination);

// One save owns its safe-write sibling and optional original timestamps.
// Prepare checks write access before any cleanup changes editor text; Commit
// also prepares when no early check was needed. Destruction removes an
// uncommitted sibling. Only a successful Commit replaces the destination.
// The destination is supplied at each phase because an encoding-loss decision
// can enter a modal loop and change the session's live save destination.
class SaveTransaction final {
public:
    explicit SaveTransaction(bool preserveTimes = false);
    ~SaveTransaction();
    SaveTransaction(const SaveTransaction&) = delete;
    SaveTransaction& operator=(const SaveTransaction&) = delete;
    wxString Prepare(const wxString& destination);
    wxString Commit(const wxString& destination, std::string_view bytes,
                    SaveDisposition disposition = SaveDisposition::Replace,
                    std::optional<FileVersion> expected = std::nullopt);
    FileVersion CommittedVersion() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace DocumentFiles
