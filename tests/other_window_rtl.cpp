#include "app/localization.h"
#include "file_helpers.h"
#include "native_tree_input.h"
#include "native_search_helpers.h"
#include "settings/settings_store.h"
#include <wx/menu.h>
#include <wx/statusbr.h>
#include <wx/listctrl.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <algorithm>
#include <memory>

namespace {
constexpr int EnglishLanguage = 1033;
int Menu(EditorFrame& frame, const char* group, const char* command) {
    return frame.GetMenuBar()->FindMenuItem(wxGetTranslation(group), wxGetTranslation(command));
}
void Present(wxDialog& dialog) {
#ifdef __WXGTK__
    auto* widget = GTK_WIDGET(dialog.GetHandle());
    if (gtk_widget_get_scale_factor(widget) > 1 && !GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(widget))) {
        // Keep this fixture's enlarged surface within the private X11 output.
        const auto display = wxGetDisplaySize();
        dialog.SetSize(0, 0, display.x, display.y);
        bool presented = false;
        NativeKeys::AfterPresentation(&dialog, [&presented](bool ready) { presented = ready; });
        NativeTreeInput::Wait([&] { return presented; }, "scaled native dialog is presented before pointer input");
        return;
    }
#endif
    NativeTreeInput::Present(dialog);
}
#ifdef __WXGTK__
void Click(wxWindow& control, const wxPoint& point) {
    const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(control.GetHandle()));
    NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
}
#endif
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
wxTreeItemId Find(wxTreeCtrl& tree, wxTreeItemId parent, const wxString& label) {
    wxTreeItemIdValue cookie;
    for (auto item = tree.GetFirstChild(parent, cookie); item.IsOk(); item = tree.GetNextChild(parent, cookie)) {
        if (tree.GetItemText(item) == label) return item;
        if (const auto child = Find(tree, item, label); child.IsOk()) return child;
    }
    return {};
}
wxRect TextBounds(wxTreeCtrl& tree, wxTreeItemId item) {
    wxRect bounds;
    Require(tree.GetBoundingRect(item, bounds, true), "visible native encoding label has real bounds");
    const auto first = tree.ClientToScreen(bounds.GetTopLeft());
    const auto last = tree.ClientToScreen(bounds.GetBottomRight());
    return wxRect(wxPoint(std::min(first.x, last.x), std::min(first.y, last.y)),
                  wxPoint(std::max(first.x, last.x), std::max(first.y, last.y)));
}
void ClickLabel(wxTreeCtrl& tree, wxTreeItemId item) {
    tree.EnsureVisible(item);
    wxYield();
    const auto bounds = TextBounds(tree, item);
    const auto point = wxPoint(bounds.x + bounds.width / 2, bounds.y + bounds.height / 2);
    std::printf("Pointer target: %s at %d,%d selected=%s\n", tree.GetItemText(item).utf8_str().data(), point.x, point.y,
                tree.GetItemText(tree.GetSelection()).utf8_str().data());
#ifdef __WXGTK__
    Click(tree, point);
#else
    NativeTreeInput::SendGesture(tree, [point](HWND target) {
        NativeTreeInput::Move(target, point);
        NativeTreeInput::Mouse(MOUSEEVENTF_LEFTDOWN);
        NativeTreeInput::Mouse(MOUSEEVENTF_LEFTUP);
    });
#endif
    NativeTreeInput::Wait([&] { return tree.GetSelection() == item; },
                          "real pointer selects the visible mirrored encoding item");
}
class EncodingDialog final : public wxModalDialogHook {
public:
    explicit EncodingDialog(bool rtl = true, wxString title = _("Select Encoding"), wxString name = "Current encoding",
                            wxString group = _("Unicode"), wxString item = "UTF-8")
        : rtl_(rtl), title_(std::move(title)), name_(std::move(name)), group_(std::move(group)),
          item_(std::move(item)) {
        Register();
    }
    ~EncodingDialog() override { Unregister(); }
    std::string failure;
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != title_) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            try {
                visited = true;
                auto* tree = wxDynamicCast(wxWindow::FindWindowByName(name_, dialog), wxTreeCtrl);
                Require(tree, "public Encoding More opens its production native tree");
                Present(*dialog);
                const auto unicode = Find(*tree, tree->GetRootItem(), group_);
                const auto utf8 = Find(*tree, tree->GetRootItem(), item_);
                Require(unicode.IsOk() && utf8.IsOk(), "native tree retains Unicode hierarchy and UTF-8 choice");
                tree->Expand(unicode);
                tree->EnsureVisible(utf8);
                wxYield();
                const auto group = TextBounds(*tree, unicode);
                const auto item = TextBounds(*tree, utf8);
                const auto area = tree->GetScreenRect();
                std::printf("Encoding tree: area=%d,%d,%d,%d group=%d..%d item=%d..%d\n", area.x, area.y, area.width,
                            area.height, group.x, group.GetRight(), item.x, item.GetRight());
                if (rtl_)
                    Require(group.GetRight() > area.x + area.width / 2 && item.GetRight() < group.GetRight(),
                            "imported Other Window RTL mirrors native hierarchy and text at the right edge");
                else
                    Require(group.x < area.x + area.width / 2 && item.x > group.x,
                            "disabled Other Window RTL restores native left hierarchy indentation");
                Require(dialog->GetLayoutDirection() == wxLayout_LeftToRight,
                        "Other Window RTL leaves the surrounding dialog LTR as in the original");
                const auto ok = dialog->FindWindow(wxID_OK)->GetScreenRect();
                const auto cancel = dialog->FindWindow(wxID_CANCEL)->GetScreenRect();
#ifdef __WXMSW__
                Require(ok.x < cancel.x, "original Windows OK then Cancel button order remains LTR");
#else
                Require(cancel.x < ok.x, "native GTK Cancel then OK button order remains unchanged");
#endif
                // Separate item gestures by visiting its parent; repeated opens
                // must not become the native double-click acceptance gesture.
                ClickLabel(*tree, unicode);
                ClickLabel(*tree, utf8);
            } catch (const std::exception& error) {
                failure = error.what();
            }
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        return wxID_NONE;
    }

private:
    bool rtl_;
    wxString title_;
    wxString name_;
    wxString group_;
    wxString item_;
};
class DefaultEncodingDialog final : public wxModalDialogHook {
public:
    DefaultEncodingDialog() { Register(); }
    ~DefaultEncodingDialog() override { Unregister(); }
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != _("Default Encoding")) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            visited = true;
            auto* choose = wxWindow::FindWindowByName("Choose default encoding", dialog);
            if (choose) NativeSearch::Click(dialog, choose->GetId());
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        return wxID_NONE;
    }
};
class RecentDialog final : public wxModalDialogHook {
public:
    explicit RecentDialog(wxString title = _("Recent Files"), wxString name = "Recent files")
        : title_(std::move(title)), name_(std::move(name)) {
        Register();
    }
    ~RecentDialog() override { Unregister(); }
    std::string failure;
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != title_) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            try {
                visited = true;
                auto* files = wxDynamicCast(wxWindow::FindWindowByName(name_, dialog), wxListCtrl);
                Require(files && files->GetItemCount() == 1,
                        "public Recent Files loads the independent original INI item");
                Present(*dialog);
                wxRect label;
                Require(files->GetItemRect(0, label, wxLIST_RECT_LABEL),
                        "native file row exposes its visible label bounds");
                const auto first = files->ClientToScreen(label.GetTopLeft());
                const auto last = files->ClientToScreen(label.GetBottomRight());
                const auto area = files->GetScreenRect();
                std::printf("Recent file label: %d..%d inside %d..%d\n", first.x, last.x, area.x, area.GetRight());
                Require(std::min(first.x, last.x) > area.x + area.width / 2,
                        "Other Window RTL places the actual native file label at the right edge");
                Require(dialog->GetLayoutDirection() == wxLayout_LeftToRight,
                        "the Recent Files container and its controls retain native LTR order");
                const auto point = wxPoint((first.x + last.x) / 2, (first.y + last.y) / 2);
#ifdef __WXGTK__
                Click(*files, point);
#else
                NativeFocus::Activate(static_cast<HWND>(dialog->GetHandle()), static_cast<HWND>(files->GetHandle()));
                auto input = std::async(std::launch::async, [files, point] {
                    NativeTreeInput::Move(static_cast<HWND>(files->GetHandle()), point);
                    NativeTreeInput::Mouse(MOUSEEVENTF_LEFTDOWN);
                    NativeTreeInput::Mouse(MOUSEEVENTF_LEFTUP);
                });
                while (input.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
                    wxYield();
                    wxMilliSleep(10);
                }
                input.get();
#endif
                NativeTreeInput::Wait([files] { return files->GetSelectedItemCount() == 1; },
                                      "real pointer selects the mirrored file row");
            } catch (const std::exception& error) {
                failure = error.what();
            }
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        return wxID_NONE;
    }

private:
    wxString title_;
    wxString name_;
};
class OpenWithDialog final : public wxModalDialogHook {
public:
    OpenWithDialog() { Register(); }
    ~OpenWithDialog() override { Unregister(); }
    std::string failure;
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (dialog->GetTitle() != _("Open Document With")) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            try {
                visited = true;
                auto* programs = wxDynamicCast(wxWindow::FindWindowByName("open-with-programs", dialog), wxListBox);
                Require(programs && programs->GetCount() == 100,
                        "public Open With lists the owned independent program entries");
                Present(*dialog);
#ifdef __WXMSW__
                SCROLLBARINFO scrollbar{};
                scrollbar.cbSize = sizeof(scrollbar);
                Require(GetScrollBarInfo(static_cast<HWND>(programs->GetHandle()), OBJID_VSCROLL, &scrollbar) &&
                            scrollbar.rcScrollBar.left < programs->GetScreenRect().x + programs->GetSize().x / 2,
                        "Other Window RTL moves the native program-list scrollbar to the left");
#else
                auto* window = GTK_WIDGET(programs->GetHandle());
                auto* scrollbar = gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(window));
                int x = 0;
                int y = 0;
                Require(gtk_widget_get_visible(scrollbar) &&
                            gtk_widget_translate_coordinates(scrollbar, window, 0, 0, &x, &y) &&
                            x < gtk_widget_get_allocated_width(window) / 2,
                        "Other Window RTL moves the native program-list scrollbar to the left");
#endif
                wxPoint target;
                bool found = false;
                constexpr int TargetRow = 2;
                const auto size = programs->GetClientSize();
                for (int y = 0; y < size.y && !found; ++y)
                    if (programs->HitTest(wxPoint(size.x / 2, y)) == TargetRow) {
                        target = programs->ClientToScreen(wxPoint(size.x / 2, y + programs->GetCharHeight() / 2));
                        found = true;
                    }
                Require(found, "the mirrored native program row is visible and hit-testable");
#ifdef __WXGTK__
                Click(*programs, target);
#else
                NativeFocus::Activate(static_cast<HWND>(dialog->GetHandle()), static_cast<HWND>(programs->GetHandle()));
                auto input = std::async(std::launch::async, [programs, target] {
                    NativeTreeInput::Move(static_cast<HWND>(programs->GetHandle()), target);
                    NativeTreeInput::Mouse(MOUSEEVENTF_LEFTDOWN);
                    NativeTreeInput::Mouse(MOUSEEVENTF_LEFTUP);
                });
                while (input.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
                    wxYield();
                    wxMilliSleep(10);
                }
                input.get();
#endif
                NativeTreeInput::Wait([programs] { return programs->GetSelection() == TargetRow; },
                                      "real pointer selects the mirrored native program row");
                Require(dialog->GetLayoutDirection() == wxLayout_LeftToRight,
                        "Open With directory controls, container and buttons remain LTR");
            } catch (const std::exception& error) {
                failure = error.what();
            }
            NativeSearch::Click(dialog, wxID_CANCEL);
        });
        return wxID_NONE;
    }
};
class SaveQuestion final : public wxTimer {
public:
    explicit SaveQuestion(bool rtl = true) : rtl_(rtl) { Start(20); }
#ifdef __WXGTK__
    ~SaveQuestion() override {
        if (frameClock_) {
            if (afterPaint_ && g_signal_handler_is_connected(frameClock_, afterPaint_))
                g_signal_handler_disconnect(frameClock_, afterPaint_);
            g_object_unref(frameClock_);
        }
    }
#endif
    std::string failure;
    bool visited = false;
    void Notify() override {
#ifdef __WXMSW__
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND window, LPARAM data) -> BOOL {
                auto& self = *reinterpret_cast<SaveQuestion*>(data);
                wchar_t title[128]{};
                GetWindowTextW(window, title, 128);
                if (wxString(title) != _("Save changes?") || !IsWindowVisible(window)) return TRUE;
                struct Buttons {
                    HWND yes = nullptr, no = nullptr, cancel = nullptr;
                } buttons;
                EnumChildWindows(
                    window,
                    [](HWND child, LPARAM state) -> BOOL {
                        wchar_t type[32]{}, text[256]{};
                        GetClassNameW(child, type, 32);
                        if (wxString(type) != "Button" || !IsWindowVisible(child)) return TRUE;
                        GetWindowTextW(child, text, 256);
                        const auto label = wxStripMenuCodes(wxString(text), wxStrip_Menu);
                        auto& buttons = *reinterpret_cast<Buttons*>(state);
                        if (label == wxStripMenuCodes(_("&Save"), wxStrip_Menu)) buttons.yes = child;
                        if (label == wxStripMenuCodes(_("&Discard"), wxStrip_Menu)) buttons.no = child;
                        if (label == wxStripMenuCodes(_("&Cancel"), wxStrip_Menu)) buttons.cancel = child;
                        return TRUE;
                    },
                    reinterpret_cast<LPARAM>(&buttons));
                const auto [yes, no, cancel] = buttons;
                if (!yes || !no || !cancel) return TRUE;
                self.Stop();
                self.visited = true;
                try {
                    RECT save{}, discard{}, close{};
                    Require(GetWindowRect(yes, &save) && GetWindowRect(no, &discard) && GetWindowRect(cancel, &close),
                            "native save question exposes all actual button bounds");
                    const bool mirrored = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
                    Require(mirrored == self.rtl_ &&
                                (self.rtl_ ? close.right <= discard.left && discard.right <= save.left
                                           : save.right <= discard.left && discard.right <= close.left),
                            "Other Window controls actual native save question layout and Yes/No/Cancel order");
                    Require(GetFocus() == yes, "mirrored and LTR questions retain native keyboard focus on Save");
                } catch (const std::exception& error) {
                    self.failure = error.what();
                }
                // wx's stock TaskDialog buttons have nested HWNDs with ID 0;
                // retain the established native task-dialog response path.
                SendMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
                return FALSE;
            },
            reinterpret_cast<LPARAM>(this));
#else
        GList* windows = gtk_window_list_toplevels();
        for (auto* entry = windows; entry; entry = entry->next) {
            auto* widget = GTK_WIDGET(entry->data);
            if (!GTK_IS_MESSAGE_DIALOG(widget) || !gtk_widget_get_mapped(widget) ||
                wxString::FromUTF8(gtk_window_get_title(GTK_WINDOW(widget))) != _("Save changes?"))
                continue;
            auto* dialog = GTK_DIALOG(widget);
            auto* yes = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_YES);
            auto* no = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_NO);
            auto* cancel = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_CANCEL);
            if (!yes || !no || !cancel || !gtk_widget_get_mapped(cancel)) continue;
            if (!frameClock_) {
                frameClock_ = gtk_widget_get_frame_clock(widget);
                if (!frameClock_) continue;
                g_object_ref(frameClock_);
                afterPaint_ = g_signal_connect(frameClock_, "after-paint", G_CALLBACK(AfterPaint), this);
                // Mapping and direction changes precede GTK's queued layout.
                // Observe the next completed frame before reading geometry;
                // readiness must not depend on the expected button order.
                gdk_frame_clock_request_phase(frameClock_, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
                continue;
            }
            if (!presented_) continue;
            Stop();
            visited = true;
            try {
                int saveX = 0, noX = 0, cancelX = 0, y = 0;
                Require(gtk_widget_translate_coordinates(yes, widget, 0, 0, &saveX, &y) &&
                            gtk_widget_translate_coordinates(no, widget, 0, 0, &noX, &y) &&
                            gtk_widget_translate_coordinates(cancel, widget, 0, 0, &cancelX, &y),
                        "native GTK save question exposes actual button coordinates");
                std::printf("Native save question: direction=%d Save=%d No=%d Cancel=%d\n",
                            gtk_widget_get_direction(widget), saveX, noX, cancelX);
                // GTK's native LTR order is Discard, Cancel, Save; RTL reverses it.
                Require(rtl_ ? saveX + gtk_widget_get_allocated_width(yes) <= cancelX &&
                                   cancelX + gtk_widget_get_allocated_width(cancel) <= noX
                             : noX + gtk_widget_get_allocated_width(no) <= cancelX &&
                                   cancelX + gtk_widget_get_allocated_width(cancel) <= saveX,
                        "Other Window controls the actual native GTK save question button order");
                Require(gtk_window_get_default_widget(GTK_WINDOW(widget)) == yes,
                        "mirrored save question retains its original default Save action");
            } catch (const std::exception& error) {
                failure = error.what();
            }
            gtk_button_clicked(GTK_BUTTON(cancel));
            break;
        }
        g_list_free(windows);
#endif
    }

private:
    bool rtl_;
#ifdef __WXGTK__
    static void AfterPaint(GdkFrameClock* clock, gpointer data) {
        auto& self = *static_cast<SaveQuestion*>(data);
        g_signal_handler_disconnect(clock, self.afterPaint_);
        self.afterPaint_ = 0;
        self.presented_ = true;
    }
    GdkFrameClock* frameClock_ = nullptr;
    gulong afterPaint_ = 0;
    bool presented_ = false;
#endif
};
class PreemptMessage final : public wxModalDialogHook {
public:
    PreemptMessage() { Register(); }
    ~PreemptMessage() override { Unregister(); }
    bool active = false;
    bool visited = false;
    int Enter(wxDialog* dialog) override {
        if (active && wxDynamicCast(dialog, wxMessageDialog)) {
            visited = true;
            return wxID_CANCEL;
        }
        return wxID_NONE;
    }
};
class OrdinaryDialog final : public wxModalDialogHook {
public:
    explicit OrdinaryDialog(bool nestedMessage = false) : nestedMessage_(nestedMessage) { Register(); }
    ~OrdinaryDialog() override { Unregister(); }
    bool visited = false;
    std::string failure;
    int Enter(wxDialog* dialog) override {
        if (wxDynamicCast(dialog, wxMessageDialog) || dialog->GetTitle() != _("Save changes?")) return wxID_NONE;
        wxTheApp->CallAfter([this, dialog] {
            NativeKeys::AfterPresentation(dialog, [this, dialog](bool ready) {
                try {
                    visited = true;
                    if (nestedMessage_) {
                        SaveQuestion question;
                        wxMessageDialog message(dialog, "Owned nested question", _("Save changes?"),
                                                wxYES_NO | wxCANCEL | wxICON_QUESTION);
                        message.SetYesNoCancelLabels(_("&Save"), _("&Discard"), _("&Cancel"));
                        Require(message.ShowModal() == wxID_CANCEL && question.visited && question.failure.empty(),
                                question.failure.empty() ? "nested owned native message mirrors and cancels"
                                                         : question.failure.c_str());
                    }
                    Require(ready && dialog->GetLayoutDirection() == wxLayout_LeftToRight,
                            "ordinary dialog remains native LTR after message preemption or nested cancellation");
                    const auto ok = dialog->FindWindow(wxID_OK)->GetScreenRect();
                    const auto cancel = dialog->FindWindow(wxID_CANCEL)->GetScreenRect();
#ifdef __WXMSW__
                    Require(ok.x < cancel.x, "preemption preserves actual Windows ordinary-dialog button order");
#else
                    Require(cancel.x < ok.x, "preemption preserves actual GTK ordinary-dialog button order");
#endif
                } catch (const std::exception& error) {
                    failure = error.what();
                }
                dialog->EndModal(wxID_CANCEL);
            });
        });
        return wxID_NONE;
    }

private:
    bool nestedMessage_;
};
class OtherWindowRtlApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        const int language = argc > 1 ? wxAtoi(argv[1]) : EnglishLanguage;
        AppLocalization::Initialize(static_cast<uint16_t>(language));
        const auto ini = TestFiles::TemporaryDirectory() / "wxnotepad.ini";
        const auto favorites = ini.parent_path() / "favorites";
        std::filesystem::create_directories(favorites);
        TestFiles::WriteBytes(favorites / "item.txt", "favorite sample\n");
        const auto programs = ini.parent_path() / "programs";
        std::filesystem::create_directories(programs);
        for (int index = 0; index < 100; ++index)
            TestFiles::WriteBytes(programs / ("program" + std::to_string(index) + ".desktop"), "owned program entry\n");
        TestFiles::WriteBytes(ini, "[Settings]\nSaveSettings=0\nWindowLayoutRTL=1\nSaveRecentFiles=33\nFavorites=" +
                                       TestFiles::Filename(favorites).utf8_string() +
                                       "\nOpenWithDir=" + TestFiles::Filename(programs).utf8_string() +
                                       "\n[Settings2]\nUILanguage=" + std::to_string(language) +
                                       "\n[Recent Files]\n01=/rtl327.txt\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        // Register before the frame's production modal adapter so its Enter()
        // has run when this public hook preempts the native message.
        preempt_ = std::make_unique<PreemptMessage>();
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, language](bool ready) {
            try {
                Require(ready, "Other Window RTL fixture is natively presented");
                {
                    RecentDialog recent;
                    const int history = Menu(*frame, "&File", "Recent (&History)...\tAlt+H");
                    Require(history != wxNOT_FOUND, "public File Recent History command exists");
                    NativeSearch::Command(frame, history);
                    Require(recent.visited && recent.failure.empty(),
                            recent.failure.empty() ? "shows the actual recent files list" : recent.failure.c_str());
                }
                {
                    RecentDialog favorites(_("Favorites"), "File favorites");
                    const int browse = Menu(*frame, "&File", "&Open Favorites...\tAlt+I");
                    Require(browse != wxNOT_FOUND, "public File Favorites command exists");
                    NativeSearch::Command(frame, browse);
                    Require(favorites.visited && favorites.failure.empty(),
                            favorites.failure.empty() ? "shows the actual favorites list" : favorites.failure.c_str());
                }
                TestEditor::Append(frame, "Latin UTF-8 sample\n");
                frame->Editor()->Send(Scintilla::Message::SetSel, 2, 7);
                const auto undo = frame->Editor()->Send(Scintilla::Message::GetUndoActions);
                const auto encoding = frame->DocumentEncoding();
                {
                    SaveQuestion question;
                    NativeSearch::Command(frame, wxID_NEW);
                    Require(question.visited && question.failure.empty(),
                            question.failure.empty() ? "opens actual native save question" : question.failure.c_str());
                }
                {
                    preempt_->active = true;
                    NativeSearch::ActivateCommand(frame, wxID_NEW);
                    Require(preempt_->visited, "the existing public modal seam preempts the actual save question");
                    // Create before yielding, with the same owner and caption:
                    // deferred cleanup alone cannot protect this native window.
                    wxDialog ordinary(frame, wxID_ANY, _("Save changes?"));
                    ordinary.SetSizerAndFit(ordinary.CreateButtonSizer(wxOK | wxCANCEL));
                    OrdinaryDialog observe;
                    ordinary.ShowModal();
                    Require(observe.visited && observe.failure.empty(), observe.failure.empty()
                                                                            ? "shows ordinary dialog after preemption"
                                                                            : observe.failure.c_str());
                    preempt_->active = false;
                }
                {
                    wxDialog ordinary(frame, wxID_ANY, _("Save changes?"));
                    ordinary.SetSizerAndFit(ordinary.CreateButtonSizer(wxOK | wxCANCEL));
                    OrdinaryDialog observe(true);
                    ordinary.ShowModal();
                    Require(observe.visited && observe.failure.empty(),
                            observe.failure.empty() ? "ordinary dialog survives nested native message cancellation"
                                                    : observe.failure.c_str());
                }
                {
                    OpenWithDialog programs;
                    const int openWith = Menu(*frame, "&Tools", "O&pen Document With...");
                    Require(openWith != wxNOT_FOUND, "public Open Document With command exists");
                    NativeSearch::Command(frame, openWith);
                    Require(programs.visited && programs.failure.empty(),
                            programs.failure.empty() ? "opens the actual program list" : programs.failure.c_str());
                }
                const int command = Menu(*frame, "&File", "&More...\tF9");
                Require(command != wxNOT_FOUND, "public File Encoding More command exists");
                {
                    EncodingDialog dialog;
                    NativeSearch::Command(frame, command);
                    Require(dialog.visited, "public command shows the actual native encoding dialog");
                    Require(dialog.failure.empty(), dialog.failure.c_str());
                }
                {
                    DefaultEncodingDialog outer;
                    EncodingDialog nested(true, _("Select Encoding"), "Default encoding");
                    const int defaults = Menu(*frame, "&File", "&Default...");
                    Require(defaults != wxNOT_FOUND, "public default-encoding options command exists");
                    NativeSearch::Command(frame, defaults);
                    Require(outer.visited && nested.visited && nested.failure.empty(),
                            nested.failure.empty() ? "opens actual nested default-encoding tree"
                                                   : nested.failure.c_str());
                }
                auto* menus = frame->GetMenuBar();
                const int other = Menu(*frame, "Sett&ings", "&Other Window");
                Require(other != wxNOT_FOUND, "Advanced Settings exposes the original Other Window checkbox");
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(menus->IsChecked(other), "Other Window menu reflects the imported preference");
                NativeSearch::Command(frame, other);
                {
                    EncodingDialog ltr(false);
                    NativeSearch::Command(frame, command);
                    Require(ltr.visited && ltr.failure.empty(),
                            ltr.failure.empty() ? "reopens encoding tree" : ltr.failure.c_str());
                }
                frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
                Require(!menus->IsChecked(other),
                        "Other Window toggles independently for subsequently created controls");
                {
                    SaveQuestion question(false);
                    NativeSearch::Command(frame, wxID_NEW);
                    Require(question.visited && question.failure.empty(), question.failure.empty()
                                                                              ? "opens native LTR question after toggle"
                                                                              : question.failure.c_str());
                }
                const int save = Menu(*frame, "Sett&ings", "Save Settings &Now");
                Require(save != wxNOT_FOUND, "the public explicit settings save command exists");
                NativeSearch::Command(frame, save);
                const auto saved = TestFiles::Bytes(TestFiles::Utf8Path(settings_->Path().utf8_string()));
                const wxString ini(saved.data(), wxMBConvUTF16LE(), saved.size());
                Require(!ini.Contains("WindowLayoutRTL="),
                        "Save Settings Now removes the original false-default field even with exit saving disabled");
                NativeSearch::Command(frame, other);
                {
                    EncodingDialog scheme(true, _("Select Scheme"), "Syntax schemes", "P", _("Python Script"));
                    const int syntax = Menu(*frame, "Sche&me", "&Syntax Scheme...\tF12");
                    Require(syntax != wxNOT_FOUND, "public Syntax Scheme chooser exists");
                    NativeSearch::Command(frame, syntax);
                    Require(scheme.visited && scheme.failure.empty(),
                            scheme.failure.empty() ? "shows the actual scheme tree" : scheme.failure.c_str());
                }
                {
                    EncodingDialog styles(true, _("Customize Schemes - Default Theme"), "Scheme styles",
                                          _("Global Styles"), _("Default Code Style"));
                    const int customize = Menu(*frame, "Sche&me", "&Customize Schemes...\tCtrl+F12");
                    Require(customize != wxNOT_FOUND, "public Customize Schemes chooser exists");
                    NativeSearch::Command(frame, customize);
                    Require(styles.visited && styles.failure.empty(),
                            styles.failure.empty() ? "shows the actual styles tree" : styles.failure.c_str());
                }
                std::printf("Document after browsing: length=%zu anchor=%lld caret=%lld undo=%lld before=%lld "
                            "encoding=%d before=%d language=%u\n",
                            TestEditor::Text(frame->Editor()).size(),
                            static_cast<long long>(frame->Editor()->Send(Scintilla::Message::GetAnchor)),
                            static_cast<long long>(frame->Editor()->Send(Scintilla::Message::GetCurrentPos)),
                            static_cast<long long>(frame->Editor()->Send(Scintilla::Message::GetUndoActions)),
                            static_cast<long long>(undo), static_cast<int>(frame->DocumentEncoding()),
                            static_cast<int>(encoding), settings_->values.uiLanguage);
                Require(frame->GetLayoutDirection() == wxLayout_LeftToRight &&
                            frame->Editor()->GetLayoutDirection() == wxLayout_LeftToRight &&
                            frame->GetStatusBar()->GetLayoutDirection() == wxLayout_LeftToRight,
                        "Other Window RTL leaves main window, editor and status layout LTR");
                Require(
                    TestEditor::Text(frame->Editor()) == "Latin UTF-8 sample\n" &&
                        frame->Editor()->Send(Scintilla::Message::GetAnchor) == 2 &&
                        frame->Editor()->Send(Scintilla::Message::GetCurrentPos) == 7 &&
                        frame->Editor()->Send(Scintilla::Message::GetUndoActions) == undo &&
                        frame->DocumentEncoding() == encoding && settings_->values.uiLanguage == language,
                    "RTL encoding browsing preserves document text, logical selection, history, encoding and language");
                result_ = 0;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "FAIL: %s\n", error.what());
            }
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result_;
    }

private:
    std::unique_ptr<SettingsStore> settings_;
    std::unique_ptr<PreemptMessage> preempt_;
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(OtherWindowRtlApp);
