#include "app/native_launch.h"
#include <wx/log.h>
#include <wx/utils.h>
#include <utility>
#ifdef __WXGTK__
#include <glib.h>
#include <glib-unix.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <gtk/gtk.h>

namespace {
constexpr char StartupClipboardDescriptor[] = "WXNOTEPAD_STARTUP_CLIPBOARD_FD";
constexpr int ChildStartupClipboardDescriptor = STDERR_FILENO + 1;
} // namespace
#endif

bool NativeLaunch::SpawnArguments(const std::vector<wxString>& arguments, const wxString& workingDirectory,
                                  wxString& error, [[maybe_unused]] bool waitForStartupClipboard) {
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
    if (waitForStartupClipboard) {
        int descriptors[2];
        if (!g_unix_open_pipe(descriptors, FD_CLOEXEC, &failure)) {
            error = wxString::FromUTF8(failure->message);
            g_error_free(failure);
            return false;
        }
        auto** environment = g_get_environ();
        environment = g_environ_setenv(environment, StartupClipboardDescriptor,
                                       std::to_string(ChildStartupClipboardDescriptor).c_str(), TRUE);
        const char* const* childArguments = argv.data();
        launched = g_spawn_async_with_pipes_and_fds(
            workingDirectory.empty() ? nullptr : workingDirectory.utf8_str().data(), childArguments, environment,
            G_SPAWN_SEARCH_PATH, nullptr, nullptr, -1, -1, -1, &descriptors[1], &ChildStartupClipboardDescriptor, 1,
            nullptr, nullptr, nullptr, nullptr, &failure);
        g_strfreev(environment);
        close(descriptors[1]);
        if (launched) {
            // Only startup capture is ordered. The previous independent editor
            // stays alive, and all unrelated process launches retain async spawn.
            char ignored;
            while (read(descriptors[0], &ignored, sizeof ignored) < 0 && errno == EINTR) {
            }
        }
        close(descriptors[0]);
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
    std::vector<const wchar_t*> argv;
    for (const auto& argument : arguments)
        argv.push_back(argument.wc_str());
    argv.push_back(nullptr);
    wxExecuteEnv environment;
    environment.cwd = workingDirectory;
    const wxLogNull noGuiLog;
    const bool launched = wxExecute(argv.data(), wxEXEC_ASYNC, nullptr, &environment) > 0;
    if (!launched) error = wxSysErrorMsg();
    return launched;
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
                capture.Complete();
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
    if (descriptor_ >= 0) close(std::exchange(descriptor_, -1));
#endif
}
