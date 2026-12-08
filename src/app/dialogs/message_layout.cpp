#include "app/dialogs/message_layout.h"
#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/window.h>
#ifdef __WXMSW__
#include <windows.h>
#elif defined(__WXGTK__)
#include <gtk/gtk.h>
#endif

struct MessageLayout::NativeMessage {
    wxDialog* dialog = nullptr;
    wxString caption;
    size_t generation = 0;
    int modalDepth = 0;
#ifdef __WXMSW__
    HWND owner = nullptr;
    HHOOK hook = nullptr;
    inline static thread_local NativeMessage* current = nullptr;
    static LRESULT CALLBACK Create(int code, WPARAM window, LPARAM data) {
        auto* message = current;
        if (code >= 0 && message && wxModalDialogHook::GetOpenCount() != message->modalDepth) {
            message->Stop();
            message = nullptr;
        }
        if (code == HCBT_CREATEWND && message) {
            auto* create = reinterpret_cast<CBT_CREATEWNDW*>(data)->lpcs;
            constexpr ULONG_PTR DialogClassAtom = 0x8002;
            if (reinterpret_cast<ULONG_PTR>(create->lpszClass) == DialogClassAtom &&
                create->hwndParent == message->owner) {
                // Adapt the original native-message creation boundary, before
                // Windows creates children and inherits the mirrored layout.
                const auto hwnd = reinterpret_cast<HWND>(window);
                SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_LAYOUTRTL);
                message->Stop();
            }
        }
        return CallNextHookEx(nullptr, code, window, data);
    }
    void Arm(wxWindow& parent) {
        owner = static_cast<HWND>(parent.GetHandle());
        if (current) current->Stop();
        current = this;
        hook = SetWindowsHookExW(WH_CBT, Create, nullptr, GetCurrentThreadId());
    }
    void Stop() {
        if (hook) UnhookWindowsHookEx(hook);
        hook = nullptr;
        if (current == this) current = nullptr;
    }
#elif defined(__WXGTK__)
    GtkWindow* owner = nullptr;
    gulong hook = 0;
    static void Mirror(GtkWidget* widget) {
        gtk_widget_set_direction(widget, GTK_TEXT_DIR_RTL);
        if (GTK_IS_CONTAINER(widget))
            gtk_container_forall(GTK_CONTAINER(widget), [](GtkWidget* child, gpointer) { Mirror(child); }, nullptr);
    }
    static gboolean Map(GSignalInvocationHint*, guint count, const GValue* values, gpointer data) {
        auto& message = *static_cast<NativeMessage*>(data);
        if (wxModalDialogHook::GetOpenCount() != message.modalDepth) {
            message.hook = 0;
            return FALSE;
        }
        if (!count) return TRUE;
        auto* widget = GTK_WIDGET(g_value_get_object(values));
        if (!GTK_IS_MESSAGE_DIALOG(widget) || gtk_window_get_transient_for(GTK_WINDOW(widget)) != message.owner ||
            wxString::FromUTF8(gtk_window_get_title(GTK_WINDOW(widget))) != message.caption)
            return TRUE;
        Mirror(widget);
        message.hook = 0;
        return FALSE;
    }
    void Arm(wxWindow& parent) {
        owner = GTK_WINDOW(parent.GetHandle());
        hook = g_signal_add_emission_hook(g_signal_lookup("map", GTK_TYPE_WIDGET), 0, Map, this, nullptr);
    }
    void Stop() {
        if (hook) g_signal_remove_emission_hook(g_signal_lookup("map", GTK_TYPE_WIDGET), hook);
        hook = 0;
    }
#else
    void Arm(wxWindow&) {}
    void Stop() {}
#endif
};

MessageLayout::MessageLayout(wxWindow& owner, const bool& rightToLeft)
    : owner_(owner), rightToLeft_(rightToLeft), native_(std::make_shared<NativeMessage>()) {
    Register();
}
MessageLayout::~MessageLayout() {
    Unregister();
    native_->Stop();
}
int MessageLayout::Enter(wxDialog* dialog) {
    auto* parent = dialog->GetParentForModalDialog();
    auto* ancestor = parent;
    while (ancestor && ancestor != &owner_)
        ancestor = ancestor->GetParent();
    if (!ancestor || !parent) return wxID_NONE;
    native_->Stop();
    auto* message = wxDynamicCast(dialog, wxMessageDialog);
    if (!rightToLeft_ || !message) return wxID_NONE;
    native_->dialog = dialog;
    native_->caption = message->GetCaption();
    // CallEnter increments this count only after every hook permits showing.
    // A preempted message cannot authorize an unrelated native creation.
    native_->modalDepth = GetOpenCount() + 1;
    const auto generation = ++native_->generation;
    native_->Arm(*parent);
    // Another modal hook may answer without creating a window, in which case
    // wx does not call Exit(). Disarm before the next native event-loop turn.
    owner_.CallAfter([pending = std::weak_ptr(native_), generation] {
        if (const auto native = pending.lock(); native && native->generation == generation) native->Stop();
    });
    return wxID_NONE;
}
void MessageLayout::Exit(wxDialog* dialog) {
    if (native_->dialog == dialog) {
        native_->Stop();
        native_->dialog = nullptr;
    }
}
