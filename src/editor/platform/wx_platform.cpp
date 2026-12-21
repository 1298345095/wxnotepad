// wx rendering and window adapter for the pinned Notepad4 Scintilla core.
// Basic LTR rendering and native nonactivating completion UI.
#include "core_headers.h"
#include "editor/editor_core.h"
#include <utility>
#include "editor/display_units.h"
#include "editor/print_font.h"
#include "print_surface.h"
#include "text_measurement.h"
#include "utf8_scalar.h"
#include "native_drawing_error.h"
#include "popup_placement.h"
#include "diagnostics/print.h"
#include "diagnostics/trace.h"
#include <wx/wx.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#ifdef __WXMSW__
#include <wx/graphics.h>
#include <wx/fontutil.h>
#include "directwrite_surface.h"
#endif
#include <wx/display.h>
#include <wx/popupwin.h>
#include <wx/scopeguard.h>
#include <wx/vlbox.h>
#include <wx/sizer.h>
#include <wx/renderer.h>
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <new>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
HANDLE g_hDefaultHeap = GetProcessHeap();
#endif
// Notepad4's UrlThreshold default, in MiB. Scintilla skips larger documents.
unsigned int dwUrlThreshold = 256;
namespace Scintilla::Internal {
static wxWindow* Host(WindowID id) {
    return static_cast<wxWindow*>(id);
}
static wxRect Rect(const PRectangle& r) {
    return wxRect(std::lround(r.left), std::lround(r.top), std::max(0L, std::lround(r.Width())),
                  std::max(0L, std::lround(r.Height())));
}
static PRectangle Area(wxRect r) {
    return PRectangle(r.x, r.y, r.x + r.width, r.y + r.height);
}
static wxColour Color(ColourRGBA c) {
    return wxColour(c.GetRed(), c.GetGreen(), c.GetBlue(), c.GetAlpha());
}
static wxFont CreateWxFont(const FontParameters& parameters) {
    wxFont font(wxFontInfo(parameters.size)
                    .FaceName(wxString::FromUTF8(parameters.faceName))
                    .Weight(static_cast<wxFontWeight>(std::to_underlying(parameters.weight)))
                    .Italic(parameters.italic));
#ifdef __WXMSW__
    auto native = *font.GetNativeFontInfo();
    native.lf.lfQuality = WindowsFontQuality(parameters.extraFontFlag);
    font.SetNativeFontInfo(native);
#endif
    return font;
}
class WxFont final : public Font {
public:
    wxFont font;
    MeasurementFont measurement;
#ifdef __WXGTK__
    bool languageSpecific;
#endif
    explicit WxFont(const FontParameters& p)
        : font(CreateWxFont(p)), measurement(font, p.localeName)
#ifdef __WXGTK__
          ,
          languageSpecific(p.localeName[0] != '\0')
#endif
    {
    }
};
std::shared_ptr<Font> Font::Allocate(const FontParameters& p) {
#ifdef __WXMSW__
    if (p.technology == Technology::DirectWrite) return AllocateDirectWriteFont(p);
#endif
    return std::make_shared<WxFont>(p);
}
class WxSurface final : public Surface {
    wxDC* dc_ = nullptr;
    std::unique_ptr<wxDC> owned_;
    wxBitmap bitmap_;
    std::vector<std::unique_ptr<wxDCClipper>> clips_;
    std::unique_ptr<TextMeasurement> ownedMeasurement_;
    const TextMeasurement* measurement_ = nullptr;
    bool utf8_ = true;
#ifdef __WXGTK__
    Scintilla::Bidirectional bidirectional_ = Scintilla::Bidirectional::Disabled;
#endif
    bool printing_ = false;
    wxFont sourcePrintFont_;
    wxFont printerFont_;
    void FontSet(const Font* f) {
        const auto& font = static_cast<const WxFont*>(f)->font;
        if (!printing_) {
            dc_->SetFont(font);
            return;
        }
        if (!sourcePrintFont_.IsSameAs(font)) {
            sourcePrintFont_ = font;
            printerFont_ = FontForPrinter(font, *dc_);
        }
        dc_->SetFont(printerFont_);
    }
    void StrokeSet(Stroke s) {
        dc_->SetPen(wxPen(Color(s.colour), std::max(1, static_cast<int>(std::lround(s.width)))));
    }
    void Initialize(wxWindow* window, wxDC* borrowed) noexcept {
        Release();
        try {
            std::unique_ptr<wxDC> owned;
            if (window) owned = std::make_unique<wxClientDC>(window);
            auto* dc = owned ? owned.get() : borrowed;
            if (!dc || !dc->IsOk()) return;
            ownedMeasurement_ = std::make_unique<TextMeasurement>(*dc);
            measurement_ = ownedMeasurement_.get();
            owned_ = std::move(owned);
            dc_ = dc;
        } catch (const std::bad_alloc&) {
            // The no-throw Surface contract reports resource failure through Initialised().
            Release();
        } catch (const std::runtime_error&) {
            Release();
        }
    }

public:
    WxSurface() = default;
    explicit WxSurface(const PrintSurface& printer) noexcept {
        if (!printer.dc.IsOk()) return;
        printing_ = true;
        dc_ = &printer.dc;
        measurement_ = &printer.measurement;
    }
    ~WxSurface() noexcept override { Release(); }
    void Init(WindowID id) noexcept override { Initialize(Host(id), nullptr); }
    void Init(SurfaceID dc, WindowID, bool) noexcept override { Initialize(nullptr, static_cast<wxDC*>(dc)); }
    std::unique_ptr<Surface> AllocatePixMap(int width, int height) override {
        auto p = std::make_unique<WxSurface>();
        // GTK logical coordinates need a full-resolution backing bitmap; MSW
        // keeps the physical dimensions and uses the scale for point fonts.
        if (!p->bitmap_.CreateWithLogicalSize(wxSize(std::max(1, width), std::max(1, height)),
                                              dc_->GetContentScaleFactor()))
            throw NativeDrawingError("The native surface bitmap is unavailable");
        auto dc = std::make_unique<wxMemoryDC>();
        dc->SelectObject(p->bitmap_);
        if (!dc->IsOk()) throw NativeDrawingError("The native surface drawing context is unavailable");
        auto measurement = std::make_unique<TextMeasurement>(*dc);
        p->owned_ = std::move(dc);
        p->ownedMeasurement_ = std::move(measurement);
        p->measurement_ = p->ownedMeasurement_.get();
        p->dc_ = p->owned_.get();
        return p;
    }
    void SetMode(SurfaceMode m) noexcept override {
        utf8_ = m.codePage == Scintilla::CpUtf8;
#ifdef __WXGTK__
        bidirectional_ = m.bidirectional;
#endif
    }
    void SetRenderingParams(void*, void*) noexcept override {
        // wxDC owns native rendering parameters; DirectWrite overrides do not apply.
    }
    void Release() noexcept override {
        while (!clips_.empty())
            clips_.pop_back();
        measurement_ = nullptr;
        ownedMeasurement_.reset();
        printerFont_ = wxNullFont;
        sourcePrintFont_ = wxNullFont;
        printing_ = false;
        owned_.reset();
        bitmap_ = wxNullBitmap;
        dc_ = nullptr;
    }
    bool SupportsFeature(Scintilla::Supports) const noexcept override { return false; }
    bool Initialised() const noexcept override { return dc_ && measurement_; }
    int LogPixelsY() const noexcept override { return dc_ ? dc_->GetPPI().y : DisplayUnits::DefaultDpi; }
    int PixelDivisions() const noexcept override { return 1; }
    int DeviceHeightFont(int points) const noexcept override { return points; }
    void SCICALL LineDraw(Point a, Point b, Stroke s) override {
        StrokeSet(s);
        dc_->DrawLine(a.x, a.y, b.x, b.y);
    }
    void SCICALL PolyLine(const Point* p, size_t n, Stroke s) override {
        StrokeSet(s);
        std::vector<wxPoint> points;
        points.reserve(n);
        for (size_t i = 0; i < n; ++i)
            points.emplace_back(p[i].x, p[i].y);
        dc_->DrawLines(n, points.data());
    }
    void SCICALL Polygon(const Point* p, size_t n, FillStroke s) override {
        StrokeSet(s.stroke);
        dc_->SetBrush(wxBrush(Color(s.fill.colour)));
        std::vector<wxPoint> points;
        points.reserve(n);
        for (size_t i = 0; i < n; ++i)
            points.emplace_back(p[i].x, p[i].y);
        // The pinned marker, indicator and call-tip polygons contain at most 12 points.
        dc_->DrawPolygon(static_cast<int>(n), points.data());
    }
    void SCICALL RectangleDraw(PRectangle r, FillStroke s) override {
        StrokeSet(s.stroke);
        dc_->SetBrush(wxBrush(Color(s.fill.colour)));
        dc_->DrawRectangle(Rect(r));
    }
    void SCICALL RectangleFrame(PRectangle r, Stroke s) override {
        StrokeSet(s);
        dc_->SetBrush(*wxTRANSPARENT_BRUSH);
        dc_->DrawRectangle(Rect(r));
    }
    void SCICALL FillRectangle(PRectangle r, Fill f) override {
#ifdef __WXMSW__
        // Native wxDC brushes ignore alpha on Windows. Keep native text and
        // opaque drawing, using a graphics context only for translucent fills.
        if (f.colour.GetAlpha() < 255) {
            std::unique_ptr<wxGraphicsContext> graphics(wxGraphicsContext::CreateFromUnknownDC(*dc_));
            if (graphics) {
                graphics->SetAntialiasMode(wxANTIALIAS_NONE);
                graphics->SetPen(*wxTRANSPARENT_PEN);
                graphics->SetBrush(wxBrush(Color(f.colour)));
                const auto rectangle = Rect(r);
                graphics->DrawRectangle(rectangle.x, rectangle.y, rectangle.width, rectangle.height);
                return;
            }
        }
#endif
        dc_->SetPen(*wxTRANSPARENT_PEN);
        dc_->SetBrush(wxBrush(Color(f.colour)));
        dc_->DrawRectangle(Rect(r));
    }
    void SCICALL FillRectangleAligned(PRectangle r, Fill f) override { FillRectangle(r, f); }
    void SCICALL FillRectangle(PRectangle r, Surface& pattern) override {
        const auto& other = static_cast<WxSurface&>(pattern);
        const auto tile = other.dc_->GetSize();
        const auto destination = Rect(r);
        for (int y = destination.y; y < destination.GetBottom() + 1;) {
            const int sourceY = (y % tile.y + tile.y) % tile.y;
            const int height = std::min(tile.y - sourceY, destination.GetBottom() + 1 - y);
            for (int x = destination.x; x < destination.GetRight() + 1;) {
                const int sourceX = (x % tile.x + tile.x) % tile.x;
                const int width = std::min(tile.x - sourceX, destination.GetRight() + 1 - x);
                dc_->Blit(x, y, width, height, other.dc_, sourceX, sourceY);
                x += width;
            }
            y += height;
        }
    }
    void SCICALL RoundedRectangle(PRectangle r, FillStroke s) override {
        StrokeSet(s.stroke);
        dc_->SetBrush(wxBrush(Color(s.fill.colour)));
        dc_->DrawRoundedRectangle(Rect(r), 3);
    }
    void SCICALL AlphaRectangle(PRectangle r, XYPOSITION radius, FillStroke s) override {
#ifdef __WXMSW__
        // Windows wxDC ignores pen/brush alpha. Brace and occurrence round-box
        // indicators need the same native graphics alpha path as translucent fills.
        std::unique_ptr<wxGraphicsContext> graphics(wxGraphicsContext::CreateFromUnknownDC(*dc_));
        if (graphics) {
            graphics->SetAntialiasMode(wxANTIALIAS_NONE);
            const int width = std::max(1, static_cast<int>(std::lround(s.stroke.width)));
            graphics->SetPen(wxPen(Color(s.stroke.colour), width));
            graphics->SetBrush(wxBrush(Color(s.fill.colour)));
            const auto rectangle = Rect(r);
            const double inset = width / 2.0;
            graphics->DrawRoundedRectangle(rectangle.x + inset, rectangle.y + inset,
                                           std::max(0, rectangle.width - width), std::max(0, rectangle.height - width),
                                           radius);
            return;
        }
#endif
        StrokeSet(s.stroke);
        dc_->SetBrush(wxBrush(Color(s.fill.colour)));
        dc_->DrawRoundedRectangle(Rect(r), radius);
    }
    void SCICALL GradientRectangle(PRectangle r, const std::vector<ColourStop>& stops, GradientOptions o) override {
        if (!stops.empty())
            dc_->GradientFillLinear(Rect(r), Color(stops.front().colour), Color(stops.back().colour),
                                    o == GradientOptions::leftToRight ? wxEAST : wxSOUTH);
    }
    void SCICALL DrawRGBAImage(PRectangle r, int width, int height, const unsigned char* data) override {
        wxImage image(width, height);
        image.InitAlpha();
        const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
        for (size_t i = 0; i < pixels; ++i) {
            std::memcpy(image.GetData() + 3 * i, data + 4 * i, 3);
            image.GetAlpha()[i] = data[4 * i + 3];
        }
        wxBitmap bitmap(image);
        wxMemoryDC source(bitmap);
        const auto destination = Rect(r);
        // The core supplies logical marker dimensions separately from the
        // source pixels. Let the native DC scale and composite the full image.
        dc_->StretchBlit(destination.GetPosition(), destination.GetSize(), &source, wxPoint(0, 0),
                         wxSize(width, height), wxCOPY, true);
    }
    void SCICALL Ellipse(PRectangle r, FillStroke s) override {
        StrokeSet(s.stroke);
        dc_->SetBrush(wxBrush(Color(s.fill.colour)));
        dc_->DrawEllipse(Rect(r));
    }
    void SCICALL Stadium(PRectangle r, FillStroke s, Ends) override { RoundedRectangle(r, s); }
    void SCICALL Copy(PRectangle r, Point from, Surface& source) override {
        auto& other = static_cast<WxSurface&>(source);
        dc_->Blit(r.left, r.top, r.Width(), r.Height(), other.dc_, from.x, from.y);
    }
    std::unique_ptr<IScreenLineLayout> Layout([[maybe_unused]] const IScreenLine* line) override {
#ifdef __WXGTK__
        if (bidirectional_ != Scintilla::Bidirectional::Disabled)
            return measurement_->Layout(*dc_, *line, bidirectional_ == Scintilla::Bidirectional::R2L,
                                        [](const Font* font) -> const MeasurementFont& {
                                            return static_cast<const WxFont*>(font)->measurement;
                                        });
#endif
        return nullptr;
    }
    FontMetrics Metrics(const Font* f) noexcept override {
        FontSet(f);
        int width, height, descent, leading;
        dc_->GetTextExtent("Hg", &width, &height, &descent, &leading);
        return {static_cast<double>(height - descent), static_cast<double>(descent), 0, static_cast<double>(height)};
    }
    void SCICALL DrawTextTransparent(PRectangle r, const Font* f, XYPOSITION base, std::string_view text,
                                     ColourRGBA fore) override {
        DrawEncodedText(r, f, base, text, fore, utf8_);
    }
    void DrawEncodedText(PRectangle r, const Font* f, XYPOSITION base, std::string_view text, ColourRGBA fore,
                         bool utf8) {
        FontSet(f);
        dc_->SetTextForeground(Color(fore));
        dc_->SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
#ifdef __WXGTK__
        if (const auto* font = static_cast<const WxFont*>(f); font->languageSpecific) {
            measurement_->DrawText(*dc_, font->measurement, text, utf8, static_cast<int>(r.left),
                                   static_cast<int>(base - Metrics(f).ascent));
            return;
        }
#endif
        auto characters =
            utf8 ? wxString::FromUTF8(text.data(), text.size()) : wxString::From8BitData(text.data(), text.size());
        if (utf8 && characters.empty() && !text.empty())
            characters = wxString::FromUTF8(WindowsUtf8::ReplaceInvalid(text));
        dc_->DrawText(characters, r.left, base - Metrics(f).ascent);
    }
    void SCICALL DrawTextNoClip(PRectangle r, const Font* f, XYPOSITION base, std::string_view text, ColourRGBA fore,
                                ColourRGBA back) override {
        FillRectangle(r, Fill(back));
        DrawTextTransparent(r, f, base, text, fore);
    }
    void SCICALL DrawTextClipped(PRectangle r, const Font* f, XYPOSITION base, std::string_view text, ColourRGBA fore,
                                 ColourRGBA back) override {
        wxDCClipper clip(*dc_, Rect(r));
        DrawTextNoClip(r, f, base, text, fore, back);
    }
    void SCICALL MeasureWidths(const Font* f, std::string_view text, XYPOSITION* positions) override {
        measurement_->MeasureWidths(static_cast<const WxFont*>(f)->measurement, text, utf8_, positions);
        WXNOTE_TRACE("layout.measurement", "\tsurface=%p\tbytes=%zu", static_cast<void*>(this), text.size());
    }
    XYPOSITION WidthText(const Font* f, std::string_view text) override {
        return measurement_->WidthText(static_cast<const WxFont*>(f)->measurement, text, utf8_);
    }
    void SCICALL DrawTextNoClipUTF8(PRectangle r, const Font* f, XYPOSITION y, std::string_view t, ColourRGBA a,
                                    ColourRGBA b) override {
        FillRectangle(r, Fill(b));
        DrawEncodedText(r, f, y, t, a, true);
    }
    void SCICALL DrawTextClippedUTF8(PRectangle r, const Font* f, XYPOSITION y, std::string_view t, ColourRGBA a,
                                     ColourRGBA b) override {
        wxDCClipper clip(*dc_, Rect(r));
        DrawTextNoClipUTF8(r, f, y, t, a, b);
    }
    void SCICALL DrawTextTransparentUTF8(PRectangle r, const Font* f, XYPOSITION y, std::string_view t,
                                         ColourRGBA a) override {
        DrawEncodedText(r, f, y, t, a, true);
    }
    void SCICALL MeasureWidthsUTF8(const Font* f, std::string_view t, XYPOSITION* p) override {
        measurement_->MeasureWidths(static_cast<const WxFont*>(f)->measurement, t, true, p);
        WXNOTE_TRACE("layout.measurement", "\tsurface=%p\tbytes=%zu", static_cast<void*>(this), t.size());
    }
    XYPOSITION WidthTextUTF8(const Font* f, std::string_view t) override {
        return measurement_->WidthText(static_cast<const WxFont*>(f)->measurement, t, true);
    }
    void SCICALL SetClip(PRectangle r) override {
        // Reserve before constructing the clipper, which changes the native DC.
        clips_.reserve(clips_.size() + 1);
        clips_.push_back(std::make_unique<wxDCClipper>(*dc_, Rect(r)));
    }
    void PopClip() noexcept override { clips_.pop_back(); }
    void FlushCachedState() noexcept override {
        // All drawing state is applied directly to the wxDC.
    }
    void FlushDrawing() noexcept override {
        // wxDC drawing is synchronous and has no adapter-owned command buffer.
    }
};
std::unique_ptr<Surface> AllocatePrintSurface(const PrintSurface& printer) {
    return std::make_unique<WxSurface>(printer);
}
std::unique_ptr<Surface> Surface::Allocate([[maybe_unused]] Scintilla::Technology technology) {
#ifdef __WXMSW__
    if (technology == Technology::DirectWrite) return AllocateDirectWriteSurface();
#endif
    return std::make_unique<WxSurface>();
}

void Window::Destroy() noexcept {
    if (wid) {
        Host(wid)->Hide();
        Host(wid)->Destroy();
    }
    wid = nullptr;
}
PRectangle Window::GetPosition() const noexcept {
    return wid ? Area(Host(wid)->GetRect()) : PRectangle();
}
void SCICALL Window::SetPosition(PRectangle r) noexcept {
    if (wid) Host(wid)->SetSize(Rect(r));
}
void SCICALL Window::SetPositionRelative(PRectangle r, const Window* relative) noexcept {
    if (wid) {
        auto point = Host(relative->wid)->ClientToScreen(wxPoint(r.left, r.top));
        const auto placed = NativePopup::FitToWorkArea(
            *Host(relative->wid), point, wxSize(static_cast<int>(r.Width()), static_cast<int>(r.Height())));
        Host(wid)->SetSize(placed);
    }
}
PRectangle Window::GetClientPosition() const noexcept {
    return wid ? Area(Host(wid)->GetClientRect()) : PRectangle();
}
void Window::Show(bool show) const noexcept {
    if (wid) Host(wid)->Show(show);
}
void Window::InvalidateAll() noexcept {
    if (wid) Host(wid)->Refresh(false);
}
void SCICALL Window::InvalidateRectangle(PRectangle r) noexcept {
    if (wid) Host(wid)->RefreshRect(Rect(r), false);
}
void Window::SetCursor(Cursor c) const noexcept {
    using enum Scintilla::Internal::Window::Cursor;
    if (wid) {
        auto cursor = wxCURSOR_ARROW;
        if (c == text)
            cursor = wxCURSOR_IBEAM;
        else if (c == hand)
            cursor = wxCURSOR_HAND;
        else if (c == wait)
            cursor = wxCURSOR_WAIT;
        Host(wid)->SetCursor(wxCursor(cursor));
    }
}
PRectangle SCICALL Window::GetMonitorRect(Point point) const noexcept {
    const auto screen = Host(wid)->ClientToScreen(wxPoint(point.x, point.y));
    int index = wxDisplay::GetFromPoint(screen);
    if (index == wxNOT_FOUND) index = 0;
    auto bounds = wxDisplay(index).GetClientArea();
    bounds.SetPosition(Host(wid)->ScreenToClient(bounds.GetPosition()));
    return Area(bounds);
}
// Adapted from wxWidgets 3.3.3 src/stc/PlatWX.cpp: wxSTCPopupBase,
// wxSTCListBox. The original core retains all keyboard and completion state.
class EditorPopup : public wxPopupWindow {
public:
    explicit EditorPopup(wxWindow* parent) : wxPopupWindow(parent, wxPU_CONTAINS_CONTROLS | wxBORDER_NONE) {}
    bool AcceptsFocus() const override { return false; }
#ifdef __WXMSW__
    bool Show(bool show) override {
        if (!show) return wxPopupWindow::Show(false);
        const bool changed = wxWindowBase::Show(true);
        if (changed) {
            ::ShowWindow(static_cast<HWND>(GetHandle()), SW_SHOWNA);
            ::SetWindowPos(static_cast<HWND>(GetHandle()), HWND_NOTOPMOST, 0, 0, 0, 0,
                           SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return changed;
    }
    bool MSWHandleMessage(WXLRESULT* result, WXUINT message, WXWPARAM first, WXLPARAM second) override {
        if (message == WM_MOUSEACTIVATE) {
            *result = MA_NOACTIVATE;
            return true;
        }
        return wxPopupWindow::MSWHandleMessage(result, message, first, second);
    }
#endif
};
class CompletionPopup final : public EditorPopup {
public:
    explicit CompletionPopup(wxWindow* parent) : EditorPopup(parent) { SetName("Word completion"); }
};
class CompletionList final : public wxVListBox {
public:
    std::vector<wxString> labels;
    IListBoxDelegate* delegate = nullptr;
    int itemHeight = 1;
    explicit CompletionList(wxWindow* parent, int id)
        : wxVListBox(parent, id, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
        SetName("Completion candidates");
        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { Notify(ListBoxEvent::EventType::selectionChange); });
        Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { Notify(ListBoxEvent::EventType::doubleClick); });
        Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& event) {
            Measure();
            event.Skip();
        });
    }
    bool AcceptsFocus() const override { return false; }
    void SetFocus() override {
        // Completion keeps keyboard input and IME composition in the editor.
    }
    void Notify(ListBoxEvent::EventType type) {
        if (delegate) {
            ListBoxEvent event(type);
            delegate->ListNotify(&event);
        }
    }
    void Measure() {
        itemHeight = GetCharHeight() + 2 * FromDIP(2);
        RefreshAll();
    }

private:
    wxCoord OnMeasureItem(size_t) const override { return itemHeight; }
    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t item) const override {
        dc.SetFont(GetFont());
        dc.SetTextForeground(
            wxSystemSettings::GetColour(IsSelected(item) ? wxSYS_COLOUR_HIGHLIGHTTEXT : wxSYS_COLOUR_LISTBOXTEXT));
        dc.DrawText(labels[item], rect.x + FromDIP(2), rect.y + (rect.height - GetCharHeight()) / 2);
    }
};
class WxListBox final : public ListBox {
    CompletionList* list_ = nullptr;
    int rows_ = 8;
    Technology technology_ = Technology::Default;

public:
    void SetFont(std::shared_ptr<Font> font) noexcept override {
#ifdef __WXMSW__
        if (technology_ == Technology::DirectWrite)
            list_->SetFont(DirectWriteListFont(*font, *list_));
        else
#endif
            list_->SetFont(static_cast<WxFont*>(font.get())->font);
        list_->Measure();
    }
    void SCICALL Create(Window& parent, int id, Point, int, int, Scintilla::Technology technology) noexcept override {
        technology_ = technology;
        auto* popup = new CompletionPopup(Host(parent.GetID()));
        list_ = new CompletionList(popup, id);
        popup->Bind(wxEVT_MOUSEWHEEL, [list = list_](const wxMouseEvent& event) {
            wxMouseEvent routed(event);
            routed.SetEventObject(list);
            list->GetEventHandler()->ProcessEvent(routed);
        });
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(list_, 1, wxEXPAND | wxALL, popup->FromDIP(1));
        popup->SetSizer(sizer);
        wid = popup;
    }
    void SetAverageCharWidth(int, double) noexcept override {
        // GetDesiredRect measures the actual labels using the native list font.
    }
    void SetVisibleRows(int rows) noexcept override { rows_ = rows; }
    int GetVisibleRows() const noexcept override { return rows_; }
    PRectangle GetDesiredRect() override {
        int width = list_->GetCharWidth() * 3;
        for (const auto& label : list_->labels)
            width = std::max(width, list_->GetTextExtent(label).x);
        width += list_->GetCharWidth() * 3 + CaretFromEdge() * 2;
        if (Length() > rows_) width += wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, list_);
        return PRectangle(0, 0, width, std::min(Length(), rows_) * list_->itemHeight + 2 * list_->FromDIP(1));
    }
    int CaretFromEdge() const noexcept override { return list_->FromDIP(3); }
    void Clear() noexcept override {
        list_->labels.clear();
        list_->SetItemCount(0);
    }
    int Length() const noexcept override { return static_cast<int>(list_->labels.size()); }
    void Select(int item) override {
        list_->SetSelection(item);
        list_->Notify(ListBoxEvent::EventType::selectionChange);
    }
    int GetSelection() const noexcept override { return list_->GetSelection(); }
    std::string GetValue(int item) const override { return list_->labels[item].ToStdString(wxConvUTF8); }
    void RegisterImage(int, const char*) override {
        // This text-only candidate list does not retain registered images.
    }
    void RegisterRGBAImage(int, int, int, const unsigned char*) override {
        // This text-only candidate list does not retain registered images.
    }
    void ClearRegisteredImages() noexcept override {
        // There are no retained candidate images to release.
    }
    void SetDelegate(IListBoxDelegate* delegate) noexcept override { list_->delegate = delegate; }
    void SetList(const char* value, char separator, char typeSeparator) override {
        Clear();
        // ListBoxX::SetList uses literal separators and the final type marker.
        // A backslash at the end of a path cannot escape the next separator.
        std::string_view items(value ? value : "");
        for (;;) {
            const auto end = items.find(separator);
            const auto item = items.substr(0, end);
            const auto label = AutoComplete::ItemLabel(item, typeSeparator);
            list_->labels.push_back(wxString::FromUTF8(label.data(), label.size()));
            if (end == items.npos) break;
            items.remove_prefix(end + 1);
        }
        list_->SetItemCount(list_->labels.size());
        list_->Measure();
    }
    void SCICALL SetOptions(const ListOptions&) noexcept override {
        // The native text-only list uses system selection colors and its own metrics.
    }
};
std::unique_ptr<ListBox> ListBox::Allocate() {
    return std::make_unique<WxListBox>();
}
// Same batch bookkeeping as ScintillaWin, with wx redraw suspension.
void Editor::BeginBatchUpdate() noexcept {
    if (++batchUpdateDepth == 1) {
        batchUpdateState.modEventMask = modEventMask;
        modEventMask = Scintilla::ModificationFlags::None;
        batchUpdateState.actions = pdoc->UndoActions();
        batchUpdateState.lines = pdoc->LinesTotal();
        Host(wMain.GetID())->Freeze();
    }
}
void Editor::EndBatchUpdate() noexcept {
    if (--batchUpdateDepth == 0) {
        modEventMask = batchUpdateState.modEventMask;
        Host(wMain.GetID())->Thaw();
        wMain.InvalidateAll();
        if (batchUpdateState.actions != pdoc->UndoActions()) {
            Scintilla::NotificationData notice{};
            notice.nmhdr.code = Scintilla::Notification::Modified;
            notice.linesAdded = pdoc->LinesTotal() - batchUpdateState.lines;
            NotifyParent(notice);
        }
    }
}
void Menu::CreatePopUp() noexcept {
    // Original-core popup menus are outside the currently supported host UI.
}
void Menu::Destroy() noexcept {
    // This original-core menu adapter owns no host menu resources.
}
void SCICALL Menu::Show(Point, const Window&) noexcept {
    // Original-core popup menus are outside the currently supported host UI.
}
int64_t QueryPerformanceFrequency() noexcept {
    return std::nano::den;
}
int64_t QueryPerformanceCounter() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
namespace Platform {
ColourRGBA Chrome() noexcept {
    const auto colour = wxSystemSettings::GetColour(wxSYS_COLOUR_3DFACE);
    return ColourRGBA(colour.Red(), colour.Green(), colour.Blue());
}
ColourRGBA ChromeHighlight() noexcept {
    const auto colour = wxSystemSettings::GetColour(wxSYS_COLOUR_3DHIGHLIGHT);
    return ColourRGBA(colour.Red(), colour.Green(), colour.Blue());
}
const char* DefaultFont() noexcept {
#ifdef _WIN32
    return "Consolas";
#else
    return "monospace";
#endif
}
int DefaultFontSize() noexcept {
    return 12;
}
unsigned int DoubleClickTime() noexcept {
    constexpr unsigned int fallbackMilliseconds = 500;
    const int interval = wxSystemSettings::GetMetric(wxSYS_DCLICK_MSEC);
    return interval > 0 ? static_cast<unsigned int>(interval) : fallbackMilliseconds;
}
void DebugDisplay(const char* s) noexcept {
    std::fputs(s, stderr);
}
void DebugPrintf(const char* fmt, ...) noexcept {
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
}
bool ShowAssertionPopUps(bool value) noexcept {
    return value;
}
[[noreturn]] void Assert(const char* c, const char* file, int line) noexcept {
    DiagnosticPrint::Print(stderr, "{}:{:d}: {}\n", file, line, c);
    std::abort();
}
} // namespace Platform
} // namespace Scintilla::Internal

class EditorControl::Core::CallTipPopup final : public Scintilla::Internal::EditorPopup {
public:
    explicit CallTipPopup(Core& core) : EditorPopup(&core.window_), core_(&core) {
        SetName("Color CallTip");
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &CallTipPopup::Paint, this);
        Bind(wxEVT_LEFT_DOWN, [this](const wxMouseEvent& event) {
            if (!core_) return;
            core_->ct.MouseClick(Scintilla::Internal::Point(event.GetX(), event.GetY()));
            core_->CallTipClick();
        });
    }

    void Detach() noexcept { core_ = nullptr; }

private:
    void Paint(wxPaintEvent&) {
        wxPaintDC dc(this);
        if (!core_) return;
        core_->RunNativeOperation([this, &dc] {
            auto surface = Scintilla::Internal::Surface::Allocate(core_->technology);
            surface->Init(&dc, this);
            if (!surface->Initialised())
                throw Scintilla::Internal::NativeDrawingError("CallTip drawing target unavailable");
            surface->SetMode({Scintilla::CpUtf8});
            auto& tip = core_->ct;
            wxON_BLOCK_EXIT_OBJ2(tip, Scintilla::Internal::CallTip::SetForeBack, tip.colourUnSel, tip.colourBG);
            if (const auto& preview = core_->window_.colorCallTip_) {
                // CallTipSetBack and CallTipSetFore also overwrite the
                // editor's CallTip style. Only this paint uses the swatch.
                using Scintilla::Internal::ColourRGBA;
                const intptr_t color = preview->color;
                tip.SetForeBack(ColourRGBA::FromIpRGB(~color), ColourRGBA::FromIpRGB(color));
            }
            tip.PaintCT(surface.get());
#ifdef __WXMSW__
            if (core_->technology == Scintilla::Technology::DirectWrite &&
                !Scintilla::Internal::FinishDirectWriteDrawing(*surface))
                Refresh(false);
#endif
        });
    }

    Core* core_;
};

void SCICALL EditorControl::Core::CreateCallTipWindow(Scintilla::Internal::PRectangle) noexcept {
    if (ct.wCallTip.Created()) return;
    RunNativeOperation([this] {
        auto* popup = new CallTipPopup(*this);
        ct.wCallTip = popup;
        ct.wDraw = popup;
    });
}

void EditorControl::Core::DestroyCallTipWindow() noexcept {
    if (!ct.wCallTip.Created()) return;
    static_cast<CallTipPopup*>(ct.wCallTip.GetID())->Detach();
    ct.wCallTip.Destroy();
    ct.wDraw = nullptr;
}
