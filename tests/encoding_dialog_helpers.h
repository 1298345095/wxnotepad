#pragma once

#include "native_dialog_helpers.h"
#include "native_search_helpers.h"
#include <wx/dialog.h>
#include <wx/listbox.h>
#include <wx/timer.h>
#include <wx/treectrl.h>
#include <functional>
#include <iterator>
#include <utility>

namespace EncodingDialogs {
// Both picker timers run inside ShowModal. Closing a GTK dialog while its
// opening key-up is queued can discard that event with the dialog's surface.
inline bool OpeningKeyPending() {
#ifdef __WXGTK__
    const auto* opening = NativeSearch::OpeningShortcut::Current();
    // On expiry let the dialog unwind so Shortcut reports the missing release.
    return opening && !opening->Released() && NativeSearch::OpeningShortcut::Clock::now() < opening->Deadline();
#else
    return false;
#endif
}

class Picker final : public wxTimer {
public:
    static Picker Current(const wxString& label, wxStandardID response = wxID_OK) {
        return Picker(Kind::Current, label, response);
    }
    static Picker Reload(const wxString& label, wxStandardID response = wxID_OK) {
        return Picker(Kind::Reload, label, response);
    }

    wxString initial;
    int shown = 0;
    bool found = false;
    std::function<void()> onPrompt;

private:
    enum class Kind { Current, Reload };
    Kind kind_;
    wxString label_;
    wxStandardID response_;

    Picker(Kind kind, const wxString& label, wxStandardID response) : kind_(kind), label_(label), response_(response) {
        constexpr int PollIntervalMilliseconds = 30;
        Start(PollIntervalMilliseconds);
    }
    bool SelectCurrent(wxDialog& dialog) {
        auto* tree = wxDynamicCast(dialog.FindWindowByName("Current encoding", &dialog), wxTreeCtrl);
        if (!tree) return false;
        initial = tree->GetItemText(tree->GetSelection());
        return NativeDialogs::SelectTreeLabel(*tree, label_);
    }
    bool SelectSource(wxDialog& dialog) {
        auto* list = wxDynamicCast(dialog.FindWindowByName("Source encoding", &dialog), wxListBox);
        if (!list) return false;
        if (list->GetSelection() != wxNOT_FOUND) initial = list->GetStringSelection();
        const int index = list->FindString(label_);
        if (index == wxNOT_FOUND) return false;
        list->SetSelection(index);
        wxCommandEvent changed(wxEVT_LISTBOX, list->GetId());
        list->GetEventHandler()->ProcessEvent(changed);
        return true;
    }
    void Notify() override {
        if (OpeningKeyPending()) return;
        const auto title =
            kind_ == Kind::Current ? wxGetTranslation("Select Encoding") : wxGetTranslation("Reload With Encoding");
        for (auto* window : wxTopLevelWindows) {
            auto* dialog = wxDynamicCast(window, wxDialog);
            if (!dialog || !dialog->IsShown() || !dialog->IsModal() || dialog->GetTitle() != title) continue;
            ++shown;
            found = kind_ == Kind::Current ? SelectCurrent(*dialog) : SelectSource(*dialog);
            if (auto callback = std::exchange(onPrompt, {})) {
                // Consume the callback before modal response dispatch can re-enter the timer.
                Stop();
                callback();
            }
            wxCommandEvent response(wxEVT_BUTTON, found ? response_ : wxID_CANCEL);
            dialog->GetEventHandler()->ProcessEvent(response);
            return;
        }
    }
};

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
