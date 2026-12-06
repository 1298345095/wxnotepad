#include "app/editor_frame.h"
#include "app/localization.h"
#include "diagnostics/print.h"
#include "file_helpers.h"
#include "native_fixture.h"
#include "observer_fixture.h"
#include "settings/settings_store.h"
#include <wx/ffile.h>
#include <wx/log.h>
#include <chrono>
#include <cstdio>
#include <memory>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

namespace {
void Require(bool value, const char* message) {
    if (!value) throw NativeFixture::Failure(message);
}

class HiddenStartupFixture : public NativeFixture::ObserverFixture {
public:
    bool Start() {
        AppLocalization::Initialize(1033);
        CreateFrame();
        const auto path = Directory() / "source.txt";
        TestFiles::WriteBytes(path, "hidden startup");
        Require(Frame().Open(TestFiles::Filename(path)).status == OpenStatus::Opened, "open real hidden document");
        Require(!Frame().IsShown(), "fixture starts with an actual hidden frame");
        StartObservation([this] { Check(); });
        return true;
    }

private:
    enum class Phase { Initial, Acknowledgement, Restored };

    void Check() noexcept {
        try {
            Require(std::chrono::steady_clock::now() < Deadline(),
                    "hidden startup observation and restoration complete");
            const wxLogNull quietRead;
            wxFFile file(TestFiles::Filename(Directory() / "state"), "rb");
            wxString state;
            if (!file.IsOpened() || !file.ReadAll(&state)) return;
            Require(state.Contains("length\t14\n") && state.Contains("result\tok\n"),
                    "published state preserves the real document");
            if (phase_ == Phase::Initial && state.StartsWith("sequence\t0\n")) {
                Require(state.Contains("\nshown\t0\n") && !Frame().IsShown(), "initial snapshot observes hidden frame");
                TestFiles::WriteBytes(Directory() / "command", "1\nsnapshot\n");
                phase_ = Phase::Acknowledgement;
            } else if (phase_ == Phase::Acknowledgement && state.StartsWith("sequence\t1\n")) {
                Require(state.Contains("\nshown\t0\n") && !Frame().IsShown(),
                        "snapshot command acknowledges while frame is still hidden");
                Frame().Show();
                phase_ = Phase::Restored;
            } else if (phase_ == Phase::Restored && state.Contains("\nshown\t1\n")) {
                Require(Frame().IsShown(), "restored snapshot observes the real shown frame");
#ifdef __WXGTK__
                Require(gtk_widget_get_mapped(GTK_WIDGET(Frame().GetHandle())), "restored native GTK frame is mapped");
#endif
                Succeed();
                std::puts("PASS: hidden startup publishes and acknowledges before real window restoration");
                Finish();
            }
        } catch (const std::exception& error) {
            DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
            Finish();
        }
    }

    Phase phase_ = Phase::Initial;
};
} // namespace
WXNOTEPAD_NATIVE_FIXTURE(HiddenStartupFixture);
