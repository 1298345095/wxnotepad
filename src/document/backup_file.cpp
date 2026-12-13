#include "document/backup_file.h"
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
    directory.AppendDir("Notepad4");
    directory.AppendDir("AutoSave");
    return directory.GetPath();
}

std::string_view BackupMetadataEnding(Scintilla::EndOfLine mode) {
    using enum Scintilla::EndOfLine;
    if (mode == Lf) return "\n";
    if (mode == Cr) return "\r";
    return "\r\n";
}

struct BackupCreation {
    std::optional<DocumentBackups::CreatedBackup> backup;
    bool openFailed = false;
};

BackupCreation CreateBackup(const wxString& path, std::string_view bytes) {
#ifdef __WXMSW__
    const auto file = CreateFileW(path.wc_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {std::nullopt, true};
    DWORD written = 0;
    const bool complete = bytes.size() <= MAXDWORD &&
                          WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                          written == bytes.size();
    // CREATE_NEW denies delete sharing until close. Capture the identity
    // while the name is reserved, then read the final last-write timestamp.
    const auto writtenVersion = DocumentFiles::ReadEntryVersion(path);
    CloseHandle(file);
#else
    wxFile file;
    if (!file.Create(path, false)) return {std::nullopt, true};
    const bool written = file.Write(bytes.data(), bytes.size()) == bytes.size();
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
    if (current->size != bytes.size()) return {};
    return {DocumentBackups::CreatedBackup{path, *current}};
}

} // namespace

namespace DocumentBackups {
wxString Directory() {
    return DefaultBackupDirectory();
}

std::optional<CreatedBackup> Write(const wxString& source, std::string_view bytes, bool automatic,
                                   unsigned bufferCodePage, Scintilla::EndOfLine lineEnding) {
    const wxLogNull quiet;
    const bool untitled = source.empty();
    const auto sibling = BackupPath(untitled ? wxString("Untitled") : source, automatic);
    if (!untitled) {
        const auto result = CreateBackup(sibling, bytes);
        if (!result.openFailed) return result.backup;
    }

    const auto directory = Directory();
    wxFileName::Mkdir(directory, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    const auto backup = wxFileName(directory, wxFileName(sibling).GetFullName()).GetFullPath();
    if (untitled) return CreateBackup(backup, bytes).backup;
    auto output = NativeBytesFromRanges(("AutoSave for " + source).utf8_string(), 0, {}, bufferCodePage);
    output += BackupMetadataEnding(lineEnding);
    output += bytes;
    return CreateBackup(backup, output).backup;
}

} // namespace DocumentBackups
