#include "document/backup_file.h"
#include "document/file_blocks.h"
#include "editor/platform/native_encoding.h"
#include <wx/datetime.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <string>
#ifdef __WXMSW__
#include <shlobj.h>
#include <windows.h>
#else
#include <cerrno>
#endif

namespace {
wxString BackupPath(const wxString& source, bool automatic) {
    // Keep compound extensions without including any parent directory in the suffix.
    const auto leaf = wxFileName(source).GetFullName();
    const auto dot = leaf.find('.');
    const auto extension = dot == wxString::npos ? wxString(".bak") : leaf.Mid(dot);
    const auto time = wxDateTime::UNow();
    auto backup = source + time.Format(" %Y%m%d %H%M%S");
    if (automatic)
        return backup + wxString::Format(" %03u%lu", static_cast<unsigned>(time.GetMillisecond()), wxGetProcessId()) +
               extension;
    if (const auto space = extension.rfind(' '); space != wxString::npos)
        backup += wxString::Format(" %03u%lu", static_cast<unsigned>(time.GetMillisecond()), wxGetProcessId()) +
                  extension.Left(space);
    return backup + extension;
}

wxString DefaultBackupDirectory() {
    wxFileName directory;
#ifdef __WXMSW__
    PWSTR local = nullptr;
    if (SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &local) != S_OK)
        return wxFileName(wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath(), "AutoSave").GetFullPath();
    directory = wxFileName::DirName(local);
    CoTaskMemFree(local);
#else
    wxString root;
    if (wxGetEnv("XDG_DATA_HOME", &root) && wxFileName(root).IsAbsolute()) {
        directory = wxFileName::DirName(root);
    } else {
        directory = wxFileName::DirName(wxGetHomeDir());
        directory.AppendDir(".local");
        directory.AppendDir("share");
    }
#endif
    directory.AppendDir("wxnotepad");
    directory.AppendDir("AutoSave");
    return directory.GetPath();
}

std::string_view BackupMetadataEnding(Scintilla::EndOfLine mode) {
    using enum Scintilla::EndOfLine;
    if (mode == Lf) return "\n";
    if (mode == Cr) return "\r";
    return "\r\n";
}

enum class OpenFailure { None, NameTooLong, Other };
struct BackupCreation {
    std::optional<DocumentBackups::CreatedBackup> backup;
    OpenFailure failure = OpenFailure::None;
};

BackupCreation CreateBackup(const wxString& path, std::string_view bytes, std::string_view header = {}) {
#ifdef __WXMSW__
    const auto file = CreateFileW(path.wc_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        constexpr size_t MaximumComponentUnits = 255;
        const bool tooLong =
            error == ERROR_FILENAME_EXCED_RANGE || wxFileName(path).GetFullName().size() > MaximumComponentUnits;
        return {std::nullopt, tooLong ? OpenFailure::NameTooLong : OpenFailure::Other};
    }
#else
    wxFile file;
    if (!file.Create(path, false, wxS_IRUSR | wxS_IWUSR))
        return {std::nullopt, file.GetLastError() == ENAMETOOLONG ? OpenFailure::NameTooLong : OpenFailure::Other};
#endif
    const auto write = [&](std::string_view part) {
        return DocumentFiles::TransferFileBlocks(part.size(), [&](size_t offset, size_t count) {
#ifdef __WXMSW__
            DWORD transferred = 0;
            return WriteFile(file, part.data() + offset, static_cast<DWORD>(count), &transferred, nullptr) &&
                   transferred == count;
#else
            return file.Write(part.data() + offset, count) == count;
#endif
        });
    };
    const bool written = write(header) && write(bytes);
#ifdef __WXMSW__
    // CREATE_NEW denies delete sharing until close. Capture the identity
    // while the name is reserved, then read the final last-write timestamp.
    const auto writtenVersion = DocumentFiles::ReadEntryVersion(path);
    const bool complete = CloseHandle(file) && written;
#else
    const auto writtenVersion = DocumentFiles::ReadVersion(file);
    const bool complete = file.Close() && written;
#endif
    // Only a failure to create the file permits the caller to try a fallback.
    const auto current = DocumentFiles::ReadEntryVersion(path);
    if (!writtenVersion || !writtenVersion->exists || !current || !current->exists ||
        current->device != writtenVersion->device || current->file != writtenVersion->file ||
        current->size != writtenVersion->size)
        return {};
#ifndef __WXMSW__
    if (current->lastWrite != writtenVersion->lastWrite) return {};
#endif
    if (!complete) {
        wxRemoveFile(path);
        return {};
    }
    if (current->size != header.size() + bytes.size()) return {};
    return {DocumentBackups::CreatedBackup{path, *current}};
}

} // namespace

namespace DocumentBackups {
wxString EnsureDirectory() {
    const auto directory = DefaultBackupDirectory();
    // Backup names can reveal document names even when the files are private.
    constexpr int permissions = wxS_IRUSR | wxS_IWUSR | wxS_IXUSR;
    if (!wxDirExists(directory) && !wxFileName::Mkdir(directory, permissions, wxPATH_MKDIR_FULL) &&
        !wxDirExists(directory))
        return {};
    return directory;
}

std::optional<CreatedBackup> Write(const wxString& source, std::string_view bytes, bool automatic,
                                   unsigned bufferCodePage, Scintilla::EndOfLine lineEnding) {
    const wxLogNull quiet;
    const bool untitled = source.empty();
    const auto sibling = BackupPath(untitled ? wxString("Untitled") : source, automatic);
    if (!untitled) {
        const auto result = CreateBackup(sibling, bytes);
        if (result.failure == OpenFailure::None) return result.backup;
    }

    const auto directory = EnsureDirectory();
    if (directory.empty()) return {};
    const auto backup = wxFileName(directory, wxFileName(sibling).GetFullName()).GetFullPath();
    if (untitled) return CreateBackup(backup, bytes).backup;
    auto header = NativeBytesFromRanges(("AutoSave for " + source).utf8_string(), 0, {}, bufferCodePage);
    header += BackupMetadataEnding(lineEnding);
    const auto result = CreateBackup(backup, bytes, header);
    if (result.failure != OpenFailure::NameTooLong) return result.backup;

    // Repeating the extension can overflow a single filename even in the
    // fallback folder. Keep a recognizable prefix and the full path in metadata.
    constexpr size_t PrefixCharacters = 32;
    wxString prefix;
    size_t characters = 0;
    for (const wxUniChar character : wxFileName(source).GetFullName()) {
        if (characters == PrefixCharacters) break;
        prefix += character;
        // Windows iterates UTF-16 units. Count a surrogate pair only
        // after its second unit so the filename remains valid Unicode.
        const bool highSurrogate = character.GetValue() >= 0xd800 && character.GetValue() <= 0xdbff;
        if (!highSurrogate) ++characters;
    }
    const auto compact = wxFileName(directory, prefix + " " + BackupPath("Recovery", true)).GetFullPath();
    return CreateBackup(compact, bytes, header).backup;
}

} // namespace DocumentBackups
