#include "settings/ini_update.h"
#include "settings/ini_document.h"
#include "document/document_file.h"
#include "document/encoding/wx_conversion.h"
#include <wx/filename.h>
#ifdef __WXMSW__
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

IniDirectoryUpdate::IniDirectoryUpdate(const wxString& file) {
    // Lock the directory where replacement happens, including when the
    // configured name is a symlink into a different directory.
    const auto target = DocumentFiles::ResolveSaveDestination(file);
    if (!target) return;
    wxFileName name(*target);
    if (!name.MakeAbsolute()) return;
    const auto parent = name.GetPath();
#ifdef __WXMSW__
    const HANDLE directory = CreateFileW(parent.wc_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE) return;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool identified = GetFileInformationByHandle(directory, &info) != 0;
    CloseHandle(directory);
    if (!identified) return;
    const auto id = wxString::Format("Global\\wxnotepad-ini-%08lX-%08lX%08lX", info.dwVolumeSerialNumber,
                                     info.nFileIndexHigh, info.nFileIndexLow);
    const HANDLE mutex = CreateMutexExW(nullptr, id.wc_str(), 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
    if (!mutex) return;
    const auto wait = WaitForSingleObject(mutex, INFINITE);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
        mutex_ = mutex;
    else
        CloseHandle(mutex);
#else
    directory_ = open(parent.fn_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory_ < 0) return;
    while (flock(directory_, LOCK_EX) < 0) {
        if (errno == EINTR) continue;
        close(directory_);
        directory_ = -1;
        break;
    }
#endif
}

IniDirectoryUpdate::operator bool() const {
#ifdef __WXMSW__
    return mutex_ != nullptr;
#else
    return directory_ >= 0;
#endif
}

IniDirectoryUpdate::~IniDirectoryUpdate() {
#ifdef __WXMSW__
    if (mutex_) {
        ReleaseMutex(mutex_);
        CloseHandle(mutex_);
    }
#else
    if (directory_ >= 0) close(directory_);
#endif
}

bool IniDirectoryUpdate::Load(IniDocument& document, const wxString& defaultText) const {
    return *this && document.Load(defaultText);
}

bool IniDirectoryUpdate::Commit(const IniDocument& document) const {
    if (!*this) return false;
    wxString text(wxUniChar(0xFEFF));
    for (const auto& line : document.lines_)
        text += line + "\r\n";
    const auto bytes = EncodingConversion::FromWide(wxMBConvUTF16LE(), text.ToStdWstring());
    return bytes && DocumentFiles::SaveTransaction().Commit(document.Path(), *bytes).empty();
}
