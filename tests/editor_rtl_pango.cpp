#include "file_helpers.h"
#include "editor/editor_ids.h"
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
    DirectionMenu(EditorFrame& frame, wxMenu& settings) : frame_(frame), settings_(settings) {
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
            std::puts("native Settings mapped; selecting Advanced Settings");
            step_ = Step::Advanced;
            Send(Click(advanced_->GetMenuItem()));
        } else if (step_ == Step::Advanced && gtk_widget_get_mapped(advanced_->GetSubMenu()->m_menu)) {
            std::puts("native Advanced Settings mapped; inspecting direction entry");
            direction_ = Find(*advanced_->GetSubMenu(), "Bidirectional");
            if (!direction_ || !direction_->GetSubMenu()) {
                failure = "public Advanced Settings offers Pango None/LTR/RTL direction choices";
                step_ = Step::CloseAdvanced;
            } else {
                ObserveKeys(direction_->GetSubMenu()->m_menu);
                step_ = Step::OpenDirection;
                Send(Click(direction_->GetMenuItem()));
            }
        } else if (step_ == Step::OpenDirection) {
            step_ = Step::Direction;
            if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(settings_.m_menu)) ||
                !gtk_widget_get_mapped(direction_->GetSubMenu()->m_menu))
                Send("key:Right");
        } else if (step_ == Step::Direction && gtk_widget_get_mapped(direction_->GetSubMenu()->m_menu)) {
            auto* rtl = Find(*direction_->GetSubMenu(), "Right to Left");
            Require(rtl && rtl->IsEnabled(), "actual Right to Left direction choice is available");
            command_ = rtl->GetId();
            if (GDK_IS_X11_DISPLAY(gtk_widget_get_display(settings_.m_menu))) {
                step_ = Step::Selected;
                std::puts("native Right to Left leaf clicked");
                Send(Click(rtl->GetMenuItem()));
            } else {
                // Wayland popup surfaces do not expose global pointer origins.
                step_ = Step::ConfirmDirection;
                Send("key:Down");
                ++directionSteps_;
            }
        } else if (step_ == Step::ConfirmDirection) {
            auto* rtl = Find(*direction_->GetSubMenu(), "Right to Left");
            if (gtk_menu_shell_get_selected_item(GTK_MENU_SHELL(direction_->GetSubMenu()->m_menu)) !=
                rtl->GetMenuItem()) {
                constexpr int DirectionChoiceCount = 3;
                Require(directionSteps_ < DirectionChoiceCount,
                        "native arrows select Right to Left within the three direction choices");
                ++directionSteps_;
                Send("key:Down");
                return;
            }
            std::puts("native Right to Left leaf selected by Return");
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
    void Command(wxCommandEvent& event) {
        if (event.GetId() == command_) {
            activated_ = true;
            std::puts("actual native Right to Left menu command dispatched");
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
    wxMenuItem* advanced_ = nullptr;
    wxMenuItem* direction_ = nullptr;
    wxString driver_;
    std::chrono::steady_clock::time_point deadline_;
    Step step_ = Step::Settings;
    int directionSteps_ = 0;
    int command_ = wxID_NONE;
    bool activated_ = false;
    guint waitingKey_ = 0;
    bool keyObserved_ = false;
    std::vector<std::pair<GtkWidget*, gulong>> keyConnections_;
};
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
        std::printf("Native occurrence input: options=%d count=%zu pending=%d at6=%lld fore=%llx alpha=%lld "
                    "outline=%lld under=%lld\n",
                    editor->Occurrences().Options(), editor->Occurrences().MatchCount(),
                    editor->Occurrences().Pending(),
                    static_cast<long long>(editor->Send(IndicatorValueAt, EditorIndicator::Occurrence, 6)),
                    static_cast<unsigned long long>(editor->Send(IndicGetFore, EditorIndicator::Occurrence)),
                    static_cast<long long>(editor->Send(IndicGetAlpha, EditorIndicator::Occurrence)),
                    static_cast<long long>(editor->Send(IndicGetOutlineAlpha, EditorIndicator::Occurrence)),
                    static_cast<long long>(editor->Send(IndicGetUnder, EditorIndicator::Occurrence)));
        const auto selectionPixels = NativePaint::Read(editor, wxRect(textLeft, 0, width, height));
        for (int y = 0; y < height; ++y) {
            const int center = (reference.selection.front().left + reference.selection.front().right) / 2;
            const auto& colour = selectionPixels[y * width + center];
            std::printf("Selection column y=%d RGB=%u,%u,%u\n", y, colour.Red(), colour.Green(), colour.Blue());
        }
        const std::vector<wxColour> row(selectionPixels.begin() + (height - 2) * width,
                                        selectionPixels.begin() + (height - 1) * width);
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
        const std::string sample = styled                               ? "abc /*אבג*/ 123"
                                   : clusters                           ? "abc אבג á 👩‍💻 لا 123"
                                   : tabs                               ? "abc\tאבג 123"
                                   : argc == 2 && argv[1] == "--arabic" ? "abc سلام 123"
                                                                        : "abc אבג 123";
        const auto ini = settingsScenario ? TestFiles::Utf8Path(argv[2].utf8_string())
                                          : TestFiles::TemporaryDirectory() / "Notepad4.ini";
        if (!settingsScenario) TestFiles::WriteBytes(ini, "[Settings]\nSaveSettings=0\n[Settings2]\nUILanguage=1033\n");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(ini));
        auto* frame = new EditorFrame(settings_.get());
        const auto input = ini.parent_path() / (styled ? "mixed.cpp" : "mixed.txt");
        TestFiles::WriteBytes(input, sample);
        frame->Open(TestFiles::Filename(input));
        auto fonts = frame->Editor()->Fonts();
        fonts.codeStyle = "font:DejaVu Sans; size:12";
        fonts.textStyle = fonts.codeStyle;
        frame->Editor()->SetFontSettings(fonts);
        ApplyFontSettings(*frame->Editor(), styled ? SyntaxLanguage::Cpp : SyntaxLanguage::PlainText);
        frame->Editor()->Send(Scintilla::Message::StyleClearAll);
        frame->Editor()->Send(Scintilla::Message::SetTabWidth, 4);
        frame->Editor()->Send(Scintilla::Message::SetTabMinimumWidth, 2);
        if (styled) {
            using enum Scintilla::Message;
            std::printf("Native current-line input: mode=%d layer=%lld colour=%llx\n",
                        static_cast<int>(frame->Editor()->GetCurrentLineHighlightMode()),
                        static_cast<long long>(frame->Editor()->Send(GetCaretLineLayer)),
                        static_cast<unsigned long long>(frame->Editor()->Send(
                            GetElementColour, std::to_underlying(Scintilla::Element::CaretLineBack))));
            frame->Editor()->SetCurrentLineHighlightMode(LineHighlightMode::None);
            constexpr int EmphasizedStyle = SCE_C_COMMENT;
            constexpr int EmphasizedSizeHundredths = 1600;
            frame->Editor()->Send(Colourise, 0, -1);
            frame->Editor()->Send(StyleSetFont, EmphasizedStyle, reinterpret_cast<intptr_t>("DejaVu Serif"));
            frame->Editor()->Send(StyleSetSizeFractional, EmphasizedStyle, EmphasizedSizeHundredths);
            frame->Editor()->Send(StyleSetWeight, EmphasizedStyle, std::to_underlying(Scintilla::FontWeight::Bold));
        }
        frame->Show();
        if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(frame->GetHandle()))))
            frame->ShowFullScreen(true, wxFULLSCREEN_NOBORDER | wxFULLSCREEN_NOCAPTION);
        NativeKeys::AfterPresentation(
            frame, [this, frame, settingsScenario, sample, tabs, clusters, styled](bool ready) {
                try {
                    Require(ready, "editor direction fixture is natively presented");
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
