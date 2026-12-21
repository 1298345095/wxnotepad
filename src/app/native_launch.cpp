#include "app/native_launch.h"
#include <wx/log.h>
#include <wx/utils.h>
#include <utility>
#ifdef __WXGTK__
#include <glib.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <gtk/gtk.h>
#include <sys/mman.h>

namespace {
constexpr char StartupClipboardDescriptor[] = "WXNOTEPAD_STARTUP_CLIPBOARD_FD";
constexpr int ChildStartupClipboardDescriptor = STDERR_FILENO + 1;
} // namespace
#endif

#ifdef __WXMSW__
wxString NativeLaunch::QuoteWindowsArgument(const wxString& value) {
    // Windows argv quoting: double backslashes before a quote or closing quote.
    wxString result = "\"";
    size_t backslashes = 0;
    for (const auto character : value) {
        if (character == '\\') {
            ++backslashes;
            continue;
        }
        result += wxString('\\', backslashes * (character == '"' ? 2 : 1));
        backslashes = 0;
        if (character == '"') result += '\\';
        result += character;
    }
    result += wxString('\\', backslashes * 2);
    return result + '"';
}
#endif

bool NativeLaunch::SpawnArguments(const std::vector<wxString>& arguments, const wxString& workingDirectory,
                                  wxString& error, [[maybe_unused]] int startupClipboardDescriptor) {
    if (arguments.empty()) return false;
#ifdef __WXGTK__
    std::vector<std::string> utf8;
    for (const auto& argument : arguments)
        utf8.push_back(argument.utf8_string());
    std::vector<char*> argv;
    for (auto& argument : utf8)
        argv.push_back(argument.data());
    argv.push_back(nullptr);
    GError* failure = nullptr;
    // Unlike wxExecute's async Unix fork result, GLib reports exec failures.
    bool launched = false;
    if (startupClipboardDescriptor >= 0) {
        auto** environment = g_get_environ();
        environment = g_environ_setenv(environment, StartupClipboardDescriptor,
                                       std::to_string(ChildStartupClipboardDescriptor).c_str(), TRUE);
        const char* const* childArguments = argv.data();
        launched = g_spawn_async_with_pipes_and_fds(
            workingDirectory.empty() ? nullptr : workingDirectory.utf8_str().data(), childArguments, environment,
            G_SPAWN_SEARCH_PATH, nullptr, nullptr, -1, -1, -1, &startupClipboardDescriptor,
            &ChildStartupClipboardDescriptor, 1, nullptr, nullptr, nullptr, nullptr, &failure);
        g_strfreev(environment);
    } else {
        launched = g_spawn_async(workingDirectory.empty() ? nullptr : workingDirectory.utf8_str().data(), argv.data(),
                                 nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, &failure);
    }
    if (failure) {
        error = wxString::FromUTF8(failure->message);
        g_error_free(failure);
    }
    return launched;
#else
    // wxMSW's argv overload loses backslashes before embedded and closing quotes.
    wxString command;
    for (const auto& argument : arguments) {
        if (!command.empty()) command += ' ';
        command += QuoteWindowsArgument(argument);
    }
    wxExecuteEnv environment;
    environment.cwd = workingDirectory;
    const wxLogNull noGuiLog;
    const bool launched = wxExecute(command, wxEXEC_ASYNC, nullptr, &environment) > 0;
    if (!launched) error = wxSysErrorMsg();
    return launched;
#endif
}

bool NativeLaunch::StartupClipboardCapture::CreateGroup() {
#ifdef __WXGTK__
    descriptor_ = memfd_create("wxnotepad-startup-clipboard", MFD_CLOEXEC);
    if (descriptor_ < 0) {
        error_ = wxSysErrorMsg();
        return false;
    }
    Register();
#endif
    return true;
}

bool NativeLaunch::StartupClipboardCapture::Acquire() {
#ifdef __WXGTK__
    if (descriptor_ >= 0 && !locked_) {
        struct flock lock{};
        lock.l_type = F_WRLCK;
        lock.l_whence = SEEK_SET;
        while (fcntl(descriptor_, F_SETLKW, &lock) < 0) {
            if (errno == EINTR) continue;
            error_ = wxSysErrorMsg();
            return false;
        }
        locked_ = true;
    }
#endif
    return error_.empty();
}

void NativeLaunch::StartupClipboardCapture::Release() {
#ifdef __WXGTK__
    if (locked_) {
        struct flock lock{};
        lock.l_type = F_UNLCK;
        lock.l_whence = SEEK_SET;
        fcntl(descriptor_, F_SETLK, &lock);
        locked_ = false;
    }
#endif
}

NativeLaunch::StartupClipboardCapture::StartupClipboardCapture() {
#ifdef __WXGTK__
    if (const auto* descriptor = g_getenv(StartupClipboardDescriptor)) {
        descriptor_ = std::atoi(descriptor);
        g_unsetenv(StartupClipboardDescriptor);
        if (descriptor_ > STDERR_FILENO) {
            fcntl(descriptor_, F_SETFD, FD_CLOEXEC);
            Register();
        } else
            descriptor_ = -1;
    }
#endif
}

int NativeLaunch::StartupClipboardCapture::Enter([[maybe_unused]] wxDialog* dialog) {
#ifdef __WXGTK__
    if (descriptor_ >= 0 && !modalActivationHook_) {
        if (!Acquire()) return wxID_CANCEL;
        // A native chooser can use a different GtkWindow from wxDialog's
        // handle. Observe its real modal activation without replacing it.
        modalActivationHook_ = g_signal_add_emission_hook(
            g_signal_lookup("focus-in-event", GTK_TYPE_WIDGET), 0,
            +[](GSignalInvocationHint*, guint, const GValue* parameters, gpointer context) -> gboolean {
                auto* window = g_value_get_object(parameters);
                if (!GTK_IS_WINDOW(window) || !gtk_window_get_modal(GTK_WINDOW(window))) return TRUE;
                auto& capture = *static_cast<StartupClipboardCapture*>(context);
                capture.modalActivationHook_ = 0;
                capture.deferredForDialog_ = true;
                capture.Release();
                return FALSE;
            },
            this, nullptr);
    }
#endif
    return wxID_NONE;
}

NativeLaunch::StartupClipboardCapture::~StartupClipboardCapture() {
    Complete();
}

void NativeLaunch::StartupClipboardCapture::Complete() {
#ifdef __WXGTK__
    if (modalActivationHook_)
        g_signal_remove_emission_hook(g_signal_lookup("focus-in-event", GTK_TYPE_WIDGET),
                                      std::exchange(modalActivationHook_, 0));
    Release();
    if (descriptor_ >= 0) close(std::exchange(descriptor_, -1));
#endif
}
