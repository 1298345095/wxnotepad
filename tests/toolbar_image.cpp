#include "diagnostics/print.h"
#include "native_key_helpers.h"
#include "native_tree_input.h"
#include "native_paint_helpers.h"
#include "file_helpers.h"
#include "app/localization.h"
#include "settings/settings_store.h"
#include <wx/toolbar.h>
#include <wx/log.h>
#include <wx/dcmemory.h>
#include <wx/settings.h>
#include <wx/display.h>
#include <wx/process.h>
#include <wx/timer.h>
#include <array>
#ifdef __WXMSW__
#include <commctrl.h>
#endif

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
wxColour Ink(int identity) {
    return wxColour(20 + identity * 7, 210 - identity * 5, 40 + identity * 3);
}
void WriteStrip(const std::filesystem::path& path, int size = 16, int bits = 24, int cells = 27, int alpha = 255,
                int remainder = 0) {
    const int width = size * cells + remainder;
    const int channels = bits / 8;
    const int stride = (width * channels + 3) & ~3;
    const int paletteBytes = bits == 8 ? 256 * 4 : 0;
    const int pixelsOffset = 54 + paletteBytes;
    std::string bytes(pixelsOffset + stride * size, '\0');
    const auto field = [&bytes](size_t offset, unsigned value, int count) {
        for (int byte = 0; byte < count; ++byte)
            bytes[offset + byte] = static_cast<char>(value >> (8 * byte));
    };
    bytes[0] = 'B';
    bytes[1] = 'M';
    field(2, static_cast<unsigned>(bytes.size()), 4);
    field(10, pixelsOffset, 4);
    field(14, 40, 4);
    field(18, width, 4);
    field(22, size, 4);
    field(26, 1, 2);
    field(28, bits, 2);
    if (bits == 8) {
        for (int identity = 0; identity < 28; ++identity) {
            const auto colour = identity ? Ink(identity) : wxColour(255, 0, 255);
            bytes[54 + identity * 4] = static_cast<char>(colour.Blue());
            bytes[55 + identity * 4] = static_cast<char>(colour.Green());
            bytes[56 + identity * 4] = static_cast<char>(colour.Red());
        }
    }
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < width; ++x) {
            const bool border = x % size < 3 || x % size >= size - 3 || y < 3 || y >= size - 3;
            const auto colour = border ? wxColour(255, 0, 255) : Ink(x / size + 1);
            const auto offset = pixelsOffset + y * stride + x * channels;
            if (bits == 8) {
                bytes[offset] = static_cast<char>(border ? 0 : x / size + 1);
                continue;
            }
            bytes[offset] = static_cast<char>(colour.Blue());
            bytes[offset + 1] = static_cast<char>(colour.Green());
            bytes[offset + 2] = static_cast<char>(colour.Red());
            if (bits == 32) bytes[offset + 3] = static_cast<char>(alpha != 0 && y < 3 ? 128 : alpha);
        }
    TestFiles::WriteBytes(path, bytes);
}
wxImage PaintedToolbar(wxToolBar* toolbar) {
    toolbar->Refresh();
    toolbar->Update();
#ifdef __WXGTK__
    // A rebuild queues GTK allocation independently of the editor's paint.
    // Observe the toolbar's real draw before reading its native rendering.
    auto* widget = GTK_WIDGET(toolbar->GetHandle());
    bool drawn = false;
    const auto signal =
        g_signal_connect_after(widget, "draw", G_CALLBACK(+[](GtkWidget*, cairo_t*, gpointer data) -> gboolean {
                                   *static_cast<bool*>(data) = true;
                                   return FALSE;
                               }),
                               &drawn);
    gtk_widget_queue_draw(widget);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!drawn && std::chrono::steady_clock::now() < deadline) {
        gtk_main_iteration_do(FALSE);
        if (!drawn) {
            wxTheApp->ProcessPendingEvents();
            wxTheApp->ProcessIdle();
            wxMilliSleep(1);
        }
    }
    g_signal_handler_disconnect(widget, signal);
    Require(drawn, "rebuilt native toolbar completes its actual allocation and draw");
    const auto size = toolbar->GetClientSize();
    auto* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, size.x, size.y);
    auto* context = cairo_create(surface);
    gtk_widget_draw(GTK_WIDGET(toolbar->GetHandle()), context);
    cairo_destroy(context);
    auto* pixels = gdk_pixbuf_get_from_surface(surface, 0, 0, size.x, size.y);
    cairo_surface_destroy(surface);
    Require(pixels, "native toolbar draws into owned GTK surface");
    wxImage image(size.x, size.y);
    const auto* data = gdk_pixbuf_get_pixels(pixels);
    const int stride = gdk_pixbuf_get_rowstride(pixels), channels = gdk_pixbuf_get_n_channels(pixels);
    for (int y = 0; y < size.y; ++y)
        for (int x = 0; x < size.x; ++x) {
            const auto* p = data + y * stride + x * channels;
            image.SetRGB(x, y, p[0], p[1], p[2]);
        }
    g_object_unref(pixels);
    return image;
#else
    wxYield();
    const auto size = toolbar->GetClientSize();
    // Observe displayed RGB, not incidental alpha bits copied from a window DC.
    wxBitmap bitmap(size, 24);
    wxMemoryDC destination(bitmap);
    wxClientDC source(toolbar);
    Require(destination.Blit(0, 0, size.x, size.y, &source, 0, 0), "read owned native toolbar pixels");
    destination.SelectObject(wxNullBitmap);
    return bitmap.ConvertToImage();
#endif
}
wxRect ButtonBounds(wxToolBar* toolbar, int position) {
#ifdef __WXMSW__
    RECT rect{};
    Require(SendMessageW(static_cast<HWND>(toolbar->GetHandle()), TB_GETITEMRECT, position,
                         reinterpret_cast<LPARAM>(&rect)),
            "native toolbar button has bounds");
    return wxRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
#else
    auto* item = gtk_toolbar_get_nth_item(toolbar->GTKGetToolbar(), position);
    int x = 0, y = 0;
    Require(gtk_widget_translate_coordinates(GTK_WIDGET(item), GTK_WIDGET(toolbar->GetHandle()), 0, 0, &x, &y),
            "native GTK toolbar button has bounds");
    return wxRect(x, y, gtk_widget_get_allocated_width(GTK_WIDGET(item)),
                  gtk_widget_get_allocated_height(GTK_WIDGET(item)));
#endif
}
void Artwork(EditorFrame* frame, bool opaqueAlpha = false, bool fallback = false, size_t count = 5, int position = 0,
             int identity = 1, bool disabled = false) {
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    NativePaint::Complete(frame->Editor());
    auto* toolbar = frame->GetToolBar();
    const auto image = PaintedToolbar(toolbar);
    const auto bounds = ButtonBounds(toolbar, position);
    int found = 0, magenta = 0, partial = 0;
    const auto ink = Ink(identity);
    for (int y = bounds.y; y < bounds.GetBottom(); ++y)
        for (int x = bounds.x; x < bounds.GetRight(); ++x) {
            const auto r = image.GetRed(x, y), g = image.GetGreen(x, y), b = image.GetBlue(x, y);
            found += r == ink.Red() && g == ink.Green() && b == ink.Blue();
            magenta += r == 255 && g == 0 && b == 255;
            partial += r > g + 40 && b > g + 40 && (r != 255 || g != 0 || b != 255);
        }
    Require(toolbar->GetToolsCount() == count,
            "external and fallback artwork retain every configured command and separator");
    if (fallback || disabled) {
        Require(found == 0,
                disabled ? "native disabled artwork differs from the enabled custom artwork"
                         : "atlas missing a current-layout cell falls back to built-in artwork for the whole toolbar");
        return;
    }
    Require(found >= 16, "INI ToolbarImage supplies artwork actually painted by the native New button");
    Require(!opaqueAlpha || partial >= 16, "partial original 32-bit alpha blends with native toolbar background");
    Require(opaqueAlpha ? magenta >= 16 : magenta == 0,
            "nonzero original 32-bit alpha overrides colour mask; RGB strips use top-left transparency");
}
int Appearance(EditorFrame* frame, const char* label) {
    const int command = frame->GetMenuBar()->FindMenuItem(_("Sett&ings"), wxGetTranslation(label));
    Require(command != wxNOT_FOUND, "original toolbar preference has a real native menu command");
    return command;
}
void Activate(EditorFrame* frame, int command) {
    auto* toolbar = frame->GetToolBar();
    const int position = toolbar->GetToolPos(command);
    Require(position != wxNOT_FOUND && toolbar->GetToolEnabled(command), "native artwork button is actionable");
    class CommandObservation final : public wxEvtHandler {
    public:
        CommandObservation(wxToolBar* toolbar, int id) : toolbar_(toolbar) {
            toolbar_->PushEventHandler(this);
            Bind(
                wxEVT_TOOL,
                [this](wxCommandEvent& event) {
                    ++received;

                    event.Skip();
                },
                id);
        }
        ~CommandObservation() override { toolbar_->PopEventHandler(false); }
        unsigned received = 0;

    private:
        wxToolBar* toolbar_;
    } observation(toolbar, command);

#ifdef __WXMSW__
    const auto bounds = ButtonBounds(toolbar, position);
    const auto point = bounds.GetTopLeft() + wxPoint(bounds.width / 2, bounds.height / 2);
    const auto window = static_cast<HWND>(toolbar->GetHandle());
    NativeFocus::Activate(static_cast<HWND>(frame->GetHandle()), window);
    const auto screen = toolbar->ClientToScreen(point);
    auto pending = std::async(std::launch::async, [window, screen] {
        NativeTreeInput::Move(window, screen);
        NativeTreeInput::Mouse(MOUSEEVENTF_LEFTDOWN);
        NativeTreeInput::Mouse(MOUSEEVENTF_LEFTUP);
    });
    while (pending.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        wxYield();
        wxMilliSleep(1);
    }
    pending.get();
    NativeTreeInput::Wait([&observation] { return observation.received != 0; },
                          "real native toolbar click delivers the intended command");
#else
    auto* tool = gtk_toolbar_get_nth_item(toolbar->GTKGetToolbar(), position);
    auto* button = gtk_bin_get_child(GTK_BIN(tool));
    Require(GTK_IS_BUTTON(button), "native toolbar item exposes its actual GTK button");
    gtk_button_clicked(GTK_BUTTON(button));
    NativeTreeInput::Wait([&observation] { return observation.received != 0; },
                          "native GTK button delivers the intended toolbar command");
#endif
    wxYield();
    Require(observation.received == 1, "one native button activation delivers exactly one intended command");
}
void Lifecycle(EditorFrame* frame, bool reordered, bool rebuilds = true) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    auto* toolbar = frame->GetToolBar();
    Require(!toolbar->GetToolEnabled(wxID_UNDO) && !toolbar->GetToolEnabled(wxID_SAVE),
            "external disabled buttons retain menu availability");
    Artwork(frame, false, false, reordered ? 6 : 5, reordered ? 0 : 2, 5, true);
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("external artwork history"));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(SetSel, 7, 2);
    const auto text = NativeSearch::Text(editor);
    const auto encoding = frame->DocumentEncoding();
    const auto bom = frame->DocumentHasBom();
    const auto eol = editor->Send(GetEOLMode);
    const auto history = editor->Send(GetUndoActions), current = editor->Send(GetUndoCurrent);
    const auto unchanged = [&] {
        Require(NativeSearch::Text(editor) == text && frame->DocumentEncoding() == encoding &&
                    frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol && editor->Send(GetAnchor) == 7 &&
                    editor->Send(GetCurrentPos) == 2 && editor->Send(GetModify) && editor->Send(CanUndo) &&
                    !editor->Send(CanRedo) && editor->Send(GetUndoActions) == history &&
                    editor->Send(GetUndoCurrent) == current,
                "artwork rebuilds preserve content, reversed selection, format, save point and complete history");
    };
    const size_t count = reordered ? 6 : 5;
    const int undoPosition = reordered ? 0 : 2;
    Artwork(frame, false, false, count, undoPosition, 5);
    if (reordered) Artwork(frame, false, false, count, 4, 5);
    const auto* undo = toolbar->FindById(wxID_UNDO);
    Require(undo->GetLabel() == frame->GetMenuBar()->FindItem(wxID_UNDO)->GetItemLabelText() &&
                !undo->GetShortHelp().empty(),
            "external art shares stable command label and native tooltip");
    if (rebuilds) {
        const int large = Appearance(frame, "Use Lar&ge Toolbar");
        const int automatic = Appearance(frame, "&Auto Scale Toolbar");
        const int dpi = frame->GetDPI().x;
        const auto expected = dpi == 192   ? std::array{40, 48, 32}
                              : dpi == 144 ? std::array{32, 40, 24}
                              : dpi == 120 ? std::array{28, 36, 20}
                                           : std::array{24, 32, 16};
        for (const int pixels : expected) {
            NativeSearch::Command(frame, large);
            const auto bitmap = toolbar->FindById(wxID_NEW)->GetNormalBitmapBundle().GetBitmapFor(toolbar);
            Require(bitmap.GetSize() == wxSize(pixels, pixels),
                    "external image follows captured original Large size cycle");
            Artwork(frame, false, false, count, undoPosition, 5);
            unchanged();
        }
        NativeSearch::Command(frame, automatic);
        Require(toolbar->FindById(wxID_NEW)->GetNormalBitmapBundle().GetBitmapFor(toolbar).GetSize() == wxSize(16, 16),
                "AutoScale off restores external source pixels at every monitor DPI");
        unchanged();
        NativeSearch::Command(frame, automatic);
        unchanged();
        NativeKeys::Shortcut(frame, WXK_F11, true);
        Require(!toolbar->IsShown(), "external toolbar can be hidden");
        unchanged();
        NativeKeys::Shortcut(frame, WXK_F11, true);
        NativeKeys::Shortcut(frame, WXK_F11, false);
        unchanged();
        NativeKeys::Shortcut(frame, WXK_F11, false);
        Artwork(frame, false, false, count, undoPosition, 5);
        unchanged();
    }
    const int wrap = toolbar->GetToolByPos(3)->GetId();
    const bool initiallyWrapped = editor->Send(GetWrapMode) != 0;
    Require(toolbar->GetToolState(wrap) == initiallyWrapped && frame->GetMenuBar()->IsChecked(wrap) == initiallyWrapped,
            "native toolbar, menu and editor agree on initial wrapping state");
    Activate(frame, wrap);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(toolbar->GetToolState(wrap) == !initiallyWrapped &&
                frame->GetMenuBar()->IsChecked(wrap) == !initiallyWrapped &&
                (editor->Send(GetWrapMode) != 0) == !initiallyWrapped,
            "actual native checkable click inverts editor, toolbar and menu together");
    if (initiallyWrapped) Activate(frame, wrap);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(toolbar->GetToolState(wrap) && frame->GetMenuBar()->IsChecked(wrap) && editor->Send(GetWrapMode) != 0,
            "selected external native artwork corresponds to enabled editor wrapping");
    Artwork(frame, false, false, count, 3, 12);
    if (!initiallyWrapped) Activate(frame, wrap);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(toolbar->GetToolState(wrap) == initiallyWrapped &&
                frame->GetMenuBar()->IsChecked(wrap) == initiallyWrapped &&
                (editor->Send(GetWrapMode) != 0) == initiallyWrapped,
            "actual native button restores original wrapping state in both directions");
    unchanged();
    Activate(frame, wxID_UNDO);
    Require(!editor->Send(GetModify) && editor->Send(CanRedo),
            "external Undo button returns to the original save point");
    NativeSearch::Command(frame, wxID_REDO);
    Require(NativeSearch::Text(editor) == text && editor->Send(GetModify),
            "shared Redo restores edited text after toolbar Undo");
    editor->Send(SetSavePoint);
}

void MoveAcrossDpi(EditorFrame* frame) {
    using enum Scintilla::Message;
    wxString requested;
    long target = -1;
    Require(wxGetEnv("WXNOTEPAD_TOOLBAR_TARGET_DISPLAY", &requested),
            "manual DPI probe names its actual target display");
    if (!requested.ToLong(&target)) {
        for (unsigned index = 0; index < wxDisplay::GetCount(); ++index)
            if (wxDisplay(index).GetName() == requested) target = index;
    }
    Require(target >= 0 && target < static_cast<long>(wxDisplay::GetCount()),
            "DPI target resolves to an actual display");
    const int origin = wxDisplay::GetFromWindow(frame);
    Require(static_cast<int>(target) != origin, "DPI probe targets a different physical monitor");
    const auto initialPosition = frame->GetPosition();
    const int before = frame->GetDPI().x;
    const auto area = wxDisplay(static_cast<unsigned>(target)).GetClientArea();
    frame->Move(area.GetTopLeft() + wxPoint(80, 80));
    NativePaint::Complete(frame->Editor(), [frame, target, before] {
        return wxDisplay::GetFromWindow(frame) == target && frame->GetDPI().x != before;
    });
    Artwork(frame);
    const int movedDpi = frame->GetDPI().x;
    std::printf("PASS: native monitor DPI transition %d -> %d display=%ld name=%s\n", before, movedDpi, target,
                wxDisplay(static_cast<unsigned>(target)).GetName().utf8_str().data());
    Lifecycle(frame, false);
    auto* editor = frame->Editor();
    const auto text = NativeSearch::Text(editor);
    const auto encoding = frame->DocumentEncoding();
    const auto bom = frame->DocumentHasBom();
    const auto eol = editor->Send(GetEOLMode);
    const auto anchor = editor->Send(GetAnchor), caret = editor->Send(GetCurrentPos);
    const auto history = editor->Send(GetUndoActions), current = editor->Send(GetUndoCurrent);
    frame->Move(initialPosition);
    NativePaint::Complete(editor, [frame, origin, before] {
        return wxDisplay::GetFromWindow(frame) == origin && frame->GetDPI().x == before;
    });
    Artwork(frame);
    Require(NativeSearch::Text(editor) == text && frame->DocumentEncoding() == encoding &&
                frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol &&
                editor->Send(GetAnchor) == anchor && editor->Send(GetCurrentPos) == caret && !editor->Send(GetModify) &&
                editor->Send(CanUndo) && editor->Send(GetUndoActions) == history &&
                editor->Send(GetUndoCurrent) == current,
            "return DPI rebuild preserves edited text, selection, format, save point and history");
    std::printf("PASS: native return monitor DPI transition %d -> %d display=%d\n", movedDpi, frame->GetDPI().x,
                origin);
}

std::pair<bool, bool> NativeTheme() {
    bool contrast = false;
#ifdef __WXMSW__
    HIGHCONTRASTW state{};
    state.cbSize = sizeof(state);
    Require(SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(state), &state, 0),
            "native contrast state is observable");
    contrast = (state.dwFlags & HCF_HIGHCONTRASTON) != 0;
#endif
    return {wxSystemSettings::GetAppearance().IsDark(), contrast};
}
void LiveTheme(EditorFrame* frame) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    editor->Send(SetText, 0, reinterpret_cast<intptr_t>("live theme history"));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    editor->Send(SetSel, 7, 2);
    Artwork(frame, false, false, 5, 2, 5);
    const int wrap = frame->GetToolBar()->GetToolByPos(3)->GetId();
    if (!editor->Send(GetWrapMode)) Activate(frame, wrap);
    frame->UpdateWindowUI(wxUPDATE_UI_RECURSE);
    Require(frame->GetToolBar()->GetToolState(wrap) && frame->GetMenuBar()->IsChecked(wrap) &&
                editor->Send(GetWrapMode),
            "manual theme readiness observes selected native artwork and real editor wrapping");
    const auto before = NativeTheme();
    const auto text = NativeSearch::Text(editor);
    const auto encoding = frame->DocumentEncoding();
    const auto bom = frame->DocumentHasBom();
    const auto eol = editor->Send(GetEOLMode);
    const auto history = editor->Send(GetUndoActions), current = editor->Send(GetUndoCurrent);
    wxString readyPath;
    Require(wxGetEnv("WXNOTEPAD_TOOLBAR_THEME_READY", &readyPath), "manual theme probe has an owned readiness file");
    wxFFile ready(readyPath, "wb");
    Require(ready.IsOpened() &&
                ready.Write(wxString::Format("ready pid=%ld dpi=%d dark=%d highContrast=%d\n", wxGetProcessId(),
                                             frame->GetDPI().x, before.first, before.second)) &&
                ready.Close(),
            "manual theme probe publishes readiness after native artwork is painted");
    std::puts("READY: change the actual OS theme/contrast now; native frame and edited document remain alive");
    std::fflush(stdout);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (NativeTheme() == before && std::chrono::steady_clock::now() < deadline) {
        wxYield();
        wxMilliSleep(10);
    }
    Require(NativeTheme() != before, "actual OS theme/contrast changes within the manual probe budget");
    NativePaint::Complete(editor);
    Artwork(frame, false, false, 5, 2, 5);
    Require(NativeSearch::Text(editor) == text && frame->DocumentEncoding() == encoding &&
                frame->DocumentHasBom() == bom && editor->Send(GetEOLMode) == eol && editor->Send(GetAnchor) == 7 &&
                editor->Send(GetCurrentPos) == 2 && editor->Send(GetModify) &&
                editor->Send(GetUndoActions) == history && editor->Send(GetUndoCurrent) == current &&
                frame->GetToolBar()->GetToolState(wrap) && frame->GetMenuBar()->IsChecked(wrap),
            "real theme rebuild preserves selected artwork, text, selection, format, save point and history");
    Artwork(frame, false, false, 5, 3, 12);
    Activate(frame, wxID_UNDO);
    Require(!editor->Send(GetModify) && editor->Send(CanRedo),
            "native Undo survives actual theme rebuild at its save point");
    const auto after = NativeTheme();
    std::printf("PASS: actual same-frame native theme change dark=%d/%d highContrast=%d/%d\n", before.first,
                after.first, before.second, after.second);
}

class ToolbarImageApp final : public wxApp {
public:
    bool OnInit() override {
        delete wxLog::SetActiveTarget(new wxLogStderr);
        SetAppearance(Appearance::System);
        if (argc > 1 && wxString(argv[1]) == "-n") return RestartChild();
        const auto root = TestFiles::TemporaryDirectory();
        mode_ = argc > 1 ? wxString(argv[1]) : wxString("image");
        if (argc > 2) {
            long language = 0;
            Require(wxString(argv[2]).ToLong(&language), "fixture language is numeric");
            AppLocalization::Initialize(static_cast<uint16_t>(language));
        }
        opaque_ = mode_ == "opaque";
        short_ = mode_ == "short" || mode_ == "corrupt" || mode_ == "missing" || mode_ == "truncated" ||
                 mode_ == "wrong-section";
        const int bits = mode_ == "indexed" ? 8 : opaque_ || mode_ == "zero" ? 32 : 24;
        const std::string filename = "工具栏 圖像.bmp";
        const auto strip = root / TestFiles::Utf8Path(filename);
        WriteStrip(strip, mode_ == "source24" ? 24 : 16, bits,
                   mode_ == "short"        ? 2
                   : mode_ == "sufficient" ? 1
                                           : 27,
                   mode_ == "zero" ? 0 : 255, mode_ == "remainder" ? 3 : 0);
        if (mode_ == "corrupt") TestFiles::WriteBytes(strip, "invalid BMP file");
        if (mode_ == "truncated") {
            constexpr size_t BitmapFileAndInfoHeaderBytes = 54;
            std::filesystem::resize_file(strip, BitmapFileAndInfoHeaderBytes);
        }
        if (mode_ == "missing") std::filesystem::remove(strip);
        std::string imageField = filename;
        if (mode_ == "environment") {
            wxSetEnv("WXNOTEPAD_TOOLBAR_ART", TestFiles::Filename(root));
            imageField = "%WXNOTEPAD_TOOLBAR_ART%\\" + filename;
        } else if (mode_ == "absolute")
            imageField = TestFiles::Filename(strip).ToStdString(wxConvUTF8);
        const std::string layout = mode_ == "default"
                                       ? "1 27 2 0 4 18 19 0 5 6 0 7 8 9 20 0 10 11 0 12 0 24 0 13 14 0 15 16 0 17"
                                   : mode_ == "sufficient" ? "1 0 1 1"
                                   : mode_ == "reordered"  ? "5 0 1 12 5 4"
                                                           : "1 0 5 12 4";
        TestFiles::WriteBytes(
            root / "toolbar.ini",
            "[Settings]\nToolbarButtons=" + layout + "\nAutoScaleToolbar=" + (mode_ == "source24" ? "0" : "96") +
                (mode_ == "wrong-section" ? "\nToolbarImage=" : "\n[Settings2]\nToolbarImage=") + imageField +
                "\nUnrelated=preserve\n[Private section]\nKeep=value\n[wxnotepad]\nColorMode=0\n");
        const auto iniText = wxString::FromUTF8(TestFiles::Bytes(root / "toolbar.ini"));
        wxFFile output(TestFiles::Filename(root / "toolbar.ini"), "wb");
        Require(output.IsOpened() && output.Write(wxString(wxUniChar(0xfeff)) + iniText, wxMBConvUTF16LE()) &&
                    output.Close(),
                "Unicode original INI fixture is saved with its native UTF16 BOM");
        settings_ = std::make_unique<SettingsStore>(TestFiles::Filename(root / "toolbar.ini"));
        auto* frame = new EditorFrame(settings_.get());
        if (mode_ == "restart") {
            SetTopWindow(frame);
            SetExitOnFrameDelete(false);
        }
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame](bool ready) {
            try {
                Require(ready, "external toolbar fixture is natively presented");
                Artwork(frame, opaque_, short_,
                        mode_ == "default"      ? 30
                        : mode_ == "sufficient" ? 4
                        : mode_ == "reordered"  ? 6
                                                : 5,
                        mode_ == "reordered" ? 2 : 0);
                if (mode_ == "image" || mode_ == "reordered") Lifecycle(frame, mode_ == "reordered", argc <= 2);
                if (mode_ == "default") Artwork(frame, false, false, 30, 1, 27);
                if (mode_ == "dpi-move") MoveAcrossDpi(frame);
                if (mode_ == "theme-live") LiveTheme(frame);
                const auto bitmap =
                    frame->GetToolBar()->FindById(wxID_NEW)->GetNormalBitmapBundle().GetBitmapFor(frame->GetToolBar());
                Require(mode_ != "source24" || bitmap.GetSize() == wxSize(24, 24),
                        "AutoScale0 retains source cell height despite monitor DPI");
                Require(settings_->Save(true),
                        "external artwork preference saves through the ordinary settings interface");
                wxFFile file(settings_->Path(), "rb");
                wxString ini;
                Require(file.IsOpened() && file.ReadAll(&ini, wxMBConvUTF16LE()) && ini.Contains("ToolbarImage=") &&
                            ini.Contains("Unrelated=preserve") && ini.Contains("[Private section]"),
                        "saving retains original ToolbarImage identity and unrelated preferences");
                bool highContrast = false;
#ifdef __WXMSW__
                HIGHCONTRASTW contrast{};
                contrast.cbSize = sizeof(contrast);
                Require(SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0),
                        "native high contrast state is observable");
                highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
#endif
                std::printf(
                    "PASS: native ToolbarImage mode=%s dpi=%d bitmap=%dx%d dark=%d highContrast=%d display=%d\n",
                    mode_.utf8_str().data(), frame->GetDPI().x, bitmap.GetWidth(), bitmap.GetHeight(),
                    wxSystemSettings::GetAppearance().IsDark(), highContrast, wxDisplay::GetFromWindow(frame));
                if (mode_ == "restart") {
                    StartRestart(frame);
                    return;
                }
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL: {}\n", error.what());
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
    int OnExit() override { return result_; }

private:
    bool RestartChild() {
        wxString ini;
        Require(wxGetEnv("WXNOTEPAD_TOOLBAR_RESTART", &ini) && argc == 8 && wxString(argv[6]) == "--config" &&
                    wxString(argv[7]) == ini,
                "real Restart child receives the original active INI path");
        settings_ = std::make_unique<SettingsStore>(ini);
        auto* frame = new EditorFrame(settings_.get());
        frame->Show();
        NativeKeys::AfterPresentation(frame, [this, frame, ini](bool ready) {
            try {
                Require(ready, "Restart child has a real native window");
                Artwork(frame);
                const auto directory = TestFiles::Utf8Path(wxFileName(ini).GetPath().ToStdString(wxConvUTF8));
                TestFiles::WriteBytes(directory / "restart-child", std::to_string(wxGetProcessId()));
                result_ = 0;
            } catch (const std::exception& error) {
                DiagnosticPrint::Print(stderr, "FAIL child: {}\n", error.what());
            }
            frame->Destroy();
        });
        return true;
    }
    void StartRestart(EditorFrame* frame) {
        wxSetEnv("WXNOTEPAD_TOOLBAR_RESTART", settings_->Path());
        frame->Bind(wxEVT_DESTROY, [this, frame](wxWindowDestroyEvent& event) {
            if (event.GetEventObject() == frame) destroyed_ = true;
            event.Skip();
        });
        const int restart = frame->GetMenuBar()->FindMenuItem(_("&Tools"), _("&Restart"));
        Require(restart != wxNOT_FOUND, "native Restart menu command exists");
        NativeSearch::Command(frame, restart);
        restartDeadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        restartTimer_.SetOwner(this);
        Bind(
            wxEVT_TIMER,
            [this](wxTimerEvent&) {
                const auto receipt = TestFiles::TemporaryDirectory() / "restart-child";
                if (destroyed_ && std::filesystem::exists(receipt)) {
                    const auto child = std::stol(TestFiles::Bytes(receipt));
                    if (child > 0 && child != wxGetProcessId() && !wxProcess::Exists(static_cast<int>(child))) {
                        restartTimer_.Stop();
                        result_ = 0;
                        ExitMainLoop();
                        return;
                    }
                }
                if (std::chrono::steady_clock::now() >= restartDeadline_) {
                    restartTimer_.Stop();
                    std::fputs(
                        "FAIL: actual Restart must destroy parent and paint external art in its independent child\n",
                        stderr);
                    ExitMainLoop();
                }
            },
            restartTimer_.GetId());
        restartTimer_.Start(10);
    }
    wxTimer restartTimer_;
    std::chrono::steady_clock::time_point restartDeadline_;
    bool destroyed_ = false;
    std::unique_ptr<SettingsStore> settings_;
    int result_ = 1;
    wxString mode_;
    bool opaque_ = false;
    bool short_ = false;
};
} // namespace
wxIMPLEMENT_APP(ToolbarImageApp);
