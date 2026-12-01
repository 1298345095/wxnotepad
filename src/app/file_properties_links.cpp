#include "app/editor_frame.h"
#include <wx/filename.h>
#include <wx/translation.h>
#include <wx/utils.h>
#ifdef __WXMSW__
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wx/stdpaths.h>
#include "app/shell_link.h"
#else
#include <gio/gio.h>
#endif

namespace {
bool CurrentFileExists(const wxString& path, wxString& error) {
    error.clear();
    if (!path.empty() && wxFileExists(path)) return true;
    // TRANSLATORS: File Properties/Create Desktop Link require a named, existing disk file.
    error = _("The current file does not exist on disk.");
    return false;
}
} // namespace

bool EditorFrame::ShowFileProperties(wxString& error) {
    if (!CurrentFileExists(document_.Path(), error)) return false;
#ifdef __WXMSW__
    SHELLEXECUTEINFOW request{};
    request.cbSize = sizeof(request);
    request.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_FLAG_NO_UI;
    request.hwnd = static_cast<HWND>(GetHandle());
    request.lpVerb = L"properties";
    request.lpFile = document_.Path().wc_str();
    request.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&request)) return true;
    error = wxSysErrorMsg();
    return false;
#else
    GError* failure = nullptr;
    auto* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &failure);
    GVariant* result = nullptr;
    if (connection) {
        auto* file = g_file_new_for_path(document_.Path().utf8_str());
        auto* uri = g_file_get_uri(file);
        const char* items[] = {uri, nullptr};
        constexpr int FileManagerRequestTimeoutMilliseconds = 5000;
        result = g_dbus_connection_call_sync(
            connection, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1",
            "ShowItemProperties", g_variant_new("(^ass)", items, ""), nullptr, G_DBUS_CALL_FLAGS_NONE,
            FileManagerRequestTimeoutMilliseconds, nullptr, &failure);
        g_free(uri);
        g_object_unref(file);
        g_object_unref(connection);
    }
    if (result) {
        g_variant_unref(result);
        return true;
    }
    // TRANSLATORS: Linux desktop file manager lacks/refuses the FileManager1 Properties interface; no parameters.
    error = _("The desktop file manager could not show file properties.");
    if (failure) {
        error += "\n" + wxString::FromUTF8(failure->message);
        g_error_free(failure);
    }
    return false;
#endif
}

#ifdef __WXMSW__
bool EditorFrame::CreateDesktopLink(wxString& error) {
    if (!CurrentFileExists(document_.Path(), error)) return false;
    PWSTR desktop = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &desktop);
    if (FAILED(result)) {
        error = wxSysErrorMsg(static_cast<unsigned long>(HRESULT_CODE(result)));
        return false;
    }
    wchar_t destination[MAX_PATH]{};
    BOOL mustCopy = FALSE;
    const bool named =
        SHGetNewLinkInfoW(document_.Path().wc_str(), desktop, destination, &mustCopy, SHGNLI_PREFIXNAME) != FALSE;
    CoTaskMemFree(desktop);
    if (!named) {
        error = _("The desktop link could not be created.");
        return false;
    }
    // Windows file names cannot contain quotes or end in a directory separator.
    // Original PathCreateDeskLnk opens a new editor process, independent of the file association.
    const wxString arguments = "-n \"" + document_.Path() + "\"";
    // TRANSLATORS: Description of the original-compatible desktop shortcut; product name stays wxnotepad.
    if (ShellLinks::Save(destination, wxStandardPaths::Get().GetExecutablePath(), arguments, _("Edit with wxnotepad")))
        return true;
    // TRANSLATORS: Saving the native Shell shortcut failed.
    error = _("The desktop link could not be created.");
    return false;
}
#else
bool EditorFrame::CreateDesktopLink(wxString& error) {
    if (!CurrentFileExists(document_.Path(), error)) return false;
    const auto* directory = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
    if (!directory || !g_path_is_absolute(directory) || !g_file_test(directory, G_FILE_TEST_IS_DIR) ||
        g_strcmp0(directory, g_get_home_dir()) == 0) {
        // TRANSLATORS: A disabled, missing or nonexistent XDG user desktop cannot receive a link.
        error = _("The desktop directory is not available.");
        return false;
    }
    auto* desktop = g_file_new_for_path(directory);
    auto* link = g_file_get_child(desktop, wxFileName(document_.Path()).GetFullName().utf8_str());
    GError* failure = nullptr;
    const bool created = g_file_make_symbolic_link(link, document_.Path().utf8_str(), nullptr, &failure) != FALSE;
    g_object_unref(link);
    g_object_unref(desktop);
    if (failure) {
        error = wxString::FromUTF8(failure->message);
        g_error_free(failure);
    }
    return created;
}
#endif
