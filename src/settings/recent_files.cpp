#include "settings/recent_files.h"
#include "document/document_file.h"
#include "settings/environment_expansion.h"
#include <wx/config.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <algorithm>
#include <limits>
#include <string>
#ifdef __WXMSW__
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#endif

namespace {
wxString ApplicationDirectory() {
    return wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
}
wxString DocumentsDirectory() {
#ifdef __WXMSW__
    PWSTR directory = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, &directory))) return {};
    const wxString result(directory);
    CoTaskMemFree(directory);
    return result;
#else
    return wxStandardPaths::Get().GetDocumentsDir();
#endif
}
#ifndef __WXMSW__
// wxFileName::FileNameToURL collapses ".." even when a missing directory
// prevents resolving the path. Escape the absolute spelling without changing it.
wxString LiteralFileURL(const wxString& absolute) {
    constexpr char hex[] = "0123456789abcdef";
    std::string url = "file://";
    for (const unsigned char byte : absolute.utf8_string()) {
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') ||
            byte == '/' || byte == '-' || byte == '_' || byte == '.' || byte == '~') {
            url += byte;
        } else {
            url += '%';
            url += hex[byte >> 4];
            url += hex[byte & 15];
        }
    }
    return wxString::FromUTF8(url);
}
#endif
} // namespace

int RecentFiles::ClampCapacity(long long capacity) {
    // SaveRecentFiles packs the remember flag into bit zero of a signed INI integer.
    constexpr int MaximumCapacity = std::numeric_limits<int>::max() >> 1;
    return static_cast<int>(std::clamp<long long>(capacity, MinimumCapacity, MaximumCapacity));
}

int RecentFiles::Compare(const wxString& left, const wxString& right) {
#ifdef __WXMSW__
    return CompareStringOrdinal(left.wc_str(), -1, right.wc_str(), -1, TRUE) - CSTR_EQUAL;
#else
    return left.Cmp(right);
#endif
}

std::optional<size_t> RecentFiles::Add(std::vector<wxString>& history, const wxString& path, int capacity) {
    if (path.empty()) return std::nullopt;
    const auto existing =
        std::find_if(history.begin(), history.end(), [&](const auto& item) { return Equal(item, path); });
    const auto index = static_cast<size_t>(existing - history.begin());
    // MRUList::Add retains an existing entry's spelling when moving it to front.
    if (existing != history.end())
        std::rotate(history.begin(), existing, existing + 1);
    else
        history.insert(history.begin(), path);
    if (history.size() > static_cast<size_t>(capacity)) history.resize(capacity);
    return index;
}

void RecentFiles::ClearKeepingCurrent(std::vector<wxString>& history, const wxString& currentPath) {
    if (currentPath.empty())
        history.clear();
    else
        history.assign(1, currentPath);
}

std::optional<wxString> RecentFiles::RemoveAt(std::vector<wxString>& history, size_t index) {
    if (index >= history.size()) return std::nullopt;
    const wxString removed = history[index];
    // The INI removal matches by path. A duplicate left in memory would
    // otherwise be merged back as a new file on exit.
    std::erase_if(history, [&](const auto& item) { return Equal(item, removed); });
    return removed;
}

wxString RecentFiles::ExpandPath(wxString path, PathKind kind) {
    // Literal file URLs bypass portable tokens and environment expansion.
#ifdef __WXMSW__
    if (kind == PathKind::Directory && path.StartsWith("file://") && !path.Contains("%00"))
        return wxFileName::URLToFileName(path).GetFullPath();
#else
    if (path.StartsWith("file:///") && !path.Contains("%00")) return wxFileName::URLToFileName(path).GetFullPath();
#endif
    constexpr auto documentsToken = "%CSIDL:MYDOCUMENTS%";
    const int flags = wxPATH_NORM_ABSOLUTE | wxPATH_NORM_TILDE;
    const bool inDocuments = path.StartsWith(documentsToken);
    if (inDocuments) {
        path = path.Mid(wxString(documentsToken).length());
        if (path.StartsWith("\\") || path.StartsWith("/")) path = path.Mid(1);
    }
    if (kind == PathKind::Directory) {
        path = ExpandDirectoryEnvironment(path);
    } else if (!inDocuments && (path.StartsWith("%") || path.StartsWith("$"))) {
        // Portable file history substitutes only a leading directory. The
        // remaining path is literal even if the remembered file is missing.
        const auto separator = path.find_first_of(wxFileName::GetPathSeparators());
        if (separator != wxString::npos) path = wxExpandEnvVars(path.Left(separator)) + path.Mid(separator);
    }
    // The system Documents path is already literal, even if it contains
    // environment variable syntax. Only expand the configured suffix.
    if (inDocuments) path = wxFileName::DirName(DocumentsDirectory()).GetPathWithSep() + path;
    wxFileName filename(path);
#ifdef __WXMSW__
    filename.Normalize(flags | wxPATH_NORM_DOTS, ApplicationDirectory());
    return filename.GetFullPath();
#else
    filename.Normalize(flags, ApplicationDirectory());
    return DocumentFiles::AbsoluteDocumentPath(filename.GetFullPath());
#endif
}

wxString RecentFiles::PortablePath(const wxString& path, bool relative, bool portableDocuments, PathKind kind) {
#ifdef __WXMSW__
    // A chosen directory can contain literal %NAME% or $NAME components.
    // Escape them before generating any environment tokens of our own.
    if (kind == PathKind::Directory && path.find_first_of("$%") != wxString::npos)
        return wxFileName::FileNameToURL(wxFileName(path));
#else
    // Resolve linked parents first: their target spelling can itself contain
    // line breaks or environment references that need escaping in the INI.
    const auto resolved = DocumentFiles::AbsoluteDocumentPath(path);
    if (resolved.empty()) return path;
    if (path.find_first_of("\r\n") != wxString::npos || resolved.find_first_of("\r\n") != wxString::npos ||
        (kind == PathKind::Directory &&
         (resolved.find_first_of(R"($%")") != wxString::npos || resolved.Strip(wxString::both) != resolved)))
        return LiteralFileURL(resolved);
#endif
    if (!relative) return path;
    const wxString application = ApplicationDirectory();
    const wxString documents = DocumentsDirectory();
#ifdef __WXMSW__
    // Reuse PathRelativeToApp's Documents, Windows-directory and environment rules.
    wchar_t converted[MAX_PATH]{};
    wxString result = path;
    const DWORD attributes = kind == PathKind::Directory ? FILE_ATTRIBUTE_DIRECTORY : 0;
    bool substituted = false;
    if (portableDocuments && !documents.empty() && !PathIsPrefixW(documents.wc_str(), application.wc_str()) &&
        PathIsPrefixW(documents.wc_str(), path.wc_str()) &&
        PathRelativePathToW(converted, documents.wc_str(), FILE_ATTRIBUTE_DIRECTORY, path.wc_str(), attributes)) {
        wchar_t combined[MAX_PATH]{};
        if (PathCombineW(combined, L"%CSIDL:MYDOCUMENTS%", converted)) {
            result = combined;
            substituted = true;
        }
    }
    wchar_t windows[MAX_PATH]{};
    if (!substituted && GetWindowsDirectoryW(windows, MAX_PATH) &&
        !PathCommonPrefixW(application.wc_str(), windows, nullptr) &&
        PathRelativePathToW(converted, application.wc_str(), FILE_ATTRIBUTE_DIRECTORY, path.wc_str(), attributes))
        result = converted;
    if (PathUnExpandEnvStringsW(result.wc_str(), converted, MAX_PATH)) result = converted;
    return result;
#else
    // MakeRelativeTo collapses parent components lexically. Keep an
    // unresolved name literal if its parent directory does not yet exist.
    if (resolved.Contains("/../") || resolved.EndsWith("/..")) return path;
    wxFileName filename(resolved);
    const wxString prefix = documents + wxFileName::GetPathSeparator();
    if (portableDocuments && !documents.empty() && application != documents && !application.StartsWith(prefix)) {
        if (kind == PathKind::Directory && resolved == documents) return "%CSIDL:MYDOCUMENTS%";
        if (resolved.StartsWith(prefix)) return "%CSIDL:MYDOCUMENTS%/" + resolved.Mid(prefix.length());
    }
    if (filename.MakeRelativeTo(application)) {
        const wxString relativePath = filename.GetFullPath();
        if (relativePath.StartsWith("$") || relativePath.StartsWith("%") || relativePath.StartsWith("~") ||
            (kind == PathKind::Directory && relativePath.Strip(wxString::both) != relativePath))
            return "./" + relativePath;
        return relativePath;
    }
    return path;
#endif
}
