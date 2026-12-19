#include "app/file_favorites.h"
#include "document/document_file.h"
#include "settings/environment_expansion.h"
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/translation.h>
#include <cerrno>
#include <filesystem>
#ifdef __WXMSW__
#include "app/shell_link.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#else
#include <unistd.h>
#endif

wxString FileFavorites::Directory(const wxString& configured) {
    if (!configured.empty()) return configured;
#ifdef __WXMSW__
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, &path))) {
        const wxString directory(path);
        CoTaskMemFree(path);
        return directory;
    }
#endif
    return wxStandardPaths::Get().GetDocumentsDir();
}

wxString FileFavorites::DefaultName(const wxString& target) {
#ifdef __WXMSW__
    SHFILEINFOW info{};
    if (SHGetFileInfoW(target.wc_str(), 0, &info, sizeof(info), SHGFI_DISPLAYNAME)) return info.szDisplayName;
#endif
    return wxFileName(target).GetFullName();
}

#ifdef __WXMSW__
namespace {
bool IsShortcut(const wxString& entry) {
    return wxFileName(entry).GetExt().CmpNoCase("lnk") == 0 && !wxDirExists(entry);
}
} // namespace
#endif

wxString FileFavorites::DisplayName(const wxString& entry) {
    auto name = wxFileName(entry).GetFullName();
#ifdef __WXMSW__
    if (IsShortcut(entry)) name.RemoveLast(4);
#endif
    return name;
}

wxString FileFavorites::Add(const wxString& directory, const wxString& name, const wxString& target) {
    if (name.empty() || name == "." || name == ".." || name.Contains('/') || name.Contains('\0'))
        return _("Enter a valid name for the favorite.");
#ifdef __WXMSW__
    if (name.find_first_of("<>:\"|?*\\") != wxString::npos || name.EndsWith(".") || name.EndsWith(" "))
        return _("Enter a valid name for the favorite.");
    const auto destination = wxFileName(directory, name + ".lnk").GetFullPath();
    // Reserve the destination atomically: IPersistFile::Save normally overwrites.
    const HANDLE reserved =
        CreateFileW(destination.wc_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reserved == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_EXISTS || GetLastError() == ERROR_ALREADY_EXISTS)
            return _("A favorite with this name already exists.");
        return _("Could not create the favorite. Check the name and directory permissions.");
    }
    CloseHandle(reserved);
    if (ShellLinks::Save(destination, target)) return {};
    DeleteFileW(destination.wc_str());
#else
    const auto destination = wxFileName(directory, name).GetFullPath();
    // A deleted document can still be open. Do not occupy its save location
    // with a symlink back to itself, even through an existing directory alias.
    if (!wxFileExists(target)) {
        const auto entry = DocumentFiles::ReadEntryVersion(destination);
        if (entry && !entry->exists) {
            const auto location = DocumentFiles::ResolveSaveDestination(target);
            if (location && location == DocumentFiles::ResolveSaveDestination(destination))
                return _("Enter a valid name for the favorite.");
        }
    }
    if (symlink(target.utf8_str(), destination.utf8_str()) == 0) return {};
    if (errno == EEXIST) return _("A favorite with this name already exists.");
#endif
    return _("Could not create the favorite. Check the name and directory permissions.");
}

std::optional<wxString> FileFavorites::Resolve(const wxString& entry) {
#ifdef __WXMSW__
    if (IsShortcut(entry)) {
        const auto target = ShellLinks::ReadTarget(entry, 0);
        if (!target) return {};
        const auto resolve = [&](const wxString& path) {
            wxFileName targetPath(path);
            targetPath.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE, wxFileName(entry).GetPath());
            return targetPath.GetFullPath();
        };
        const auto literal = resolve(*target);
        // A new environment variable must not redirect an existing favorite.
        if (!target->Contains('%') || wxFileExists(literal) || wxDirExists(literal)) return literal;
        return resolve(ExpandWindowsEnvironment(*target));
    }
    return entry;
#else
    // Linux favorites are symbolic links, including relative links and chains.
    std::error_code error;
    auto path = std::filesystem::path(entry.utf8_str().data());
    constexpr size_t MaximumSymbolicLinks = 40;
    for (size_t depth = 0; depth <= MaximumSymbolicLinks; ++depth) {
        const auto status = std::filesystem::symlink_status(path, error);
        if (std::filesystem::is_symlink(status)) {
            if (depth == MaximumSymbolicLinks) return {};
            const auto target = std::filesystem::read_symlink(path, error);
            if (error) return {};
            // Keep '..' until filesystem-aware resolution follows preceding
            // directory symlinks, including when the final target is missing.
            path = target.is_absolute() ? target : path.parent_path() / target;
        } else {
            if (error && error != std::errc::no_such_file_or_directory) return {};
            // Only a missing final name can be created. Erasing a missing
            // directory before ".." could open an unrelated document.
            const bool missing = status.type() == std::filesystem::file_type::not_found;
            if (!missing && !std::filesystem::is_regular_file(status) && !std::filesystem::is_directory(status))
                return {};
            auto resolved = std::filesystem::canonical(missing ? path.parent_path() : path, error);
            if (error) return {};
            if (missing) resolved /= path.filename();
            // A native symlink's label may end in .lnk. Check the actual
            // target so an imported Windows shortcut never opens as text.
            const auto target = wxString::FromUTF8(resolved.native());
            // An undecodable link must not offer to create an empty filename.
            if (target.empty()) return {};
            if (!std::filesystem::is_directory(status) && wxFileName(target).GetExt().CmpNoCase("lnk") == 0) return {};
            return target;
        }
    }
#endif
    return {};
}
