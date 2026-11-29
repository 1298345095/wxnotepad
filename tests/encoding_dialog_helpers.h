#pragma once

#include "native_dialog_helpers.h"
#include "native_search_helpers.h"
#include <wx/dialog.h>
#include <wx/timer.h>
#include <iterator>

namespace EncodingDialogs {
class LossPrompt final : public wxTimer {
public:
    bool accept = false;
    int shown = 0;
    LossPrompt() { Start(30); }
    void Notify() override {
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsModal() || !dialog->GetTitle().EndsWith("character loss")) continue;
            auto* button = dialog->FindWindow(accept ? wxID_OK : wxID_CANCEL);
            if (!button) continue;
            Stop();
            ++shown;
            NativeSearch::Click(dialog, accept ? wxID_OK : wxID_CANCEL);
            return;
        }
#ifdef __WXMSW__
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                auto& driver = *reinterpret_cast<LossPrompt*>(data);
                wchar_t title[128]{};
                GetWindowTextW(window, title, static_cast<int>(std::size(title)));
                if (IsWindowVisible(window) && wxString(title).EndsWith("character loss")) {
                    driver.Stop();
                    ++driver.shown;
                    SendMessageW(window, TDM_CLICK_BUTTON, driver.accept ? IDOK : IDCANCEL, 0);
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(this));
#elif defined(__WXGTK__)
        GList* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next) {
            auto* widget = GTK_WIDGET(item->data);
            if (GTK_IS_MESSAGE_DIALOG(widget) && gtk_widget_get_visible(widget) &&
                wxString::FromUTF8(gtk_window_get_title(GTK_WINDOW(widget))).EndsWith("character loss")) {
                Stop();
                ++shown;
                NativeDialogs::Respond(widget, accept ? GTK_RESPONSE_OK : GTK_RESPONSE_CANCEL);
            }
        }
        g_list_free(windows);
#endif
    }
};
} // namespace EncodingDialogs
