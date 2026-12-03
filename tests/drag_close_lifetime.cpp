#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "settings/settings_store.h"
#include "file_helpers.h"
#include "native_key_helpers.h"
#include "native_fixture.h"
#include <wx/wx.h>
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <cstdio>
#include <memory>
#include <print>

class DragCloseFixture {
public:
    bool Start() {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        if (GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())) {
            skipped_ = true;
            std::puts("SKIP: this regression drives X11 native mouse coordinates");
            return true;
        }
        cancel_ = wxTheApp->argc > 1;
        wxTheApp->SetExitOnFrameDelete(true);
        // Reset the private session's button before creating the source window:
        // a synthetic release over the new editor would change its selection.
        if (wxExecute("xdotool mouseup 1", wxEXEC_SYNC) != 0) return false;
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(root_.Path() / "owned.ini"));
        frame_ = std::make_unique<EditorFrame>(settings_.get()).release();
        frame_->SetSize(900, 600);
        frame_->Bind(wxEVT_DESTROY, [this](wxWindowDestroyEvent& event) {
            if (event.GetEventObject() == frame_) {
                destroyed_ = true;
                std::puts("full EditorFrame destroyed");
            }
            event.Skip();
        });
        auto* editor = frame_->Editor();
        using enum Scintilla::Message;
        editor->Send(SetText, 0, reinterpret_cast<intptr_t>("native drag payload"));
        editor->Send(SetSel, 0, 19);
        editor->Send(EmptyUndoBuffer);
        editor->Send(SetSavePoint);
        auto* widget = editor->GetConnectWidget();
        g_signal_connect(widget, "drag-begin", G_CALLBACK(+[](GtkWidget*, GdkDragContext* context, gpointer value) {
                             auto& self = *static_cast<DragCloseFixture*>(value);
                             self.began_ = true;
                             self.context_ = GDK_DRAG_CONTEXT(g_object_ref(context));
                             std::puts("actual native mouse drag-begin");
                             g_timeout_add(
                                 150,
                                 +[](gpointer value) -> gboolean {
                                     auto& self = *static_cast<DragCloseFixture*>(value);
                                     if (self.cancel_) {
                                         std::puts("cancel control");
                                         gtk_drag_cancel(self.context_);
                                     } else {
                                         std::puts("closing full EditorFrame during native drag");
                                         self.frame_->Close();
                                     }
                                     return G_SOURCE_REMOVE;
                                 },
                                 &self);
                         }),
                         this);
        g_signal_connect(widget, "drag-end", G_CALLBACK(+[](GtkWidget*, GdkDragContext*, gpointer value) {
                             auto& self = *static_cast<DragCloseFixture*>(value);
                             std::puts("actual native drag-end");
                             if (self.cancel_) wxTheApp->CallAfter([fixture = &self] { fixture->frame_->Close(); });
                         }),
                         this);
        frame_->Show();
        NativeKeys::AfterPresentation(frame_, [this, editor](bool ready) {
            if (!ready) {
                frame_->Close();
                return;
            }
            using enum Scintilla::Message;
            editor->SetFocus();
            const auto point = editor->ClientToScreen(
                wxPoint(static_cast<int>(editor->Send(PointXFromPosition, 0, 2)),
                        static_cast<int>(editor->Send(PointYFromPosition, 0, 2) + editor->Send(TextHeight, 0) / 2)));
            const auto command =
                wxString::Format("xdotool mousemove --sync %d %d mousedown 1 sleep 0.05 mousemove --sync %d %d",
                                 point.x, point.y, point.x + 40, point.y + 8);
            std::puts("starting actual X11 mouse gesture");
            wxExecute(command, wxEXEC_ASYNC);
        });
        return true;
    }
    int Run() {
        if (skipped_) return 77;
        wxTheApp->OnRun();
        const bool released = wxExecute("xdotool mouseup 1", wxEXEC_SYNC) == 0;
        std::println("main loop returned: began={:d} destroyed={:d}", began_, destroyed_);
        if (context_) g_object_unref(context_);
        return began_ && destroyed_ && released ? 0 : 1;
    }

private:
    TestFiles::TemporaryRoot root_;
    std::unique_ptr<SettingsStore> settings_;
    EditorFrame* frame_ = nullptr;
    GdkDragContext* context_ = nullptr;
    bool skipped_ = false;
    bool cancel_ = false;
    bool began_ = false;
    bool destroyed_ = false;
};
WXNOTEPAD_NATIVE_FIXTURE(DragCloseFixture);
