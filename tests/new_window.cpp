#include "diagnostics/print.h"
#include "app/editor_frame.h"
#include <print>
#include "app/new_window.h"
#include "editor/editor_control.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "settings/settings_store.h"
#include <wx/wx.h>
#include <wx/menu.h>
#include <wx/accel.h>
#include <wx/filename.h>
#include <wx/process.h>
#include <wx/stdpaths.h>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#ifdef __WXMSW__
#include <windows.h>
#elif defined(__WXGTK__)
#include <gdk/gdkx.h>
#endif

namespace {
using Scintilla::Message;
constexpr int NewWindowArgumentCount = 8;
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::filesystem::path Directory() {
    wxString path;
    Require(wxGetEnv("WXNOTEPAD_NEW_WINDOW_TEST", &path), "test directory must be configured");
#ifdef __WXMSW__
    return std::filesystem::path(path.ToStdWstring());
#else
    return std::filesystem::path(path.ToStdString(wxConvUTF8));
#endif
}
wxString Name(const std::filesystem::path& path) {
    return TestFiles::Filename(path);
}
template <class Ready> void Wait(Ready ready, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!ready() && std::chrono::steady_clock::now() < deadline) {
        if (std::filesystem::exists(Directory() / "failure.txt"))
            throw std::runtime_error(TestFiles::Bytes(Directory() / "failure.txt"));
        wxYield();
        wxMilliSleep(10);
    }
    Require(ready(), message);
}
wxString Scenario() {
    wxString value;
    wxGetEnv("WXNOTEPAD_NEW_WINDOW_CASE", &value);
    return value;
}
class NormalSizeTransition final {
public:
    explicit NormalSizeTransition(EditorFrame& frame) : frame_(frame), ready_(frame.GetSize() == wxSize(640, 480)) {
        frame_.Bind(wxEVT_SIZE, &NormalSizeTransition::OnSize, this);
    }
    NormalSizeTransition(const NormalSizeTransition&) = delete;
    NormalSizeTransition& operator=(const NormalSizeTransition&) = delete;
    NormalSizeTransition(NormalSizeTransition&&) = delete;
    NormalSizeTransition& operator=(NormalSizeTransition&&) = delete;
    ~NormalSizeTransition() { frame_.Unbind(wxEVT_SIZE, &NormalSizeTransition::OnSize, this); }
    bool Ready() const { return ready_; }

private:
    void OnSize(wxSizeEvent& event) {
        if (!frame_.IsMaximized() && event.GetSize() == wxSize(640, 480)) ready_ = true;
        event.Skip();
    }
    EditorFrame& frame_;
    bool ready_;
};
void Child(EditorFrame* frame) {
    const auto scenario = Scenario();
    const bool maximized = scenario == "maximized" || scenario == "maximized-fullscreen";
    Wait([frame, maximized] { return frame->IsMaximized() == maximized; }, "child must inherit maximized state");
    Require(frame->DocumentPath().empty(), "child must have no document identity");
    Require(frame->GetTitle() == "Untitled - wxnotepad", "child must be Untitled");
    Require(TestEditor::Text(frame).empty() && !frame->Editor()->Send(Message::GetModify), "child must start blank");
    Require(frame->DocumentEncoding() == FileEncoding::Utf8, "child must use startup encoding");
    Require(frame->Editor()->Send(Message::GetWrapMode) == 0, "child must load persisted settings");
    Require(wxGetCwd() == Name(Directory() / u8"startup working 中文"),
            "child must use the original startup working directory");
#ifdef __WXMSW__
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    Require(GetWindowPlacement(static_cast<HWND>(frame->GetHandle()), &placement), "child placement must be available");
    const auto& normal = placement.rcNormalPosition;
    Require(normal.right - normal.left == 640 && normal.bottom - normal.top == 480,
            "child must inherit normal window size");
    if (scenario == "edge") {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        Require(GetMonitorInfo(MonitorFromRect(&normal, MONITOR_DEFAULTTONEAREST), &monitor),
                "child monitor must be available");
        Require(normal.left == monitor.rcMonitor.left && normal.top == monitor.rcMonitor.top,
                "a child crossing the work-area edge must wrap to the monitor origin");
    } else
        Require(normal.left == 110 && normal.top == 110, "child must use the original +10/+10 offset");
    if (maximized) {
        frame->Maximize(false);
        Wait([frame] { return !frame->IsMaximized() && frame->GetSize() == wxSize(640, 480); },
             "child must restore normal geometry independently");
    }
#else
    if (!maximized)
        Wait([frame] { return frame->GetSize() == wxSize(640, 480); }, "child must inherit normal window size");
#endif
    TestEditor::Append(frame, "independent child");
    Require(frame->SaveAs(Name(Directory() / (scenario.ToStdString() + "-child.txt"))).status == SaveStatus::Saved,
            "child must save independently");
    std::ofstream(Directory() / (scenario.ToStdString() + "-ready")) << wxGetProcessId() << '\n';
    frame->Close();
}
#ifdef __WXGTK__
bool SkipUnsupportedMaximize(EditorFrame* frame, const wxString& scenario) {
    if (scenario != "maximized") return false;
    if (!GDK_IS_X11_DISPLAY(gdk_display_get_default())) return false;
    auto* screen = gtk_widget_get_screen(GTK_WIDGET(frame->GetHandle()));
    bool supported =
        gdk_x11_screen_supports_net_wm_hint(screen, gdk_atom_intern_static_string("_NET_WM_STATE_MAXIMIZED_VERT"));
    if (supported)
        supported =
            gdk_x11_screen_supports_net_wm_hint(screen, gdk_atom_intern_static_string("_NET_WM_STATE_MAXIMIZED_HORZ"));
    if (supported) return false;
    std::ofstream(Directory() / "skip.txt")
        << "X11 window manager does not advertise maximized vertical/horizontal states; "
           "the normal menu and Alt+N scenarios are covered by original_new_window.\n";
    frame->Destroy();
    return true;
}
#endif

void LaunchChild(EditorFrame* frame, const wxString& scenario, int item, bool accelerator) {
    wxSetEnv("WXNOTEPAD_NEW_WINDOW_CASE", scenario);
    wxYield();
    if (accelerator)
        NativeKeys::Shortcut(frame, 'N', false, true);
    else
        NativeSearch::Command(frame, item);
    const auto marker = Directory() / (scenario.ToStdString() + "-ready");
    long childPid = 0;
    Wait(
        [&marker, &childPid] {
            long candidate = 0;
            char newline = 0;
            std::ifstream ready(marker);
            if (!(ready >> candidate) || !ready.get(newline) || newline != '\n' || candidate <= 0) return false;
            childPid = candidate;
            return true;
        },
        "a real blank child must finish its independent save");
    Require(childPid != wxGetProcessId(), "child must be a separate process");
    Wait([&childPid] { return !wxProcess::Exists(static_cast<int>(childPid)); },
         "child must close while parent remains running");
}

void LaunchAfterFullScreen(EditorFrame* frame, int item) {
#ifdef __WXGTK__
    if (auto* screen = gtk_widget_get_screen(GTK_WIDGET(frame->GetHandle()));
        GDK_IS_X11_DISPLAY(gdk_screen_get_display(screen)) &&
        !gdk_x11_screen_supports_net_wm_hint(screen, gdk_atom_intern_static_string("_NET_WM_STATE_FULLSCREEN"))) {
        std::ofstream(Directory() / "fullscreen-skip.txt") << "X11 window manager does not advertise fullscreen; "
                                                              "the original maximized New Window scenario passed.\n";
        return;
    }
#endif
    const auto nativeFullScreen = [frame] {
#ifdef __WXMSW__
        // The native fullscreen adapter removes the frame's resize border.
        return !(GetWindowLongW(static_cast<HWND>(frame->GetHandle()), GWL_STYLE) & WS_THICKFRAME);
#elif defined(__WXGTK__)
        auto* window = gtk_widget_get_window(GTK_WIDGET(frame->GetHandle()));
        return (gdk_window_get_state(window) & GDK_WINDOW_STATE_FULLSCREEN) != 0;
#else
        return frame->IsFullScreen();
#endif
    };
    Require(!nativeFullScreen(), "maximized parent starts outside native fullscreen");
    NativeKeys::Shortcut(frame, WXK_F11, false);
    Wait(nativeFullScreen, "maximized parent enters native fullscreen before relaunch");
    NativeKeys::Shortcut(frame, WXK_F11, false);
    Wait(
        [frame, &nativeFullScreen] {
            if (nativeFullScreen() || !frame->IsMaximized()) return false;
#ifdef __WXMSW__
            return IsZoomed(static_cast<HWND>(frame->GetHandle())) != FALSE;
#elif defined(__WXGTK__)
            auto* window = gtk_widget_get_window(GTK_WIDGET(frame->GetHandle()));
            return (gdk_window_get_state(window) & GDK_WINDOW_STATE_MAXIMIZED) != 0;
#else
            return true;
#endif
        },
        "parent restores native maximized state after fullscreen");
    const auto presented = std::make_shared<std::optional<bool>>();
    NativeKeys::AfterPresentation(frame, [presented](bool ready) { *presented = ready; });
    Wait([presented] { return presented->has_value(); }, "restored parent completes native presentation");
    Require(**presented, "restored maximized parent reaches native presentation");
    LaunchChild(frame, "maximized-fullscreen", item, true);
}

int Parent(EditorFrame* frame) {
    wxString mode;
    wxGetEnv("WXNOTEPAD_NEW_WINDOW_TEST_MODE", &mode);
    Require(frame->Open(Name(Directory() / "parent.txt")).status == OpenStatus::Opened, "parent must open fixture");
    TestEditor::Append(frame, "!");
    frame->Editor()->Send(Message::SetSel, 2, 5);
    // Unsaved preferences stay in this frame; the child loads the saved defaults.
    frame->Editor()->ToggleWordWrap();
    const auto before = TestEditor::Text(frame);
    const auto path = frame->DocumentPath();
    const auto encoding = frame->DocumentEncoding();
    const auto bom = frame->DocumentHasBom();
    const int item = frame->GetMenuBar()->FindMenuItem("File", "New Window");
    Require(item != wxNOT_FOUND, "File > New Window must exist");
    const auto* entry = frame->GetMenuBar()->GetMenu(0)->FindItemByPosition(1);
    Require(entry && entry->GetId() == item, "New Window must follow New in the native File menu");
    const std::unique_ptr<wxAcceleratorEntry> accelerator(entry->GetAccel());
    Require(accelerator && accelerator->GetFlags() == wxACCEL_ALT && accelerator->GetKeyCode() == 'N',
            "New Window must expose the native Alt+N accelerator");
    Require(wxSetWorkingDirectory(Name(Directory() / "changed working")),
            "test must change the parent's current directory");
    for (const wxString scenario : {"normal", "accelerator", "edge", "maximized"}) {
        if ((mode == "normal" && scenario == "maximized") || (mode == "maximized" && scenario != "maximized")) continue;
#ifndef __WXMSW__
        if (scenario == "edge") continue; // Linux leaves top-level placement to the compositor.
#endif
#ifdef __WXGTK__
        if (SkipUnsupportedMaximize(frame, scenario)) return 77;
#endif
        NormalSizeTransition normalSize(*frame);
        frame->SetSize(100, 100, 640, 480);
        Wait([&normalSize] { return normalSize.Ready(); }, "parent must receive normal size before relaunch");
#ifdef __WXMSW__
        if (scenario == "edge") {
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            Require(GetMonitorInfo(MonitorFromWindow(static_cast<HWND>(frame->GetHandle()), MONITOR_DEFAULTTONEAREST),
                                   &monitor),
                    "parent monitor must be available");
            frame->SetSize(monitor.rcWork.right - 640, monitor.rcWork.bottom - 480, 640, 480);
        }
#endif
        if (scenario == "maximized") {
            frame->Maximize();
            Wait([frame] { return frame->IsMaximized(); }, "parent must maximize before relaunch");
        }
        LaunchChild(frame, scenario, item, scenario == "accelerator" || scenario == "maximized");
        if (scenario == "maximized") LaunchAfterFullScreen(frame, item);
    }
    Require(TestEditor::Text(frame) == before && frame->DocumentPath() == path &&
                frame->DocumentEncoding() == encoding && frame->DocumentHasBom() == bom &&
                frame->Editor()->Send(Message::GetModify),
            "parent document and dirty state must survive");
    TestEditor::RequireSelection(frame->Editor(), 2, 5, "parent selection must survive");
    const auto executable = wxStandardPaths::Get().GetExecutablePath();
#ifdef __WXMSW__
    const auto moved = executable + ".moved";
    Require(wxRenameFile(executable, moved), "test must temporarily move its copied executable");
    const bool launched = frame->NewWindow();
    const bool restored = wxRenameFile(moved, executable);
#else
    const auto binary = std::filesystem::path(executable.ToStdString(wxConvUTF8));
    const auto permissions = std::filesystem::status(binary).permissions();
    std::filesystem::permissions(binary, std::filesystem::perms::none);
    const bool launched = frame->NewWindow();
    std::filesystem::permissions(binary, permissions);
    const bool restored = true;
#endif
    Require(restored && !launched, "an unavailable executable must return launch failure");
    Require(TestEditor::Text(frame) == before && frame->DocumentPath() == path &&
                frame->DocumentEncoding() == encoding && frame->DocumentHasBom() == bom &&
                frame->Editor()->Send(Message::GetModify),
            "failed launch must retain the parent document");
    TestEditor::RequireSelection(frame->Editor(), 2, 5, "failed launch must retain parent selection");
    frame->Editor()->Send(Message::Undo);
    Require(!frame->Editor()->Send(Message::GetModify), "parent undo/save point must survive");
    frame->Close();
    std::puts("PASS: New Window launches a blank independent process and preserves the dirty parent");
    return 0;
}
} // namespace

class NewWindowTest final : public wxApp {
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 0;

public:
    bool OnInit() override {
        settings_ = std::make_unique<SettingsStore>();
        const bool child = argc > 1 && wxString(argv[1]) == "-n";
        if (child) {
            long colorMode = 0;
            if (argc != NewWindowArgumentCount || wxString(argv[2]) != "--window-position" ||
                wxString(argv[4]) != "--startup-color-mode" || !wxString(argv[5]).ToLong(&colorMode) ||
                wxString(argv[6]) != "--config" || wxString(argv[7]) != settings_->Path() ||
                colorMode < std::to_underlying(ColorMode::System) || colorMode > std::to_underlying(ColorMode::Dark))
                return false;
            settings_->values.colorMode = static_cast<ColorMode>(colorMode);
        }
        auto* frame = new EditorFrame(settings_.get());
        if (child && !ApplyInitialWindowPosition(*frame, argv[3])) return false;
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, child](bool ready) {
            try {
                Require(ready, "test frame must reach native presentation");
                if (child) {
                    Require(argc == NewWindowArgumentCount && wxString(argv[1]) == "-n" &&
                                wxString(argv[2]) == "--window-position" &&
                                wxString(argv[4]) == "--startup-color-mode" && wxString(argv[6]) == "--config" &&
                                wxString(argv[7]) == settings_->Path(),
                            "child must receive force-new, its requested window position, runtime color mode and "
                            "the resolved configuration path");
#ifndef __WXMSW__
                    const auto requested = wxSplit(wxString(argv[3]), ',');
                    Require(requested.size() == 5 && requested[2] == "640" && requested[3] == "480",
                            "child must receive the matching normal-size request");
#endif
                    Child(frame);
                } else
                    result_ = Parent(frame);
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
                std::ofstream(Directory() / "failure.txt") << error.what() << '\n';
                result_ = 1;
                frame->Destroy();
            }
        });
        return true;
    }
    int OnExit() override { return result_; }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }
};
wxIMPLEMENT_APP(NewWindowTest);
