#include "file_helpers.h"
#include "native_tree_input.h"
#include "native_paint_helpers.h"
#include "reference_capture/editor_rtl_pango.h"
#include "settings/settings_store.h"
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <SciLexer.h>
#include <wx/menu.h>
#include <memory>

namespace {
void Require(bool value, const char* message) {
    if (!value) throw TestEditor::Failure(message);
}
wxMenuItem* Find(wxMenu& menu, const char* label) {
    for (auto* item : menu.GetMenuItems())
        if (item->GetItemLabelText() == label) return item;
    return nullptr;
}
wxString Click(GtkWidget* item) {
    auto* popup = gtk_widget_get_toplevel(item);
    int x = 0, y = 0, rootX = 0, rootY = 0;
    Require(gtk_widget_translate_coordinates(item, popup, gtk_widget_get_allocated_width(item) / 2,
                                             gtk_widget_get_allocated_height(item) / 2, &x, &y),
            "mapped native menu item has pointer coordinates");
    gdk_window_get_origin(gtk_widget_get_window(popup), &rootX, &rootY);
    const int scale = gtk_widget_get_scale_factor(item);
    std::printf("native pointer item=%s at %d,%d\n", gtk_menu_item_get_label(GTK_MENU_ITEM(item)), rootX + x,
                rootY + y);
    return wxString::Format("click:%d,%d,1", (rootX + x) * scale, (rootY + y) * scale);
}
// GTK runs native menus in a nested event loop. Continue real keyboard input
// from the timer while the opening shortcut waits for its native release.
class DirectionMenu final : public wxTimer {
public:
    DirectionMenu(EditorFrame& frame, wxMenu& settings, std::string_view target = "Right to Left")
        : frame_(frame), settings_(settings), target_(target) {
        advanced_ = Find(settings_, "Advanced Settings");
        Require(advanced_ && advanced_->GetSubMenu(), "native Settings retains Advanced Settings");
        ObserveKeys(settings_.m_menu);
        ObserveKeys(advanced_->GetSubMenu()->m_menu);
        Require(wxGetEnv("WXNOTEPAD_CLIPBOARD_PRIVATE_FOCUS", &driver_), "native menu requires private display driver");
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        frame_.Bind(wxEVT_MENU, &DirectionMenu::Command, this);
        Start(10);
    }
    ~DirectionMenu() override {
        Stop();
        frame_.Unbind(wxEVT_MENU, &DirectionMenu::Command, this);
        for (const auto& [widget, connection] : keyConnections_)
            g_signal_handler_disconnect(widget, connection);
    }
    void Wait() {
        while (!complete) {
            wxYield();
            wxMilliSleep(10);
        }
    }
    void Notify() override {
        try {
            Advance();
        } catch (const std::exception& error) {
            failure = error.what();
            step_ = Step::CloseAdvanced;
        }
    }
    void Advance() {
        if (waitingKey_ && !keyObserved_ && std::chrono::steady_clock::now() < deadline_) return;
        waitingKey_ = 0;
        wxString pending;
        wxFFile file(driver_, "rb");
        if (!file.IsOpened() || !file.ReadAll(&pending) || !pending.empty()) return;
        if (std::chrono::steady_clock::now() >= deadline_ && failure.empty() &&
            (step_ < Step::CloseAdvanced || (step_ == Step::Selected && !activated_))) {
            failure = "real pointer must open the native paragraph direction choices";
            step_ = Step::CloseAdvanced;
        }
        if (step_ == Step::Settings && gtk_widget_get_mapped(settings_.m_menu)) {
            if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(settings_.m_menu)) &&
                !SelectWithKeys(settings_, *advanced_))
                return;
            std::puts("native Settings mapped; selecting Advanced Settings");
            step_ = Step::Advanced;
            Send(GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(settings_.m_menu)) ? wxString("key:Right")
                                                                                  : Click(advanced_->GetMenuItem()));
        } else if (step_ == Step::Advanced && gtk_widget_get_mapped(advanced_->GetSubMenu()->m_menu)) {
            std::puts("native Advanced Settings mapped; inspecting direction entry");
            direction_ = Find(*advanced_->GetSubMenu(), "Bidirectional");
            if (!direction_ || !direction_->GetSubMenu()) {
                failure = "public Advanced Settings offers Pango None/LTR/RTL direction choices";
                step_ = Step::CloseAdvanced;
            } else {
                if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(settings_.m_menu)) &&
                    !SelectWithKeys(*advanced_->GetSubMenu(), *direction_))
                    return;
                ObserveKeys(direction_->GetSubMenu()->m_menu);
                const bool wayland = GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(settings_.m_menu));
                step_ = wayland ? Step::Direction : Step::OpenDirection;
                Send(wayland ? wxString("key:Right") : Click(direction_->GetMenuItem()));
            }
        } else if (step_ == Step::OpenDirection) {
            step_ = Step::Direction;
            if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(settings_.m_menu)) ||
                !gtk_widget_get_mapped(direction_->GetSubMenu()->m_menu))
                Send("key:Right");
        } else if (step_ == Step::Direction && gtk_widget_get_mapped(direction_->GetSubMenu()->m_menu)) {
            auto* item = Find(*direction_->GetSubMenu(), target_.c_str());
            Require(item && item->IsEnabled(), "actual requested direction choice is available");
            command_ = item->GetId();
            if (GDK_IS_X11_DISPLAY(gtk_widget_get_display(settings_.m_menu))) {
                step_ = Step::Selected;
                std::printf("native %s leaf clicked\n", target_.c_str());
                Send(Click(item->GetMenuItem()));
            } else {
                // Wayland popup surfaces do not expose global pointer origins.
                step_ = Step::ConfirmDirection;
                Send("key:Down");
                ++directionSteps_;
            }
        } else if (step_ == Step::ConfirmDirection) {
            auto* item = Find(*direction_->GetSubMenu(), target_.c_str());
            if (gtk_menu_shell_get_selected_item(GTK_MENU_SHELL(direction_->GetSubMenu()->m_menu)) !=
                item->GetMenuItem()) {
                constexpr int DirectionChoiceCount = 3;
                Require(directionSteps_ < DirectionChoiceCount,
                        "native arrows select the requested item within the three direction choices");
                ++directionSteps_;
                Send("key:Down");
                return;
            }
            std::printf("native %s leaf selected by Return\n", target_.c_str());
            step_ = Step::Selected;
            Send("key:Return");
        } else if (step_ == Step::CloseAdvanced) {
            step_ = Step::CloseDirection;
            Send("key:Escape");
        } else if (step_ == Step::CloseDirection) {
            step_ = Step::CloseSettings;
            Send("key:Escape");
        } else if (step_ == Step::CloseSettings) {
            step_ = Step::Selected;
            Send("key:Escape");
        } else if (step_ == Step::Selected && (activated_ || !failure.empty()) &&
                   !gtk_widget_get_mapped(settings_.m_menu) &&
                   !gtk_widget_get_mapped(advanced_->GetSubMenu()->m_menu) &&
                   (!direction_ || !gtk_widget_get_mapped(direction_->GetSubMenu()->m_menu))) {
            Stop();
            complete = true;
        }
    }
    bool complete = false;
    std::string failure;

private:
    bool SelectWithKeys(wxMenu& menu, wxMenuItem& item) {
        if (gtk_menu_shell_get_selected_item(GTK_MENU_SHELL(menu.m_menu)) == item.GetMenuItem()) {
            menuSteps_ = 0;
            return true;
        }
        Require(menuSteps_ < menu.GetMenuItemCount(), "native arrows reach the requested submenu item");
        ++menuSteps_;
        Send("key:Down");
        return false;
    }
    void Command(wxCommandEvent& event) {
        if (event.GetId() == command_) {
            activated_ = true;
            std::printf("actual native %s menu command dispatched\n", target_.c_str());
        }
        event.Skip();
    }
    enum class Step {
        Settings,
        Advanced,
        OpenDirection,
        Direction,
        ConfirmDirection,
        CloseAdvanced,
        CloseDirection,
        CloseSettings,
        Selected
    };
    void Send(const wxString& request) {
        // Each native gesture retains its three-second budget; CTest still
        // bounds the complete menu/edit workflow with its original deadline.
        deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        if (request == "key:Right" || request == "key:Down") {
            waitingKey_ = request == "key:Right" ? GDK_KEY_Right : GDK_KEY_Down;
            keyObserved_ = false;
        }
        wxFFile output(driver_ + ".tmp", "wb");
        Require(output.IsOpened() && output.Write(request), "write owned native menu gesture");
        output.Close();
        Require(wxRenameFile(driver_ + ".tmp", driver_, true), "publish owned native menu gesture");
    }
    void ObserveKeys(GtkWidget* widget) {
        const auto connection = g_signal_connect(
            widget, "key-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventKey* event, gpointer owner) -> gboolean {
                auto& self = *static_cast<DirectionMenu*>(owner);
                if (event->keyval == self.waitingKey_) self.keyObserved_ = true;
                return FALSE;
            }),
            this);
        keyConnections_.emplace_back(widget, connection);
    }
    EditorFrame& frame_;
    wxMenu& settings_;
    std::string target_;
    wxMenuItem* advanced_ = nullptr;
    wxMenuItem* direction_ = nullptr;
    wxString driver_;
    std::chrono::steady_clock::time_point deadline_;
    Step step_ = Step::Settings;
    int directionSteps_ = 0;
    size_t menuSteps_ = 0;
    int command_ = wxID_NONE;
    bool activated_ = false;
    guint waitingKey_ = 0;
    bool keyObserved_ = false;
    std::vector<std::pair<GtkWidget*, gulong>> keyConnections_;
};
class HorizontalGesture final : public wxEvtHandler {
public:
    explicit HorizontalGesture(EditorControl& editor) : editor_(editor) {
        auto* widget = GTK_WIDGET(editor.GetHandle());
        Require(GTK_IS_SCROLLED_WINDOW(widget), "owned editor has its actual native scrollbar container");
        range_ = GTK_RANGE(gtk_scrolled_window_get_hscrollbar(GTK_SCROLLED_WINDOW(widget)));
        Require(range_, "owned editor has an actual native horizontal scrollbar");
        adjustment_ = gtk_range_get_adjustment(range_);
        Require(gtk_widget_get_mapped(GTK_WIDGET(range_)), "owned native horizontal scrollbar is mapped");
        NativeTreeInput::Wait(
            [&] {
                int start = 0, end = 0;
                GdkRectangle rectangle{};
                gtk_range_get_slider_range(range_, &start, &end);
                gtk_range_get_range_rect(range_, &rectangle);
                return start < end && end - start < rectangle.width;
            },
            "native scrollbar layout reflects its configured adjustment before input");
        signal_ = g_signal_connect(adjustment_, "value-changed", G_CALLBACK(+[](GtkAdjustment*, gpointer owner) {
                                       ++static_cast<HorizontalGesture*>(owner)->nativeChanges_;
                                   }),
                                   this);
        editor_.Bind(wxEVT_SCROLLWIN_THUMBTRACK, &HorizontalGesture::Scroll, this);
        editor_.Bind(wxEVT_SCROLLWIN_THUMBRELEASE, &HorizontalGesture::Scroll, this);
    }
    ~HorizontalGesture() override {
        editor_.Unbind(wxEVT_SCROLLWIN_THUMBTRACK, &HorizontalGesture::Scroll, this);
        editor_.Unbind(wxEVT_SCROLLWIN_THUMBRELEASE, &HorizontalGesture::Scroll, this);
        g_signal_handler_disconnect(adjustment_, signal_);
    }
    double Position() const { return gtk_adjustment_get_value(adjustment_) - gtk_adjustment_get_lower(adjustment_); }
    double Maximum() const {
        return gtk_adjustment_get_upper(adjustment_) - gtk_adjustment_get_page_size(adjustment_) -
               gtk_adjustment_get_lower(adjustment_);
    }
    void Drag(bool right) {
        int sliderStart = 0, sliderEnd = 0;
        gtk_range_get_slider_range(range_, &sliderStart, &sliderEnd);
        GdkRectangle rectangle{};
        gtk_range_get_range_rect(range_, &rectangle);
        auto* widget = GTK_WIDGET(range_);
        auto* frame = gtk_widget_get_toplevel(widget);
        int frameX = 0, frameY = 0;
        gdk_window_get_origin(gtk_widget_get_window(frame), &frameX, &frameY);
        int fromLocalX = 0, fromLocalY = 0, toLocalX = 0, toLocalY = 0;
        Require(gtk_widget_translate_coordinates(widget, frame, (sliderStart + sliderEnd) / 2,
                                                 rectangle.y + rectangle.height / 2, &fromLocalX, &fromLocalY) &&
                    gtk_widget_translate_coordinates(widget, frame, rectangle.x + (right ? rectangle.width - 1 : 0),
                                                     rectangle.y + rectangle.height / 2, &toLocalX, &toLocalY),
                "actual native scrollbar geometry translates within its owned presented frame");
        const int fromX = frameX + fromLocalX;
        const int y = frameY + fromLocalY;
        const int toX = frameX + toLocalX;
        Require(y == frameY + toLocalY, "native horizontal gesture stays on the scrollbar row");
        const int scale = gtk_widget_get_scale_factor(widget);
        const auto beforeNative = nativeChanges_;
        const auto beforeScroll = scrollEvents_;
        Require(sliderEnd > sliderStart && rectangle.width > sliderEnd - sliderStart,
                "native scrollbar has a movable thumb within its actual trough");
        std::printf("Native horizontal drag: from=%d,%d to=%d,%d before=%.2f maximum=%.2f\n", fromX, y, toX, y,
                    Position(), Maximum());
        NativeTreeInput::Request(
            wxString::Format("tree-drag:%d,%d,%d,%d", fromX * scale, y * scale, toX * scale, y * scale));
        try {
            NativeTreeInput::Wait(
                [&] {
                    return nativeChanges_ > beforeNative && scrollEvents_ > beforeScroll &&
                           std::abs(Position() - (right ? Maximum() : 0)) <= 1 &&
                           std::abs(static_cast<double>(editor_.Send(Scintilla::Message::GetXOffset)) - Position()) <=
                               1;
                },
                "actual native thumb drag updates both GTK adjustment and editor scroll callback");
        } catch (...) {
            std::printf("Native horizontal drag failure: position=%.2f maximum=%.2f offset=%lld nativeChanges=%u..%u "
                        "scrollEvents=%u..%u\n",
                        Position(), Maximum(), static_cast<long long>(editor_.Send(Scintilla::Message::GetXOffset)),
                        beforeNative, nativeChanges_, beforeScroll, scrollEvents_);
            throw;
        }
        NativePaint::Complete(&editor_);
    }

private:
    void Scroll(wxScrollWinEvent& event) {
        if (event.GetOrientation() == wxHORIZONTAL) ++scrollEvents_;
        event.Skip();
    }
    EditorControl& editor_;
    GtkRange* range_ = nullptr;
    GtkAdjustment* adjustment_ = nullptr;
    gulong signal_ = 0;
    unsigned nativeChanges_ = 0;
    unsigned scrollEvents_ = 0;
};
void CompatibilityGeometry(EditorFrame& frame, std::string_view sample) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    constexpr int ViewportPixels = 150;
    constexpr int RasterTolerancePixels = 1;
    int textLeft = static_cast<int>(editor->Send(GetMarginLeft));
    constexpr int MarginCount = 5;
    NativePaint::Complete(editor);
    constexpr int CompatibilityCaretSlopPixels = 0;
    editor->Send(SetXCaretPolicy,
                 std::to_underlying(Scintilla::CaretPolicy::Slop) | std::to_underlying(Scintilla::CaretPolicy::Even),
                 CompatibilityCaretSlopPixels);
    for (int margin = 0; margin < MarginCount; ++margin)
        textLeft += static_cast<int>(editor->Send(GetMarginWidthN, margin));
    editor->Send(SetMarginRight, 0, editor->GetClientSize().x - textLeft - ViewportPixels);
    const auto ltr = PangoReference::Compatibility(sample, ViewportPixels, PANGO_DIRECTION_LTR);
    const auto rtl = PangoReference::Compatibility(sample, ViewportPixels, PANGO_DIRECTION_RTL);
    Require(editor->Send(TextHeight, 0) == ltr.height && ltr.height == rtl.height &&
                editor->Send(GetCaretPeriod) == 0 && editor->Send(GetBidirectional) == 0 &&
                editor->Send(GetWrapMode) == 0,
            "compatibility starts in legacy None with fixed native font metrics and a steady caret");
    const auto text = [&] {
        const auto length = static_cast<size_t>(editor->Send(GetLength));
        std::string value(length + 1, '\0');
        editor->Send(GetText, value.size(), reinterpret_cast<intptr_t>(value.data()));
        value.resize(length);
        return value;
    };
    const auto home = [&] {
        NativeTreeInput::Request("key:ctrl+Home");
        NativeTreeInput::Wait([&] { return editor->Send(GetCurrentPos) == 0 && editor->Send(GetSelectionEmpty); },
                              "actual Ctrl+Home settles the compatibility caret at logical zero");
        NativePaint::Complete(editor);
    };
    const auto history = [&] {
        Require(text() == sample && !editor->Send(GetModify) && !editor->Send(CanUndo) && editor->Send(CanRedo),
                "direction changes preserve exact text, save point and the seeded redo transaction");
        Require(editor->GetLayoutDirection() == wxLayout_LeftToRight &&
                    gtk_widget_get_direction(GTK_WIDGET(editor->GetHandle())) == GTK_TEXT_DIR_LTR,
                "core direction modes do not add a native widget viewport mirror");
    };
    const auto copy = [&](int characters, std::string_view expected) {
        for (int character = 0; character < characters; ++character) {
            bool released = false;
            NativeKeys::KeyReleaseObserver observer(WXK_RIGHT, released, nullptr, editor);
            NativeTreeInput::Request("key:shift+Right");
            NativeTreeInput::Wait([&] { return released; }, "native compatibility selection arrow releases");
        }
        NativeKeys::Shortcut(&frame, 'C', true);
        auto* data = gtk_clipboard_wait_for_contents(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                                                     gdk_atom_intern_static_string("UTF8_STRING"));
        Require(data, "native compatibility Copy publishes UTF-8 text");
        const int length = gtk_selection_data_get_length(data);
        std::string actual;
        if (length > 0) actual.assign(reinterpret_cast<const char*>(gtk_selection_data_get_data(data)), length);
        gtk_selection_data_free(data);
        Require(actual == expected, "direction mode preserves the fixed logical native Copy slice");
    };
    const auto direction = [&](std::string_view label, Scintilla::Bidirectional mode) {
        auto* settings = frame.GetMenuBar()->GetMenu(5);
        auto* owner = settings->m_owner;
        int x = 0, y = 0;
        Require(gtk_widget_translate_coordinates(owner, GTK_WIDGET(frame.GetHandle()),
                                                 gtk_widget_get_allocated_width(owner) / 2,
                                                 gtk_widget_get_allocated_height(owner) / 2, &x, &y),
                "native compatibility Settings label has real pointer coordinates");
        int rootX = 0, rootY = 0;
        gdk_window_get_origin(gtk_widget_get_window(GTK_WIDGET(frame.GetHandle())), &rootX, &rootY);
        const int scale = gtk_widget_get_scale_factor(owner);
        DirectionMenu menu(frame, *settings, label);
        NativeTreeInput::Request(wxString::Format("click:%d,%d,1", (rootX + x) * scale, (rootY + y) * scale));
        menu.Wait();
        Require(menu.failure.empty(), menu.failure.c_str());
        Require(editor->Send(GetBidirectional) == std::to_underlying(mode),
                "actual direction menu command selects the requested core mode");
        NativePaint::Complete(editor);
        history();
    };
    wxString compatibilityFocusFile;
    NativeKeys::FocusEditor(&frame, "wxnotepad", compatibilityFocusFile);
    NativeTreeInput::Request("key:ctrl+End");
    NativeTreeInput::Wait([&] { return editor->Send(GetCurrentPos) == static_cast<intptr_t>(sample.size()); },
                          "native End establishes the fixed compatibility history insertion point");
    NativeTreeInput::Request("key:x");
    NativeTreeInput::Wait([&] { return text() == std::string(sample) + "x"; },
                          "actual native typing creates the compatibility history transaction");
    NativeKeys::Shortcut(&frame, 'Z', true);
    NativeTreeInput::Wait([&] { return text() == sample && editor->Send(CanRedo); },
                          "actual native Undo preserves the redo transaction across mode changes");
    home();
    history();
    copy(3, "אבג");
    home();
    Require(editor->Send(GetXOffset) == 0 && editor->Send(PointXFromPosition, 0, 0) == textLeft,
            "initial None retains the pinned legacy position-zero left-edge contract");
    const auto beforeNone = NativePaint::Read(editor, wxRect(textLeft, 0, ViewportPixels, ltr.height));
    const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
    const auto nativeMode = [&](const PangoReference::CompatibilityLine& reference, const char* label) {
        const int offset = static_cast<int>(editor->Send(GetXOffset));
        const auto pixels = NativePaint::Read(editor, wxRect(textLeft, 0, ViewportPixels, reference.height));
        std::vector<bool> actual(ViewportPixels);
        for (int y = 0; y < reference.height; ++y)
            for (int x = 0; x < ViewportPixels; ++x) {
                const auto& colour = pixels[y * ViewportPixels + x];
                if (colour.Red() < 128 && colour.Green() < 128 && colour.Blue() < 128) actual[x] = true;
            }
        int expected = 0, matched = 0;
        for (int x = 0; x < ViewportPixels; ++x) {
            const int documentX = x + offset;
            if (documentX < 0 || documentX >= ViewportPixels || !reference.shape.inkColumns[documentX]) continue;
            ++expected;
            for (int candidate = std::max(0, x - RasterTolerancePixels);
                 candidate <= std::min(ViewportPixels - 1, x + RasterTolerancePixels); ++candidate)
                if (actual[candidate]) {
                    ++matched;
                    break;
                }
        }
        const auto leading = editor->Send(PointXFromPosition, 0, 0);
        std::printf("Native compatibility %s: ink=%d/%d width=%.2f offset=%d leading=%lld expectedLeading=%.2f "
                    "pinnedShortcut=%d\n",
                    label, matched, expected, reference.width, offset, static_cast<long long>(leading),
                    textLeft + reference.shape.first - offset, textLeft - offset);
        Require(expected > 0 && matched * 10 >= expected * 9 &&
                    std::abs(static_cast<double>(leading) - textLeft - reference.shape.first + offset) <=
                        RasterTolerancePixels,
                "nonzero direction paint and leading caret agree with the independent forced native paragraph");
        if (editor->Send(GetBidirectional) == std::to_underlying(Scintilla::Bidirectional::L2R))
            Require(
                reference.shape.first > RasterTolerancePixels && leading > textLeft - offset + RasterTolerancePixels,
                "first RTL character in LTR mode uses native leading geometry rather than the pinned zero shortcut");
        const auto click = [&](double x, size_t position) {
            const int currentOffset = static_cast<int>(editor->Send(GetXOffset));
            const auto point =
                editor->ClientToScreen(wxPoint(textLeft + static_cast<int>(x) - currentOffset, reference.height / 2));
            NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
            try {
                NativeTreeInput::Wait(
                    [&] {
                        return editor->Send(GetCurrentPos) == static_cast<intptr_t>(position) &&
                               editor->Send(GetAnchor) == static_cast<intptr_t>(position);
                    },
                    "actual nonzero-mode pointer reaches its independent native byte boundary");
            } catch (...) {
                std::printf("Native compatibility %s click failure: nativeX=%.2f offset=%d screen=%d,%d expected=%zu "
                            "actual=%lld anchor=%lld focus=%d\n",
                            label, x, currentOffset, point.x, point.y, position,
                            static_cast<long long>(editor->Send(GetCurrentPos)),
                            static_cast<long long>(editor->Send(GetAnchor)), editor->HasFocus());
                throw;
            }
        };
        for (const auto hit : reference.shape.hits) {
            click(reference.shape.resetX, 18);
            click(hit.x, hit.position);
            const auto caret = editor->Send(PointXFromPosition, 0, static_cast<intptr_t>(hit.position));
            const auto caretOffset = editor->Send(GetXOffset);
            Require(std::abs(static_cast<double>(caret) - textLeft - hit.caretX + static_cast<double>(caretOffset)) <=
                            RasterTolerancePixels &&
                        editor->Send(PointYFromPosition, 0, static_cast<intptr_t>(hit.position)) == 0,
                    "actual Hebrew, joined-Arabic and Latin cluster carets retain independent native geometry");
        }
        click(reference.shape.resetX, 18);
        click(reference.copyX, 16);
        copy(3, "abc");
        history();
        home();
    };
    direction("Left to Right", Scintilla::Bidirectional::L2R);
    nativeMode(ltr, "LTR");
    direction("Right to Left", Scintilla::Bidirectional::R2L);
    nativeMode(rtl, "RTL");
    direction("None", Scintilla::Bidirectional::Disabled);
    home();
    copy(3, "אבג");
    home();
    history();
    Require(editor->Send(GetXOffset) == 0 && editor->Send(PointXFromPosition, 0, 0) == textLeft,
            "returning to None restores the legacy public left-edge caret contract");
    const auto afterNone = NativePaint::Read(editor, wxRect(textLeft, 0, ViewportPixels, ltr.height));
    Require(beforeNone == afterNone,
            "initial and final steady-caret None paint is identical without leaked native layout state");
    NativeKeys::Shortcut(&frame, 'Y', true);
    NativeTreeInput::Wait([&] { return text() == std::string(sample) + "x"; },
                          "native Redo after mode switching applies the original history transaction");
    NativeKeys::Shortcut(&frame, 'S', true);
    const auto path = TestFiles::Utf8Path(frame.DocumentPath().utf8_string());
    Require(TestFiles::Bytes(path) == std::string(sample) + "x", "native Redo and Save retain independent UTF-8 bytes");
    NativeKeys::Shortcut(&frame, 'Z', true);
    NativeKeys::Shortcut(&frame, 'S', true);
    Require(TestFiles::Bytes(path) == sample, "native Undo and Save restore the original compatibility source bytes");
}
void NulGeometry(EditorFrame& frame, std::string_view sample) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    constexpr int ViewportPixels = 150;
    constexpr int RasterTolerancePixels = 1;
    constexpr int RepresentationByte = 10;
    const auto controlStyle = std::to_underlying(Scintilla::StylesCommon::ControlChar);
    const auto defaultStyle = std::to_underlying(Scintilla::StylesCommon::Default);
    NativePaint::Complete(editor);
    int textLeft = static_cast<int>(editor->Send(GetMarginLeft));
    constexpr int MarginCount = 5;
    for (int margin = 0; margin < MarginCount; ++margin)
        textLeft += static_cast<int>(editor->Send(GetMarginWidthN, margin));
    editor->Send(SetMarginRight, 0, editor->GetClientSize().x - textLeft - ViewportPixels);
    const auto reference = PangoReference::Nul(ViewportPixels);
    Require(editor->Send(TextHeight, 0) == reference.height && editor->Send(GetExtraAscent) == 0 &&
                editor->Send(GetExtraDescent) == 0 && editor->Send(GetWrapMode) == 0 &&
                editor->Send(StyleGetBack, controlStyle) == 0 && editor->Send(StyleGetBack, defaultStyle) == 0xffffff &&
                editor->Send(StyleGetSizeFractional, controlStyle) == 1200 && editor->Send(GetControlCharSymbol) == 0,
            "public NUL inputs retain native font metrics, white main background and black control blob");
    NativePaint::Complete(editor);
    const auto pixels = NativePaint::Read(editor, wxRect(textLeft, 0, ViewportPixels, reference.height));
    const auto matchingMask = [&](const std::vector<bool>& mask, bool white) {
        int expected = 0, matched = 0;
        constexpr int DarkThreshold = 55;
        constexpr int LightThreshold = 200;
        for (int y = 0; y < reference.height; ++y)
            for (int x = 0; x < ViewportPixels; ++x) {
                if (!mask[y * ViewportPixels + x]) continue;
                ++expected;
                bool found = false;
                for (int yy = std::max(0, y - RasterTolerancePixels);
                     yy <= std::min(reference.height - 1, y + RasterTolerancePixels); ++yy)
                    for (int xx = std::max(0, x - RasterTolerancePixels);
                         xx <= std::min(ViewportPixels - 1, x + RasterTolerancePixels); ++xx) {
                        const auto& colour = pixels[yy * ViewportPixels + xx];
                        found |= white ? colour.Red() > LightThreshold && colour.Green() > LightThreshold &&
                                             colour.Blue() > LightThreshold
                                       : colour.Red() < DarkThreshold && colour.Green() < DarkThreshold &&
                                             colour.Blue() < DarkThreshold;
                    }
                matched += found;
            }
        std::printf("Native NUL %s pixels: matched=%d expected=%d box=%.2f..%.2f baseline=%.2f height=%d\n",
                    white ? "label" : "black-box", matched, expected, reference.box.left, reference.box.right,
                    reference.baseline, reference.height);
        Require(expected > 0 && matched * 10 >= expected * 9,
                white ? "visible NUL label matches independent two-dimensional native glyph ink"
                      : "visible NUL black blob matches the independently measured representation width");
    };
    matchingMask(reference.blackBox, false);
    matchingMask(reference.whiteLabel, true);
    std::vector<bool> actualColumns(ViewportPixels);
    for (int y = 0; y < reference.height; ++y)
        for (int x = 0; x < ViewportPixels; ++x) {
            const auto& colour = pixels[y * ViewportPixels + x];
            if (colour.Red() < 128 && colour.Green() < 128 && colour.Blue() < 128) actualColumns[x] = true;
        }
    int expectedColumns = 0, matchedColumns = 0;
    for (int x = 0; x < ViewportPixels; ++x) {
        if (!reference.shape.inkColumns[x]) continue;
        ++expectedColumns;
        for (int xx = std::max(0, x - RasterTolerancePixels);
             xx <= std::min(ViewportPixels - 1, x + RasterTolerancePixels); ++xx)
            if (actualColumns[xx]) {
                ++matchedColumns;
                break;
            }
    }
    Require(expectedColumns > 0 && matchedColumns * 10 >= expectedColumns * 9,
            "mixed native text retains independent positions around the visible NUL representation");
    const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
    const auto click = [&](double x, size_t expected) {
        const auto point = editor->ClientToScreen(wxPoint(textLeft + static_cast<int>(x), reference.height / 2));
        NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
        NativeTreeInput::Wait(
            [&] {
                return editor->Send(GetCurrentPos) == static_cast<intptr_t>(expected) &&
                       editor->Send(GetAnchor) == static_cast<intptr_t>(expected);
            },
            "real representation pointer hits its independent source-byte boundary");
    };
    for (const auto hit : reference.shape.hits) {
        click(reference.shape.resetX, 2);
        click(hit.x, hit.position);
        const auto x = editor->Send(PointXFromPosition, 0, static_cast<intptr_t>(hit.position));
        std::printf("Native NUL hit: x=%.2f byte=%zu caret=%lld expectedCaret=%.2f\n", hit.x, hit.position,
                    static_cast<long long>(x), textLeft + hit.caretX);
        Require(std::abs(static_cast<double>(x) - textLeft - hit.caretX) <= RasterTolerancePixels &&
                    editor->Send(PointYFromPosition, 0, static_cast<intptr_t>(hit.position)) == 0,
                "NUL representation caret follows the native one-byte placeholder mapping");
    }
    constexpr intptr_t SelectionGreen = 0xff00ff00;
    editor->Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionBack), SelectionGreen);
    editor->Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionText), 0xff000000);
    editor->Send(SetSelectionLayer, std::to_underlying(Scintilla::Layer::Base));
    click(reference.shape.resetX, 2);
    constexpr int SelectedCharacters = 7;
    for (int character = 0; character < SelectedCharacters; ++character) {
        bool released = false;
        NativeKeys::KeyReleaseObserver observer(WXK_RIGHT, released, nullptr, editor);
        NativeTreeInput::Request("key:shift+Right");
        NativeTreeInput::Wait([&] { return released; }, "native selection across NUL releases its logical arrow");
    }
    Require(editor->Send(GetAnchor) == 2 && editor->Send(GetCurrentPos) == 12,
            "native cross-NUL logical selection retains its fixed source bytes");
    NativeKeys::Shortcut(&frame, 'C', true);
    auto* copied = gtk_clipboard_wait_for_contents(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                                                   gdk_atom_intern_static_string("UTF8_STRING"));
    Require(copied, "native GTK clipboard publishes the cross-NUL selection");
    const int copiedLength = gtk_selection_data_get_length(copied);
    std::string copiedBytes;
    if (copiedLength > 0)
        copiedBytes.assign(reinterpret_cast<const char*>(gtk_selection_data_get_data(copied)), copiedLength);
    gtk_selection_data_free(copied);
    Require(copiedBytes == "c אבג  ", "normal native Copy uses the original NUL-to-space clipboard contract");
    const auto row = NativePaint::Read(editor, wxRect(textLeft, reference.height - 2, ViewportPixels, 1));
    constexpr int SelectionEdgeTolerancePixels = 2;
    for (int x = SelectionEdgeTolerancePixels; x < ViewportPixels - SelectionEdgeTolerancePixels; ++x) {
        bool selected = false, edge = false;
        for (const auto range : reference.shape.selection) {
            selected |= x > range.left && x < range.right;
            edge |= std::abs(x - range.left) <= SelectionEdgeTolerancePixels ||
                    std::abs(x - range.right) <= SelectionEdgeTolerancePixels;
        }
        if (edge) continue;
        const auto& colour = row[x];
        Require((colour.Red() == 0 && colour.Green() == 255 && colour.Blue() == 0) == selected,
                "native NUL Base selection preserves independent intervals and visual gaps");
    }
    const auto afterNul = std::ranges::find_if(reference.shape.hits,
                                               [](const auto& hit) { return hit.position == RepresentationByte + 1; });
    Require(afterNul != reference.shape.hits.end(), "independent native box hit resolves the byte after NUL");
    click(afterNul->x, RepresentationByte + 1);
    NativeTreeInput::Request("key:x");
    NativeTreeInput::Wait(
        [&] {
            return editor->Send(GetLength) == static_cast<intptr_t>(sample.size() + 1) &&
                   editor->Send(GetCurrentPos) == RepresentationByte + 2;
        },
        "actual native insertion follows the NUL source byte");
    NativeKeys::Shortcut(&frame, 'S', true);
    auto edited = std::string(sample);
    edited.insert(RepresentationByte + 1, 1, 'x');
    const auto path = TestFiles::Utf8Path(frame.DocumentPath().utf8_string());
    Require(TestFiles::Bytes(path) == edited, "native Save preserves the original NUL byte beside inserted text");
    NativeKeys::Shortcut(&frame, 'Z', true);
    NativeTreeInput::Wait([&] { return editor->Send(GetLength) == static_cast<intptr_t>(sample.size()); },
                          "native Undo removes the insertion adjacent to NUL");
    NativeKeys::Shortcut(&frame, 'S', true);
    Require(TestFiles::Bytes(path) == sample, "native Undo and Save restore the independent original NUL bytes");
}
void ScrollingGeometry(EditorFrame& frame, std::string_view sample) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    auto* widget = GTK_WIDGET(editor->GetHandle());
    Require(GTK_IS_SCROLLED_WINDOW(widget) && !gtk_scrolled_window_get_overlay_scrolling(GTK_SCROLLED_WINDOW(widget)),
            "owned scroll fixture uses its prepared traditional native scrollbar");
    NativePaint::Complete(editor);
    constexpr int ViewportPixels = 150;
    constexpr int ScrollEndPaddingPixels = 1;
    constexpr int RasterTolerancePixels = 1;
    int textLeft = static_cast<int>(editor->Send(GetMarginLeft));
    constexpr int MarginCount = 5;
    for (int margin = 0; margin < MarginCount; ++margin)
        textLeft += static_cast<int>(editor->Send(GetMarginWidthN, margin));
    const int rightMargin = editor->GetClientSize().x - textLeft - ViewportPixels;
    Require(rightMargin > 0, "owned horizontal-scroll fixture has room for its fixed text viewport");
    editor->Send(SetMarginRight, 0, rightMargin);
    const int height = static_cast<int>(editor->Send(TextHeight, 0));
    const auto reference = PangoReference::Scrolling(sample, height);
    Require(reference.width > ViewportPixels && reference.clusters.front().left == 0 &&
                reference.clusters.back().right == reference.width,
            "independent native line defines an overflowing visual extent and both endpoints");
    editor->SetAutoShrinkScrollWidth(false);
    editor->Send(SetScrollWidthTracking, 0);
    editor->Send(SetScrollWidth, reference.width);
    NativePaint::Complete(editor);
    std::printf("Native horizontal setup: client=%d left=%d right=%lld viewport=%lld mode=%lld independentWidth=%d "
                "widthInput=%lld tracking=%lld shrink=%d\n",
                editor->GetClientSize().x, textLeft, static_cast<long long>(editor->Send(GetMarginRight)),
                static_cast<long long>(editor->GetClientSize().x - textLeft - editor->Send(GetMarginRight)),
                static_cast<long long>(editor->Send(GetWrapMode)), reference.width,
                static_cast<long long>(editor->Send(GetScrollWidth)),
                static_cast<long long>(editor->Send(GetScrollWidthTracking)), editor->AutoShrinkScrollWidth());
    Require(editor->GetClientSize().x - textLeft - editor->Send(GetMarginRight) == ViewportPixels &&
                editor->Send(GetWrapMode) == 0,
            "public inputs retain the fixed 150-pixel unwrapped viewport");
    HorizontalGesture scroll(*editor);
    Require(std::abs(scroll.Maximum() - (reference.width - ViewportPixels + ScrollEndPaddingPixels)) <= 1,
            "native scrollbar range reflects the independent width configured as input");
    std::printf("Native horizontal input: client=%d left=%d right=%d viewport=%d independentWidth=%d maximum=%.2f\n",
                editor->GetClientSize().x, textLeft, rightMargin, ViewportPixels, reference.width, scroll.Maximum());
    // Exercise the native scrollbar before judging reachability at visual left.
    scroll.Drag(true);
    scroll.Drag(false);
    const auto paint = [&] {
        const int position = static_cast<int>(scroll.Position());
        const auto pixels = NativePaint::Read(editor, wxRect(textLeft, 0, ViewportPixels, height));
        std::vector<bool> actual(ViewportPixels), expected(ViewportPixels);
        for (int x = 0; x < ViewportPixels; ++x) {
            const int documentX = position + x;
            if (documentX >= 0 && documentX < reference.width) expected[x] = reference.shape.inkColumns[documentX];
            for (int y = 0; y < height; ++y) {
                const auto& colour = pixels[y * ViewportPixels + x];
                if (colour.Red() < 128 && colour.Green() < 128 && colour.Blue() < 128) actual[x] = true;
            }
        }
        int expectedCount = 0, matched = 0, actualCount = 0, matchedActual = 0;
        for (int x = 0; x < ViewportPixels; ++x) {
            expectedCount += expected[x];
            actualCount += actual[x];
            for (int candidate = std::max(0, x - RasterTolerancePixels);
                 candidate <= std::min(ViewportPixels - 1, x + RasterTolerancePixels); ++candidate)
                if (expected[x] && actual[candidate]) {
                    ++matched;
                    break;
                }
            for (int candidate = std::max(0, x - RasterTolerancePixels);
                 candidate <= std::min(ViewportPixels - 1, x + RasterTolerancePixels); ++candidate)
                if (actual[x] && expected[candidate]) {
                    ++matchedActual;
                    break;
                }
        }
        std::printf("Native horizontal paint: position=%d expected=%d matched=%d actual=%d matchedActual=%d\n",
                    position, expectedCount, matched, actualCount, matchedActual);
        Require(expectedCount > 0 && matched * 10 >= expectedCount * 9 && actualCount > 0 &&
                    matchedActual * 10 >= actualCount * 9,
                "native scrolled viewport exposes the independently translated document endpoint");
    };
    const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
    const auto click = [&](PangoReference::Hit hit) {
        const auto point =
            editor->ClientToScreen(wxPoint(textLeft + static_cast<int>(hit.x - scroll.Position()), height / 2));
        NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
        NativeTreeInput::Wait([&] { return editor->Send(GetCurrentPos) == static_cast<intptr_t>(hit.position); },
                              "real scrolled cluster click agrees with the independent native byte boundary");
    };
    const auto endpointHits = [&](const PangoReference::ScrollCluster& endpoint) {
        for (const auto hit : endpoint.halves) {
            const auto reset = std::ranges::find_if(reference.clusters, [&](const auto& cluster) {
                return cluster.left >= scroll.Position() + 2 &&
                       cluster.right < scroll.Position() + ViewportPixels - 2 &&
                       std::abs(cluster.halves[0].x - hit.x) > 20;
            });
            Require(reset != reference.clusters.end(), "independent viewport contains a distant reset cluster");
            click(reset->halves[0]);
            click(hit);
            const auto x = editor->Send(PointXFromPosition, 0, static_cast<intptr_t>(hit.position));
            const auto y = editor->Send(PointYFromPosition, 0, static_cast<intptr_t>(hit.position));
            std::printf("Native horizontal caret: position=%.2f byte=%zu x=%lld expected=%.2f y=%lld\n",
                        scroll.Position(), hit.position, static_cast<long long>(x),
                        textLeft + hit.caretX - scroll.Position(), static_cast<long long>(y));
            Require(std::abs(static_cast<double>(x) - textLeft - hit.caretX + scroll.Position()) <=
                            RasterTolerancePixels &&
                        y == 0,
                    "scrolled endpoint caret agrees with independent native coordinates");
        }
    };
    paint();
    endpointHits(reference.clusters.front());
    scroll.Drag(true);
    paint();
    endpointHits(reference.clusters.back());
    const PangoReference::Hit* selectionStart = nullptr;
    for (const auto& cluster : reference.clusters)
        for (const auto& hit : cluster.halves)
            if (hit.position == 2) selectionStart = &hit;
    Require(selectionStart, "independent native oracle identifies logical selection byte two");
    click(*selectionStart);
    constexpr intptr_t SelectionGreen = 0xff00ff00;
    editor->Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionBack), SelectionGreen);
    editor->Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionText), 0xff000000);
    editor->Send(SetSelectionLayer, std::to_underlying(Scintilla::Layer::Base));
    constexpr int SelectedCharacters = 12;
    for (int character = 0; character < SelectedCharacters; ++character) {
        bool released = false;
        NativeKeys::KeyReleaseObserver observer(WXK_RIGHT, released, nullptr, editor);
        NativeTreeInput::Request("key:shift+Right");
        NativeTreeInput::Wait([&] { return released; }, "native scrolled logical selection arrow releases");
    }
    NativeKeys::Shortcut(&frame, 'C', true);
    Require(wxTheClipboard->Open(), "native scrolled logical copy is available");
    wxTextDataObject copied;
    const bool available = wxTheClipboard->GetData(copied);
    wxTheClipboard->Close();
    Require(available && copied.GetText().ToStdString(wxConvUTF8) == "cאבג123 DEFד",
            "horizontal scrolling preserves the fixed logical UTF-8 copy slice");
    const auto selection = [&] {
        const auto row = NativePaint::Read(editor, wxRect(textLeft, height - 2, ViewportPixels, 1));
        int checked = 0;
        for (int x = 2; x < ViewportPixels - 2; ++x) {
            const double documentX = scroll.Position() + x;
            bool edge = false, selected = false;
            for (const auto range : reference.shape.selection) {
                edge |= std::abs(documentX - range.left) <= 2 || std::abs(documentX - range.right) <= 2;
                selected |= documentX > range.left && documentX < range.right;
            }
            if (edge) continue;
            const auto& colour = row[x];
            const bool green = colour.Red() == 0 && colour.Green() == 255 && colour.Blue() == 0;
            Require(green == selected, "native scrolled Base selection retains independent visual ranges and gaps");
            ++checked;
        }
        Require(checked > 0, "independent selection oracle samples the visible scrolled range");
    };
    scroll.Drag(false);
    selection();
    scroll.Drag(true);
    selection();
    NativeKeys::Shortcut(&frame, 'S', true);
    Require(TestFiles::Bytes(TestFiles::Utf8Path(frame.DocumentPath().utf8_string())) == sample,
            "native horizontal scrolling preserves independent exact saved UTF-8 bytes");
}
void WrappedGeometry(EditorFrame& frame, std::string_view sample) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    int textLeft = static_cast<int>(editor->Send(GetMarginLeft));
    constexpr int MarginCount = 5;
    for (int margin = 0; margin < MarginCount; ++margin)
        textLeft += static_cast<int>(editor->Send(GetMarginWidthN, margin));
    const int rightMargin = editor->GetClientSize().x - textLeft - PangoReference::WrappedViewportPixels;
    Require(rightMargin > 0, "native wrap fixture has room for its fixed public text viewport");
    editor->Send(SetMarginRight, 0, rightMargin);
    Require(editor->GetClientSize().x - textLeft - editor->Send(GetMarginRight) ==
                PangoReference::WrappedViewportPixels,
            "public right margin establishes the independent 150-pixel text viewport");
    std::printf("Native wrap viewport: client=%d left=%d right=%d width=%d\n", editor->GetClientSize().x, textLeft,
                rightMargin, PangoReference::WrappedViewportPixels);
    const int height = static_cast<int>(editor->Send(TextHeight, 0));
    const auto reference = PangoReference::Wrapped(sample, height);
    class WrapShortcut final {
    public:
        explicit WrapShortcut(EditorFrame& frame) {
            Require(frame.GetMenuBar()->FindMenuItem("View", "Word Wrap") != wxNOT_FOUND,
                    "actual View menu exposes Word Wrap");
            widget_ = GTK_WIDGET(frame.GetHandle());
            signal_ = g_signal_lookup("key-press-event", GTK_TYPE_WIDGET);
            hook_ = g_signal_add_emission_hook(
                signal_, 0,
                +[](GSignalInvocationHint*, guint count, const GValue* values, gpointer owner) -> gboolean {
                    auto& self = *static_cast<WrapShortcut*>(owner);
                    if (count < 2) return TRUE;
                    auto* widget = GTK_WIDGET(g_value_get_object(&values[0]));
                    const auto* event = static_cast<const GdkEventKey*>(g_value_get_boxed(&values[1]));
                    if (gtk_widget_get_toplevel(widget) == self.widget_ && event &&
                        (event->keyval == GDK_KEY_W || event->keyval == GDK_KEY_w) &&
                        (event->state & GDK_CONTROL_MASK) && (event->state & GDK_SHIFT_MASK))
                        self.key = true;
                    return TRUE;
                },
                this, nullptr);
        }
        ~WrapShortcut() { g_signal_remove_emission_hook(signal_, hook_); }
        bool key = false;

    private:
        GtkWidget* widget_ = nullptr;
        guint signal_ = 0;
        gulong hook_ = 0;
    };
    WrapShortcut wrap(frame);
    Require(editor->Send(GetWrapMode) == 0, "native wrap tracer starts with wrapping off");
    NativeKeys::Shortcut(&frame, 'W', true, false, true);
    std::printf("Native wrap activation: key=%d mode=%lld\n", wrap.key,
                static_cast<long long>(editor->Send(GetWrapMode)));
    NativeTreeInput::Wait(
        [&] { return wrap.key && editor->Send(GetWrapMode) == std::to_underlying(Scintilla::Wrap::Word); },
        "actual native Ctrl+Shift+W enables the configured word wrap mode");
    NativePaint::Complete(editor);
    constexpr int RasterTolerancePixels = 1;
    constexpr int Width = PangoReference::WrappedViewportPixels;
    for (size_t line = 0; line < reference.size(); ++line) {
        const auto pixels = NativePaint::Read(editor, wxRect(textLeft, static_cast<int>(line) * height, Width, height));
        std::vector<bool> actual(Width);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < Width; ++x) {
                const auto& colour = pixels[y * Width + x];
                if (colour.Red() < 128 && colour.Green() < 128 && colour.Blue() < 128) actual[x] = true;
            }
        int expectedColumns = 0, matchedExpected = 0, actualColumns = 0, matchedActual = 0;
        for (int x = 0; x < Width; ++x) {
            expectedColumns += reference[line].inkColumns[x];
            actualColumns += actual[x];
            for (int candidate = std::max(0, x - RasterTolerancePixels);
                 candidate <= std::min(Width - 1, x + RasterTolerancePixels); ++candidate) {
                if (reference[line].inkColumns[x] && actual[candidate]) {
                    ++matchedExpected;
                    break;
                }
            }
            for (int candidate = std::max(0, x - RasterTolerancePixels);
                 candidate <= std::min(Width - 1, x + RasterTolerancePixels); ++candidate) {
                if (actual[x] && reference[line].inkColumns[candidate]) {
                    ++matchedActual;
                    break;
                }
            }
        }
        std::printf("Native wrapped row=%zu fixedSource=%zu..%zu expected=%d matched=%d actual=%d matchedActual=%d\n",
                    line, PangoReference::WrappedSourceBoundaries[line],
                    PangoReference::WrappedSourceBoundaries[line + 1], expectedColumns, matchedExpected, actualColumns,
                    matchedActual);
        Require(expectedColumns > 0 && matchedExpected * 10 >= expectedColumns * 9 && actualColumns > 0 &&
                    matchedActual * 10 >= actualColumns * 9,
                "actual wrapped row matches its independently shaped fixed source subline");
    }
    const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
    for (size_t line = 0; line < reference.size(); ++line) {
        const auto sourceStart = PangoReference::WrappedSourceBoundaries[line];
        for (const auto hit : reference[line].hits) {
            const auto reset = editor->ClientToScreen(
                wxPoint(textLeft + reference[line].resetX, static_cast<int>(line) * height + height / 2));
            NativeTreeInput::Request(wxString::Format("click:%d,%d,1", reset.x * scale, reset.y * scale));
            try {
                NativeTreeInput::Wait(
                    [&] { return editor->Send(GetCurrentPos) == static_cast<intptr_t>(sourceStart + 2); },
                    "native pointer resets between nearby wrapped cluster probes");
            } catch (...) {
                std::printf("Native wrapped reset failure: row=%zu localX=%.2f screen=%d,%d expected=%zu actual=%lld "
                            "anchor=%lld focus=%d caret2=%lld,%lld\n",
                            line, reference[line].resetX, reset.x, reset.y, sourceStart + 2,
                            static_cast<long long>(editor->Send(GetCurrentPos)),
                            static_cast<long long>(editor->Send(GetAnchor)), editor->HasFocus(),
                            static_cast<long long>(editor->Send(PointXFromPosition, 0, sourceStart + 2)),
                            static_cast<long long>(editor->Send(PointYFromPosition, 0, sourceStart + 2)));
                throw;
            }
            const auto point =
                editor->ClientToScreen(wxPoint(textLeft + hit.x, static_cast<int>(line) * height + height / 2));
            NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
            NativeTreeInput::Wait(
                [&] { return editor->Send(GetCurrentPos) == static_cast<intptr_t>(sourceStart + hit.position); },
                "native wrapped first/last cluster half hits the independent UTF-8 boundary");
            const auto position = sourceStart + hit.position;
            const auto x = editor->Send(PointXFromPosition, 0, position);
            const auto y = editor->Send(PointYFromPosition, 0, position);
            std::printf("Native wrapped caret: row=%zu byte=%zu x=%lld expectedX=%.2f y=%lld expectedY=%zu\n", line,
                        position, static_cast<long long>(x), textLeft + hit.caretX, static_cast<long long>(y),
                        line * static_cast<size_t>(height));
            Require(std::abs(static_cast<double>(x) - textLeft - hit.caretX) <= RasterTolerancePixels &&
                        y == static_cast<intptr_t>(line * static_cast<size_t>(height)),
                    "native wrapped caret coordinates agree with the independent source subline");
        }
    }
    NativeTreeInput::Request("key:ctrl+Home");
    NativeTreeInput::Wait([&] { return editor->Send(GetCurrentPos) == 0 && editor->Send(GetSelectionEmpty); },
                          "native Ctrl+Home starts a logical selection across wrapped rows");
    constexpr int SelectedCharacters = 12;
    for (int character = 0; character < SelectedCharacters; ++character) {
        bool released = false;
        NativeKeys::KeyReleaseObserver observer(WXK_RIGHT, released, nullptr, editor);
        NativeTreeInput::Request("key:shift+Right");
        NativeTreeInput::Wait([&] { return released; }, "native cross-wrap selection arrow releases");
    }
    NativeKeys::Shortcut(&frame, 'C', true);
    Require(wxTheClipboard->Open(), "native wrapped selection copy is available");
    wxTextDataObject copied;
    const bool available = wxTheClipboard->GetData(copied);
    wxTheClipboard->Close();
    Require(available && copied.GetText().ToStdString(wxConvUTF8) == "abcאבג123 DE",
            "native cross-wrap Copy preserves its fixed logical UTF-8 slice");
    NativeKeys::Shortcut(&frame, 'S', true);
    Require(TestFiles::Bytes(TestFiles::Utf8Path(frame.DocumentPath().utf8_string())) == sample,
            "native wrapping preserves independent exact saved UTF-8 bytes");
}
void Geometry(EditorFrame& frame, std::string_view sample, bool tabs, bool clusters, bool styled) {
    using enum Scintilla::Message;
    auto* editor = frame.Editor();
    NativePaint::Complete(editor);
    if (styled) {
        editor->Send(Colourise, 0, -1);
        NativePaint::Complete(editor);
        const auto nameLength = editor->Send(StyleGetFont, SCE_C_COMMENT);
        std::string name(static_cast<size_t>(nameLength) + 1, '\0');
        editor->Send(StyleGetFont, SCE_C_COMMENT, reinterpret_cast<intptr_t>(name.data()));
        name.pop_back();
        std::printf("Styled input: at4=%lld font=%s size=%lld weight=%lld\n",
                    static_cast<long long>(editor->Send(GetStyleIndexAt, 4)), name.c_str(),
                    static_cast<long long>(editor->Send(StyleGetSizeFractional, SCE_C_COMMENT)),
                    static_cast<long long>(editor->Send(StyleGetWeight, SCE_C_COMMENT)));
        Require(editor->Send(GetStyleIndexAt, 4) == SCE_C_COMMENT && name == "DejaVu Serif" &&
                    editor->Send(StyleGetSizeFractional, SCE_C_COMMENT) == 1600 &&
                    editor->Send(StyleGetWeight, SCE_C_COMMENT) == std::to_underlying(Scintilla::FontWeight::Bold),
                "public style setup remains applied before comparing native shaped output");
    }
    int textLeft = static_cast<int>(editor->Send(GetMarginLeft));
    constexpr int MarginCount = 5;
    for (int margin = 0; margin < MarginCount; ++margin)
        textLeft += static_cast<int>(editor->Send(GetMarginWidthN, margin));
    const int width = editor->GetClientSize().x - textLeft - static_cast<int>(editor->Send(GetMarginRight));
    const int height = static_cast<int>(editor->Send(TextHeight, 0));
    const auto reference = PangoReference::Shape(sample, width, height, tabs ? 4 : 0, clusters, styled);
    Require(reference.first > reference.hebrew, "independent native RTL reference places Latin after Hebrew");
    const auto pixels = NativePaint::Read(editor, wxRect(textLeft, 0, width, height));
    std::vector<bool> actual(width);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const auto& colour = pixels[y * width + x];
            if (colour.Red() < 128 && colour.Green() < 128 && colour.Blue() < 128) actual[x] = true;
        }
    int expectedColumns = 0, matchedColumns = 0;
    constexpr int RasterTolerancePixels = 1;
    for (int x = 0; x < width; ++x) {
        if (!reference.inkColumns[x]) continue;
        ++expectedColumns;
        for (int candidate = std::max(0, x - RasterTolerancePixels);
             candidate <= std::min(width - 1, x + RasterTolerancePixels); ++candidate)
            if (actual[candidate]) {
                ++matchedColumns;
                break;
            }
    }
    std::printf("Native RTL ink columns: matched=%d expected=%d width=%d first=%.2f Hebrew=%.2f effective=%lld\n",
                matchedColumns, expectedColumns, width, reference.first, reference.hebrew,
                static_cast<long long>(editor->Send(GetBidirectional)));
    std::printf("Native paint diagnostics: actualColumns=%zu lineHeight=%d referenceBaseline=%.2f\n",
                static_cast<size_t>(std::count(actual.begin(), actual.end(), true)), height, reference.baseline);
    Require(expectedColumns > 0 && matchedColumns * 10 >= expectedColumns * 9,
            "native RTL editor paint matches independently shaped right-aligned mixed text");
    if (styled) {
        const int firstInk = static_cast<int>(
            std::find(reference.inkColumns.begin(), reference.inkColumns.end(), true) - reference.inkColumns.begin());
        constexpr int BlankSamplingDivisor = 16;
        Require(firstInk > BlankSamplingDivisor, "independent RTL reference leaves a blank background area");
        const auto& near = pixels[(height - 2) * width + firstInk / BlankSamplingDivisor];
        const auto& middle = pixels[(height - 2) * width + firstInk / 2];
        std::printf("Native blank background: near=%u,%u,%u middle=%u,%u,%u\n", near.Red(), near.Green(), near.Blue(),
                    middle.Red(), middle.Green(), middle.Blue());
        Require(near == middle, "native RTL nontext background is uniform before selecting the styled line");
    }
    for (const auto hit : reference.hits) {
        // Separate nearby half-cluster probes with a distant native click;
        // otherwise GTK turns the second probe into a double-click selection.
        const auto reset = editor->ClientToScreen(wxPoint(textLeft + reference.resetX, height / 2));
        const int resetScale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
        NativeTreeInput::Request(wxString::Format("click:%d,%d,1", reset.x * resetScale, reset.y * resetScale));
        NativeTreeInput::Wait([editor] { return editor->Send(GetCurrentPos) == 2; },
                              "independent Latin glyph resets the native click sequence");
        std::printf("Native cluster target: x=%.2f expectedByte=%zu beforeByte=%lld\n", hit.x, hit.position,
                    static_cast<long long>(editor->Send(GetCurrentPos)));
        const auto point = editor->ClientToScreen(wxPoint(textLeft + hit.x, height / 2));
        const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
        NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
        try {
            NativeTreeInput::Wait(
                [editor, hit] { return editor->Send(GetCurrentPos) == static_cast<intptr_t>(hit.position); },
                "native cluster pointer hit agrees with independent Pango UTF-8 insertion boundary");
        } catch (...) {
            std::printf("Native cluster actualByte=%lld anchor=%lld\n",
                        static_cast<long long>(editor->Send(GetCurrentPos)),
                        static_cast<long long>(editor->Send(GetAnchor)));
            throw;
        }
    }
    const auto point =
        editor->ClientToScreen(wxPoint(textLeft + reference.first + reference.firstCharacterWidth / 4, height / 2));
    const int scale = gtk_widget_get_scale_factor(GTK_WIDGET(editor->GetHandle()));
    NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
    NativeTreeInput::Wait([editor] { return editor->Send(GetCurrentPos) == 0; },
                          "native pointer on independent Latin glyph hits logical byte zero");
    for (int character = 0; character < 3; ++character) {
        bool released = false;
        NativeKeys::KeyReleaseObserver observer(WXK_RIGHT, released, nullptr, editor);
        NativeTreeInput::Request("key:shift+Right");
        NativeTreeInput::Wait([&released] { return released; }, "native Shift+Right release reaches the editor");
    }
    NativeKeys::Shortcut(&frame, 'C', true);
    Require(wxTheClipboard->Open(), "native copied logical text is available");
    wxTextDataObject copied;
    const bool available = wxTheClipboard->GetData(copied);
    wxTheClipboard->Close();
    Require(available && copied.GetText() == "abc", "actual Shift+Right and Copy preserve the logical Latin slice");
    NativeKeys::Shortcut(&frame, 'S', true);
    Require(TestFiles::Bytes(TestFiles::Utf8Path(frame.DocumentPath().utf8_string())) == sample,
            "direction and native selection preserve independently read UTF-8 file bytes");
    if (styled) {
        Require(reference.selection.size() >= 2, "independent logical range has separated visual selection intervals");
        constexpr intptr_t SelectionGreen = 0xff00ff00;
        constexpr intptr_t OpaqueBlack = 0xff000000;
        editor->Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionBack), SelectionGreen);
        editor->Send(SetElementColour, std::to_underlying(Scintilla::Element::SelectionText), OpaqueBlack);
        editor->Send(SetSelectionLayer, std::to_underlying(Scintilla::Layer::Base));
        NativeTreeInput::Request("key:Left");
        NativeTreeInput::Wait([editor] { return editor->Send(GetSelectionEmpty) && editor->Send(GetCurrentPos) == 0; },
                              "native Left clears the prior copy selection before a new pointer gesture");
        const auto start = editor->ClientToScreen(wxPoint(textLeft + reference.resetX, height / 2));
        NativeTreeInput::Request(wxString::Format("click:%d,%d,1", start.x * scale, start.y * scale));
        NativeTreeInput::Wait([editor] { return editor->Send(GetCurrentPos) == 2 && editor->Send(GetAnchor) == 2; },
                              "native pointer starts the cross-direction logical selection");
        for (int character = 0; character < 5; ++character) {
            bool released = false;
            NativeKeys::KeyReleaseObserver observer(WXK_RIGHT, released, nullptr, editor);
            NativeTreeInput::Request("key:shift+Right");
            NativeTreeInput::Wait([&released] { return released; }, "native selection arrow releases");
        }
        NativeKeys::Shortcut(&frame, 'C', true);
        Require(wxTheClipboard->Open(), "native disjoint selection copy is available");
        wxTextDataObject selected;
        const bool copiedSelection = wxTheClipboard->GetData(selected);
        wxTheClipboard->Close();
        std::printf("Native disjoint copy: text=%s anchor=%lld caret=%lld\n", selected.GetText().utf8_str().data(),
                    static_cast<long long>(editor->Send(GetAnchor)),
                    static_cast<long long>(editor->Send(GetCurrentPos)));
        Require(copiedSelection && selected.GetText().ToStdString(wxConvUTF8) == "c /*א",
                "disjoint visual selection copies its logical UTF-8 slice");
        const auto row = NativePaint::Read(editor, wxRect(textLeft, height - 2, width, 1));
        std::printf("Native selection setup: back=%llx layer=%lld focus=%d\n",
                    static_cast<unsigned long long>(
                        editor->Send(GetElementColour, std::to_underlying(Scintilla::Element::SelectionBack))),
                    static_cast<long long>(editor->Send(GetSelectionLayer)), editor->HasFocus());
        for (const auto range : reference.selection) {
            const int center = (range.left + range.right) / 2;
            const auto& colour = row[center];
            std::printf("Native selection range %.2f..%.2f center=%d RGB=%u,%u,%u\n", range.left, range.right, center,
                        colour.Red(), colour.Green(), colour.Blue());
            Require(colour.Red() == 0 && colour.Green() == 255 && colour.Blue() == 0,
                    "native highlight covers each independently shaped visual selection interval");
        }
        const int gap = (reference.selection[0].right + reference.selection[1].left) / 2;
        Require(reference.selection[0].right < reference.selection[1].left,
                "independent logical selection has a real unselected visual gap");
        const auto& colour = row[gap];
        Require(colour.Red() != 0 || colour.Green() != 255 || colour.Blue() != 0,
                "native disjoint selection leaves its independently shaped visual gap unhighlighted");
    }
    if (clusters) {
        NativeTreeInput::Request("key:ctrl+End");
        NativeTreeInput::Wait([editor] { return editor->Send(GetCurrentPos) == editor->Send(GetLength); },
                              "native Ctrl+End places insertion after the complete logical sample");
        NativeKeys::Shortcut(&frame, 'X', false);
        const auto saveBytes = [&frame](std::string_view expected) {
            NativeKeys::Shortcut(&frame, 'S', true);
            NativeTreeInput::Wait(
                [&frame, expected] {
                    return TestFiles::Bytes(TestFiles::Utf8Path(frame.DocumentPath().utf8_string())) == expected;
                },
                "native Save preserves the exact independent UTF-8 insertion/Undo/Redo result");
        };
        saveBytes(std::string(sample) + "x");
        NativeKeys::Shortcut(&frame, 'Z', true);
        saveBytes(sample);
        NativeKeys::Shortcut(&frame, 'Y', true);
        saveBytes(std::string(sample) + "x");
        NativeKeys::Shortcut(&frame, 'Z', true);
        saveBytes(sample);
    }
}
class EditorRtlPangoApp final : public wxApp {
public:
    bool OnInit() override {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        const bool settingsScenario = argc == 3 && argv[1] == "--settings";
        const bool tabs = argc == 2 && argv[1] == "--tabs";
        const bool clusters = argc == 2 && argv[1] == "--clusters";
        const bool styled = argc == 2 && argv[1] == "--styled";
        const bool wrapped = argc == 2 && argv[1] == "--wrap";
        const bool scrolling = argc == 2 && argv[1] == "--horizontal-scroll";
        const bool nul = argc == 2 && argv[1] == "--nul";
        const bool compatibility = argc == 2 && argv[1] == "--compatibility";
        constexpr size_t NulSampleBytes = 15;
        const std::string sample = compatibility                        ? "אבג سلام abc 123"
                                   : nul                                ? std::string("abc אבג\0 123", NulSampleBytes)
                                   : wrapped || scrolling               ? "abcאבג123 DEFדהו456 ghiזחט789"
                                   : styled                             ? "abc /*אבג*/ 123"
                                   : clusters                           ? "abc אבג á 👩‍💻 لا 123"
                                   : tabs                               ? "abc\tאבג 123"
                                   : argc == 2 && argv[1] == "--arabic" ? "abc سلام 123"
                                                                        : "abc אבג 123";
        const auto ini = settingsScenario ? TestFiles::Utf8Path(argv[2].utf8_string())
                                          : TestFiles::TemporaryDirectory() / "Notepad4.ini";
        if (!settingsScenario)
            TestFiles::WriteBytes(
                ini, compatibility
                         ? "[Settings]\nSaveSettings=0\nWordWrap=0\nBidirectional=0\n[Settings2]\nUILanguage=1033\n"
                     : wrapped          ? "[Settings]\nSaveSettings=0\nWordWrap=0\nWordWrapMode=1\n"
                                          "WordWrapIndent=0\nShowWordWrapSymbols=0\n[Settings2]\nUILanguage=1033\n"
                     : scrolling || nul ? "[Settings]\nSaveSettings=0\nWordWrap=0\n[Settings2]\nUILanguage=1033\n"
                                        : "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        auto* frame = new EditorFrame(settings_.get());
        const auto input = ini.parent_path() / (styled ? "mixed.cpp" : "mixed.txt");
        TestFiles::WriteBytes(input, sample);
        if (nul || compatibility)
            Require(frame->Open(TestFiles::Filename(input), FileEncoding::Utf8).status == OpenStatus::Opened,
                    "explicit UTF-8 Open retains the fixed source bytes");
        else
            frame->Open(TestFiles::Filename(input));
        auto fonts = frame->Editor()->Fonts();
        fonts.codeStyle = "font:DejaVu Sans; size:12";
        fonts.textStyle = fonts.codeStyle;
        frame->Editor()->SetFontSettings(fonts);
        ApplyFontSettings(*frame->Editor(), styled ? SyntaxLanguage::Cpp : SyntaxLanguage::PlainText);
        if (nul || compatibility) {
            using enum Scintilla::Message;
            const auto style = std::to_underlying(Scintilla::StylesCommon::Default);
            frame->Editor()->Send(StyleSetFore, style, 0);
            frame->Editor()->Send(StyleSetBack, style, 0xffffff);
            frame->Editor()->Send(StyleSetWeight, style, std::to_underlying(Scintilla::FontWeight::Normal));
        }
        frame->Editor()->Send(Scintilla::Message::StyleClearAll);
        frame->Editor()->Send(Scintilla::Message::SetTabWidth, 4);
        frame->Editor()->Send(Scintilla::Message::SetTabMinimumWidth, 2);
        if (nul) {
            using enum Scintilla::Message;
            const auto style = std::to_underlying(Scintilla::StylesCommon::ControlChar);
            frame->Editor()->Send(StyleSetFont, style, reinterpret_cast<intptr_t>("DejaVu Sans"));
            frame->Editor()->Send(StyleSetSizeFractional, style, 1200);
            frame->Editor()->Send(StyleSetBack, style, 0);
            frame->Editor()->Send(StyleSetFore, style, 0xffffff);
            frame->Editor()->Send(SetControlCharSymbol, 0);
            frame->Editor()->Send(SetExtraAscent, 0);
            frame->Editor()->Send(SetExtraDescent, 0);
        }
        if (compatibility) {
            frame->Editor()->Send(Scintilla::Message::SetExtraAscent, 0);
            frame->Editor()->Send(Scintilla::Message::SetExtraDescent, 0);
            frame->Editor()->Send(Scintilla::Message::SetCaretPeriod, 0);
        }
        if (styled || wrapped || scrolling || nul || compatibility) {
            // Keep the exact selection-colour oracle independent of optional overlays.
            frame->Editor()->SetCurrentLineHighlightMode(LineHighlightMode::None);
            frame->Editor()->Occurrences().SetOptions(0);
        }
        if (styled) {
            using enum Scintilla::Message;
            constexpr int EmphasizedStyle = SCE_C_COMMENT;
            constexpr int EmphasizedSizeHundredths = 1600;
            frame->Editor()->Send(Colourise, 0, -1);
            frame->Editor()->Send(StyleSetFont, EmphasizedStyle, reinterpret_cast<intptr_t>("DejaVu Serif"));
            frame->Editor()->Send(StyleSetSizeFractional, EmphasizedStyle, EmphasizedSizeHundredths);
            frame->Editor()->Send(StyleSetWeight, EmphasizedStyle, std::to_underlying(Scintilla::FontWeight::Bold));
        }
        if (scrolling) {
            auto* window = GTK_SCROLLED_WINDOW(frame->Editor()->GetHandle());
            GtkPolicyType horizontal{}, vertical{};
            gtk_scrolled_window_get_policy(window, &horizontal, &vertical);
            gtk_scrolled_window_set_overlay_scrolling(window, false);
            gtk_scrolled_window_set_policy(window, GTK_POLICY_ALWAYS, vertical);
        }
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, settingsScenario, sample, tabs, clusters, styled, wrapped,
                                              scrolling, nul, compatibility](bool ready) {
            try {
                Require(ready, "editor direction fixture is natively presented");
                auto* widget = GTK_WIDGET(frame->GetHandle());
                if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(widget))) {
                    // Exercise the asynchronous fullscreen transition, then measure
                    // pointer coordinates only after its native allocation is painted.
                    frame->ShowFullScreen(true, wxFULLSCREEN_NOBORDER | wxFULLSCREEN_NOCAPTION);
                    NativePaint::Complete(frame->Editor(), [widget] {
                        auto* native = gtk_widget_get_window(widget);
                        return native && (gdk_window_get_state(native) & GDK_WINDOW_STATE_FULLSCREEN) &&
                               gtk_widget_get_allocated_width(widget) == gdk_window_get_width(native) &&
                               gtk_widget_get_allocated_height(widget) == gdk_window_get_height(native);
                    });
                }
                if (!compatibility) {
                    auto* settings = frame->GetMenuBar()->GetMenu(5);
                    auto* owner = settings->m_owner;
                    int x = 0, y = 0;
                    Require(gtk_widget_translate_coordinates(owner, GTK_WIDGET(frame->GetHandle()),
                                                             gtk_widget_get_allocated_width(owner) / 2,
                                                             gtk_widget_get_allocated_height(owner) / 2, &x, &y),
                            "native Settings label has real pointer coordinates");
                    int rootX = 0, rootY = 0;
                    gdk_window_get_origin(gtk_widget_get_window(GTK_WIDGET(frame->GetHandle())), &rootX, &rootY);
                    const auto point = wxPoint(rootX + x, rootY + y);
                    const int scale = gtk_widget_get_scale_factor(owner);
                    DirectionMenu direction(*frame, *settings);
                    NativeTreeInput::Request(wxString::Format("click:%d,%d,1", point.x * scale, point.y * scale));
                    direction.Wait();
                    Require(direction.failure.empty(), direction.failure.c_str());
                }
                if (compatibility)
                    CompatibilityGeometry(*frame, sample);
                else if (nul)
                    NulGeometry(*frame, sample);
                else if (scrolling)
                    ScrollingGeometry(*frame, sample);
                else if (wrapped)
                    WrappedGeometry(*frame, sample);
                else
                    Geometry(*frame, sample, tabs, clusters, styled);
                if (settingsScenario) {
                    NativeKeys::Shortcut(frame, WXK_F7, false);
                    std::puts("actual F7 Save Settings Now shortcut completed");
                }
                std::puts("PASS: native Pango RTL paint, hit, logical selection, copy and bytes");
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
    int result_ = 1;
};
} // namespace
wxIMPLEMENT_APP(EditorRtlPangoApp);
