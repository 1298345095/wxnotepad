#include "document/document_file.h"
#include "document/file_blocks.h"
#include <array>
#include <chrono>
#include <filesystem>
#include <optional>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/translation.h>
#include <wx/utils.h>
#include <cstdio>
#ifdef __WXMSW__
#include <io.h>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
// The original ignores query/restore failures: a successful content save stays
// successful. Preserve every settable time around the existing safe-write path.
#ifdef __WXMSW__
using FileTimes = FILE_BASIC_INFO;
std::optional<FILETIME> ReadAccessTime(const wxString& path) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(path.wc_str(), GetFileExInfoStandard, &attributes)) return std::nullopt;
    if (attributes.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        // Path attributes describe a final symbolic link itself; the command's
        // normal CreateFile follows it. Capture the same target's access time.
        std::error_code error;
        const auto target = std::filesystem::canonical(std::filesystem::path(path.ToStdWstring()), error);
        if (error || !GetFileAttributesExW(target.c_str(), GetFileExInfoStandard, &attributes)) return std::nullopt;
    }
    return attributes.ftLastAccessTime;
}
std::optional<FileTimes> ReadFileTimes(const wxString& path) {
    const auto file = CreateFileW(path.wc_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    FileTimes times{};
    const bool read = GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof(times)) != 0;
    CloseHandle(file);
    return read ? std::optional<FileTimes>(times) : std::nullopt;
}
#else
struct FileTimes {
    timespec access;
    timespec modified;
};
std::optional<FileTimes> ReadFileTimes(const wxString& path) {
    struct stat info{};
    if (::stat(path.utf8_str(), &info) != 0) return std::nullopt;
    return FileTimes{info.st_atim, info.st_mtim};
}
#endif

} // namespace

int DocumentFiles::ComparePathNames(const wxString& left, const wxString& right) {
#ifdef __WXMSW__
    return CompareStringOrdinal(left.wc_str(), -1, right.wc_str(), -1, TRUE) - CSTR_EQUAL;
#else
    return left.Cmp(right);
#endif
}

wxString DocumentFiles::AbsoluteDocumentPath(const wxString& path) {
#ifdef __WXMSW__
    wxFileName name(path);
    name.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE | wxPATH_NORM_LONG | wxPATH_NORM_SHORTCUT);
    return name.GetFullPath();
#else
    std::error_code error;
    auto absolute = std::filesystem::absolute(std::filesystem::path(path.utf8_string()), error);
    if (error) return {};
    // POSIX resolves directory links before "..". Resolve only through the
    // last parent traversal so that later links retain their original names.
    const auto& name = absolute.native();
    constexpr std::string_view traversal = "/..";
    const auto parent = name.ends_with(traversal) ? name.size() - traversal.size() : name.rfind("/../");
    if (parent != std::string::npos) {
        const auto end = parent + traversal.size();
        const auto prefix = std::filesystem::canonical(name.substr(0, end), error);
        // Preserve invalid paths for the normal open/create error handling.
        // Lexically erasing a missing directory could select a different file.
        if (error) return wxString::FromUTF8(name);
        if (end == name.size()) return wxString::FromUTF8(prefix.native());
        absolute = prefix / std::filesystem::path(name.substr(end)).relative_path();
    }
    return wxString::FromUTF8(absolute.lexically_normal().native());
#endif
}

std::optional<wxString> DocumentFiles::ResolveSaveDestination(const wxString& destination) {
#ifdef __WXMSW__
    const auto attributes = GetFileAttributesW(destination.wc_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return destination;
    const std::filesystem::path path(destination.ToStdWstring());
#else
    const std::filesystem::path path(destination.utf8_string());
#endif
    std::error_code error;
    auto target = std::filesystem::absolute(path, error);
    if (error) return std::nullopt;
    constexpr unsigned MaximumLinkTraversals = 40;
    for (unsigned links = 0; links <= MaximumLinkTraversals; ++links) {
        // A missing parent cannot host a safe-write sibling. In particular,
        // weakly_canonical would erase a missing component followed by "..".
        const auto parent = std::filesystem::canonical(target.parent_path(), error);
        if (error) return std::nullopt;
        target = parent / target.filename();
        const auto status = std::filesystem::symlink_status(target, error);
        if (error && error != std::errc::no_such_file_or_directory) return std::nullopt;
        if (!std::filesystem::is_symlink(status)) {
            // wxFileExists excludes pipes and other special entries. Treating
            // them as absent would let the final rename destroy the entry.
            if (status.type() != std::filesystem::file_type::not_found && !std::filesystem::is_regular_file(status) &&
                !std::filesystem::is_directory(status))
                return std::nullopt;
#ifdef __WXMSW__
            return wxString(target.native());
#else
            // A link may introduce non-UTF-8 bytes. An empty path would let
            // save preparation create a sibling in the working directory.
            const auto resolved = wxString::FromUTF8(target.native());
            if (resolved.empty()) return std::nullopt;
            return resolved;
#endif
        }
        if (links == MaximumLinkTraversals) return std::nullopt;
        const auto link = std::filesystem::read_symlink(target, error);
        if (error) return std::nullopt;
        target = link.is_absolute() ? link : target.parent_path() / link;
    }
    return std::nullopt;
}

namespace {
struct PendingSave {
    wxString path;
    wxFile file;
    std::optional<DocumentFiles::FileVersion> identity;

    // Only our own incomplete writes can leave an indeterminate length.
    std::optional<uintmax_t> expectedSize = 0;
    std::optional<FileTimes> originalTimes;

    std::optional<DocumentFiles::FileVersion> OwnedVersion() const {
        if (path.empty() || !identity) return std::nullopt;
        const auto entry = DocumentFiles::ReadEntryVersion(path);
        if (!entry || !entry->exists || entry->device != identity->device || entry->file != identity->file ||
            (expectedSize && entry->size != *expectedSize))
            return std::nullopt;
        return entry;
    }
    ~PendingSave() {
        file.Close();
        if (OwnedVersion()) wxRemoveFile(path);
    }
};

#ifdef __WXMSW__
constexpr bool CanRetryReplacement(DWORD error) noexcept {
    // ReplaceFile retains both names when it cannot remove the old file.
    // Its two move failures can leave the destination missing or renamed.
    return error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION || error == ERROR_ALREADY_EXISTS ||
           error == ERROR_FILE_EXISTS || error == ERROR_UNABLE_TO_REMOVE_REPLACED;
}

bool ReplaceDestination(const PendingSave& temporary, const wxString& destination,
                        const std::optional<DocumentFiles::FileVersion>& expected) {
    constexpr auto SharingRetryBudget = std::chrono::seconds(1);
    constexpr DWORD SharingRetryIntervalMilliseconds = 10;
    const auto deadline = std::chrono::steady_clock::now() + SharingRetryBudget;
    for (;;) {
        if (temporary.OwnedVersion() != temporary.identity) {
            SetLastError(ERROR_FILE_NOT_FOUND);
            return false;
        }
        if (expected && DocumentFiles::ReadEntryVersion(destination) != expected) {
            SetLastError(ERROR_FILE_INVALID);
            return false;
        }
        // Replacing an existing file merges its named streams into the prepared file.
        if (ReplaceFileW(destination.wc_str(), temporary.path.wc_str(), nullptr, 0, nullptr, nullptr)) return true;
        auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND && !expected) {
            if (MoveFileExW(temporary.path.wc_str(), destination.wc_str(), MOVEFILE_WRITE_THROUGH)) return true;
            error = GetLastError();
        }
        if (!CanRetryReplacement(error) || std::chrono::steady_clock::now() >= deadline) {
            SetLastError(error);
            return false;
        }
        // A reader can allow writes while briefly denying atomic replacement.
        // Keep the prepared bytes intact and do not enter a nested UI loop.
        Sleep(SharingRetryIntervalMilliseconds);
    }
}

#endif

wxString PrepareSave(const wxString& destination, PendingSave& temporary) {
    // Errors are returned to the application instead of opening wx log dialogs.
    wxLogNull quiet;
    if (wxDirExists(destination)) return _("Choose a file as the save destination.");
    if (wxFileExists(destination)) {
        wxFile existing(destination, wxFile::read_write);
        if (!existing.IsOpened()) return _("Could not open the destination for writing.");
    }
    const auto directory = wxFileName(destination).GetPath();
    const wxFileName sibling(directory.empty() ? wxString(".") : directory, ".wxnotepad-");
    temporary.path = wxFileName::CreateTempFileName(sibling.GetFullPath(), &temporary.file);
    if (temporary.path.empty())
        return _("Could not create a temporary file beside the destination. Check the folder and access permissions.");
    temporary.identity = DocumentFiles::ReadVersion(temporary.file);
    if (!temporary.identity) return _("Could not open the destination for writing.");
    return {};
}

wxString WriteSafely(const wxString& destination, std::string_view bytes, PendingSave& temporary,
                     DocumentFiles::SaveDisposition disposition,
                     const std::optional<DocumentFiles::FileVersion>& expected) {
    wxLogNull quiet;
    // A modal decision can outlive the original directory entry. Never write
    // through a displaced handle or leave an unexpected tail in the saved bytes.
    if (!temporary.OwnedVersion()) return _("Could not open the destination for writing.");
    temporary.expectedSize.reset();
    const bool written = DocumentFiles::TransferFileBlocks(bytes.size(), [&](size_t offset, size_t count) {
        return temporary.file.Write(bytes.data() + offset, count) == count;
    });
    if (!written || !temporary.file.Flush())
        return _("Could not write the complete file. Check free space and access permissions.");
#ifndef __WXMSW__
    if (struct stat existing{}; ::lstat(destination.utf8_str(), &existing) == 0) {
        // ResolveSaveDestination already resolved links. Check the entry that
        // rename would replace again after the potentially long write.
        if (!S_ISREG(existing.st_mode)) return _("Could not open the destination for writing.");
        constexpr mode_t AccessPermissions = S_IRWXU | S_IRWXG | S_IRWXO;
        if (::fchmod(temporary.file.fd(), existing.st_mode & AccessPermissions) != 0)
            // TRANSLATORS: New wxnotepad save error when retaining an existing POSIX file's access permissions fails.
            return _("Could not preserve the destination's file permissions.");
    } else if (errno != ENOENT) {
        return _("Could not open the destination for writing.");
    }
    if (temporary.originalTimes) {
        const std::array fields{temporary.originalTimes->access, temporary.originalTimes->modified};
        ::futimens(temporary.file.fd(), fields.data());
    }
#endif
    if (!temporary.file.Close()) return _("Could not close the completed temporary file.");
    temporary.expectedSize = bytes.size();
    // Capture the closed sibling before publication. A later lookup by the
    // destination name could acknowledge another writer's changes.
    const auto completed = temporary.OwnedVersion();
    if (!completed) return _("Could not open the destination for writing.");
    temporary.identity = completed;
    // External editors do not participate in our INI directory lock. Check
    // after flushing the sibling, as close as possible to publication.
    if (expected && DocumentFiles::ReadEntryVersion(destination) != expected)
        return _("Could not open the destination for writing.");
    // Recovery after a deletion prompt must never replace a concurrent writer's file.
    const bool createNew = disposition == DocumentFiles::SaveDisposition::CreateNew;
#ifdef __WXMSW__
    const bool replaced = createNew
                              ? MoveFileExW(temporary.path.wc_str(), destination.wc_str(), MOVEFILE_WRITE_THROUGH) != 0
                              : ReplaceDestination(temporary, destination, expected);
#else
    if (createNew) {
        // Publish the completed sibling exclusively. PendingSave removes the temporary name.
        if (::link(temporary.path.utf8_str(), destination.utf8_str()) == 0) return {};
        return _("Could not open the destination for writing.");
    }
    const bool replaced = ::rename(temporary.path.utf8_str(), destination.utf8_str()) == 0;
#endif
    if (!replaced) {
        const wxString detail(wxSysErrorMsg());
        return wxString::Format(_("Could not replace the destination: %s"), detail);
    }
    temporary.path.clear();
    return {};
}

} // namespace

namespace DocumentFiles {
namespace {
#ifdef __WXMSW__
std::optional<FileVersion> VersionFromHandle(HANDLE handle, bool rejectLinks = false) {
    BY_HANDLE_FILE_INFORMATION info{};
    const bool read = GetFileInformationByHandle(handle, &info) != 0;
    if (!read || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (rejectLinks && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)))
        return {};
    const auto combine = [](DWORD high, DWORD low) { return (static_cast<uint64_t>(high) << 32) | low; };
    return FileVersion{true, info.dwVolumeSerialNumber, combine(info.nFileIndexHigh, info.nFileIndexLow),
                       combine(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime),
                       combine(info.nFileSizeHigh, info.nFileSizeLow)};
}

// ReplaceFile can advance the write time while merging named streams. Only
// accept that timestamp if the same file still contains the bytes we wrote.
void CheckMergedStreams(const wxString& path, std::string_view bytes, FileVersion& saved) {
    const auto current = ReadEntryVersion(path);
    if (!current || current->lastWrite == saved.lastWrite) return;
    auto candidate = saved;
    candidate.lastWrite = current->lastWrite;
    if (candidate != *current) return;

    wxLogNull quiet;
    wxFile file(path, wxFile::read);
    if (ReadVersion(file) != candidate) return;
    constexpr size_t CompareBlockSize = 64 * 1024;
    std::array<char, CompareBlockSize> buffer;
    while (!bytes.empty()) {
        const auto block = bytes.substr(0, buffer.size());
        if (file.Read(buffer.data(), block.size()) != static_cast<wxFileOffset>(block.size()) ||
            block != std::string_view(buffer.data(), block.size()))
            return;
        bytes.remove_prefix(block.size());
    }
    if (ReadVersion(file) == candidate) saved = candidate;
}

bool SetFileTimes(const wxString& path, FileTimes times, const FileVersion& saved) {
    const auto file = CreateFileW(path.wc_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool set = VersionFromHandle(file, true) == saved &&
                     SetFileInformationByHandle(file, FileBasicInfo, &times, sizeof(times)) != 0;
    CloseHandle(file);
    return set;
}
#else
std::optional<FileVersion> VersionFromStat(const struct stat& info) {
    if (!S_ISREG(info.st_mode)) return std::nullopt;
    const auto modified = std::chrono::seconds(info.st_mtim.tv_sec) + std::chrono::nanoseconds(info.st_mtim.tv_nsec);
    return FileVersion{true, info.st_dev, info.st_ino, static_cast<uint64_t>(modified.count()),
                       static_cast<uintmax_t>(info.st_size)};
}
#endif
} // namespace

std::optional<FileVersion> ReadVersion(const wxFile& file) {
    if (!file.IsOpened()) return std::nullopt;
#ifdef __WXMSW__
    return VersionFromHandle(reinterpret_cast<HANDLE>(_get_osfhandle(file.fd())));
#else
    struct stat info{};
    if (::fstat(file.fd(), &info) != 0) return std::nullopt;
    return VersionFromStat(info);
#endif
}

namespace {
std::optional<FileVersion> PathVersion(const wxString& path, bool followLinks) {
#ifdef __WXMSW__
    const auto handle = CreateFileW(path.wc_str(), FILE_READ_ATTRIBUTES,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    followLinks ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return FileVersion{};
        return std::nullopt;
    }
    const auto version = VersionFromHandle(handle, !followLinks);
    CloseHandle(handle);
    return version;
#else
    struct stat info{};
    if ((followLinks ? ::stat : ::lstat)(path.utf8_str(), &info) != 0) {
        if (errno == ENOENT) return FileVersion{};
        return std::nullopt;
    }
    return VersionFromStat(info);
#endif
}
} // namespace

std::optional<FileVersion> ReadVersion(const wxString& path) {
    return PathVersion(path, true);
}

bool CopyReplacedSource(const wxString& source, const wxString& destination, const FileVersion& saved) {
    // Compare after the safe write. Replacing one hard link may have
    // separated it from the source, while a symbolic link still follows it.
    return !source.empty() && saved.exists && (destination == source || saved == ReadVersion(source));
}

std::optional<FileVersion> ReadEntryVersion(const wxString& path) {
    return PathVersion(path, false);
}

struct SaveTransaction::State {
    bool preserveTimes;
    wxString destination;
    std::unique_ptr<PendingSave> temporary;
    FileVersion committed;
};

SaveTransaction::SaveTransaction(bool preserveTimes) : state_(std::make_unique<State>(preserveTimes)) {
}

SaveTransaction::~SaveTransaction() = default;

wxString SaveTransaction::Prepare(const wxString& destination) {
    auto& state = *state_;
    const auto target = ResolveSaveDestination(destination);
    if (!target) return _("Could not open the destination for writing.");
    if (state.temporary && !state.temporary->path.empty() && state.destination == *target) return {};
    auto temporary = std::make_unique<PendingSave>();
    const auto error = PrepareSave(*target, *temporary);
    if (!error.empty()) return error;
    if (state.preserveTimes) {
        // OPEN_ALWAYS in the original captures a new file's initial timestamps.
        // Our new file is the safe-write sibling until replacement commits it.
        temporary->originalTimes = ReadFileTimes(wxFileExists(*target) ? *target : temporary->path);
    }
    state.destination = *target;
    state.temporary = std::move(temporary);
    return {};
}

wxString SaveTransaction::Commit(const wxString& destination, std::string_view bytes, SaveDisposition disposition,
                                 std::optional<FileVersion> expected) {
    state_->committed = {};
    const auto prepared = Prepare(destination);
    if (!prepared.empty()) return prepared;
    auto& state = *state_;
    const auto error = WriteSafely(state.destination, bytes, *state.temporary, disposition, expected);
    auto temporary = std::move(state.temporary);
    if (!error.empty()) return error;
    state.committed = *temporary->identity;
#ifdef __WXMSW__
    if (disposition == SaveDisposition::Replace) CheckMergedStreams(state.destination, bytes, state.committed);
    // ReplaceFile merges metadata, so restore times on the published file
    // only if the opened handle still identifies our version.
    if (temporary->originalTimes && SetFileTimes(state.destination, *temporary->originalTimes, state.committed))
        state.committed.lastWrite = static_cast<uint64_t>(temporary->originalTimes->LastWriteTime.QuadPart);
#endif
    return {};
}

FileVersion SaveTransaction::CommittedVersion() const {
    return state_->committed;
}

wxString PrepareSaveCopy(const wxString& destination) {
    // Original Save Copy opens/creates the destination before cleanup and
    // legacy-loss confirmation. Cancel keeps a new empty file, while an
    // existing file retains its bytes.
    wxLogNull quiet;
    wxFile file;
    if (wxDirExists(destination)) return _("Choose a file as the save destination.");
    const auto target = ResolveSaveDestination(destination);
    if (!target) return _("Could not open the destination for writing.");
    // The final safe write inherits this placeholder's permissions.
    const bool opened = wxFileExists(*target) ? file.Open(*target, wxFile::read_write)
                                              : file.Create(*target, false, wxS_IRUSR | wxS_IWUSR);
    if (!opened || !file.Close()) return _("Could not open the destination for writing.");
    return {};
}

namespace {
struct ReadOnlyQuery {
    ReadOnlyState state;
#ifdef __WXMSW__
    DWORD attributes = INVALID_FILE_ATTRIBUTES;
#else
    struct stat info{};
#endif
};

ReadOnlyQuery QueryReadOnlyMetadata(const wxString& path) {
    ReadOnlyQuery result;
    if (path.empty()) {
        // TRANSLATORS: IDM_FILE_READONLY_FILE unavailable for an unnamed document; no parameters.
        result.state.changeError = _("Save the document before changing file permissions.");
        return result;
    }
#ifdef __WXMSW__
    result.attributes = GetFileAttributesW(path.wc_str());
    if (result.attributes == INVALID_FILE_ATTRIBUTES)
        // TRANSLATORS: IDM_FILE_READONLY_FILE metadata error; %s is the native Windows error.
        result.state.changeError = wxString::Format(_("Could not read file attributes: %s"), wxSysErrorMsg());
    else if (result.attributes & FILE_ATTRIBUTE_DIRECTORY)
        // TRANSLATORS: IDM_FILE_READONLY_FILE rejects a directory target; no parameters.
        result.state.changeError = _("This command changes a file, not a directory.");
    else
        result.state.readOnly = result.state.flag = (result.attributes & FILE_ATTRIBUTE_READONLY) != 0;
#else
    if (stat(path.fn_str(), &result.info) != 0)
        // TRANSLATORS: Linux IDM_FILE_READONLY_FILE metadata error; %s is the native filesystem error.
        result.state.changeError = wxString::Format(_("Could not read file permissions: %s"), wxSysErrorMsg());
    else if (!S_ISREG(result.info.st_mode))
        // TRANSLATORS: IDM_FILE_READONLY_FILE rejects a non-regular-file target; no parameters.
        result.state.changeError = _("This command changes a file, not a directory.");
    else {
        result.state.flag = (result.info.st_mode & S_IWUSR) == 0;
        result.state.readOnly = result.info.st_uid == geteuid() ? result.state.flag : !wxFileName::IsFileWritable(path);
        if (result.info.st_uid != geteuid())
            // TRANSLATORS: Linux IDM_FILE_READONLY_FILE ownership restriction; no parameters.
            result.state.changeError = _("Only the file owner can change the owner's write permission.");
    }
#endif
    return result;
}
} // namespace

ReadOnlyState ReadReadOnlyState(const wxString& path) {
    return QueryReadOnlyMetadata(path).state;
}

wxString ToggleReadOnly(const wxString& path) {
    auto query = QueryReadOnlyMetadata(path);
    if (!query.state.changeError.empty()) return query.state.changeError;
#ifdef __WXMSW__
    if (!SetFileAttributesW(path.wc_str(), query.attributes ^ FILE_ATTRIBUTE_READONLY))
        // TRANSLATORS: IDM_FILE_READONLY_FILE update error; %s is the native Windows error.
        return wxString::Format(_("Could not change file attributes: %s"), wxSysErrorMsg());
#else
    if (chmod(path.fn_str(),
              (query.info.st_mode & (S_ISUID | S_ISGID | S_ISVTX | S_IRWXU | S_IRWXG | S_IRWXO)) ^ S_IWUSR) != 0)
        // TRANSLATORS: Linux IDM_FILE_READONLY_FILE update error; %s is the native filesystem error.
        return wxString::Format(_("Could not change the file owner's write permission: %s"), wxSysErrorMsg());
#endif
    return {};
}

std::optional<WriteTimeUpdate> UpdateWriteTime(const wxString& path) {
    if (path.empty()) return std::nullopt;
    WriteTimeUpdate result;
#ifdef __WXMSW__
    // Opening the update handle can expose a newer access time than the
    // pre-operation path attributes. Preserve that observed value separately.
    const auto originalAccess = ReadAccessTime(path);
    const auto file = CreateFileW(path.wc_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    const bool created = GetLastError() != ERROR_ALREADY_EXISTS;
    const auto before = VersionFromHandle(file);
    FILE_BASIC_INFO times{};
    bool updated = before && GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof(times)) != 0;
    if (updated) {
        if (originalAccess) {
            times.LastAccessTime.LowPart = originalAccess->dwLowDateTime;
            times.LastAccessTime.HighPart = static_cast<LONG>(originalAccess->dwHighDateTime);
        }
        GetSystemTimePreciseAsFileTime(reinterpret_cast<FILETIME*>(&times.LastWriteTime));
        updated = SetFileInformationByHandle(file, FileBasicInfo, &times, sizeof(times)) != 0;
    }
    if (updated) result.after = VersionFromHandle(file);
    CloseHandle(file);
#else
    // Avoid opening special entries and verify the actual descriptor too.
    const auto entry = ReadVersion(path);
    if (!entry) return std::nullopt;
    const bool created = !entry->exists;
    // Exclusive creation distinguishes our empty file from a concurrent
    // replacement, including when the document name is a dangling link.
    const auto target = created ? ResolveSaveDestination(path) : std::optional(path);
    if (!target) return std::nullopt;
    const int flags = O_RDWR | O_NONBLOCK | (created ? O_CREAT | O_EXCL : 0);
    const int file = ::open(target->utf8_str(), flags, S_IRUSR | S_IWUSR);
    if (file < 0) return std::nullopt;
    struct stat info{};
    const auto before = ::fstat(file, &info) == 0 ? VersionFromStat(info) : std::nullopt;
    // Preserve access time; ctime follows the filesystem's metadata-update rules.
    const std::array<timespec, 2> times{{{0, UTIME_OMIT}, {0, UTIME_NOW}}};
    const bool updated = before && ::futimens(file, times.data()) == 0;
    if (updated && ::fstat(file, &info) == 0) result.after = VersionFromStat(info);
    ::close(file);
#endif
    if (!updated) return std::nullopt;
    if (!created) result.before = *before;
    return result;
}

} // namespace DocumentFiles
