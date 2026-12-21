#include "editor/platform/text_measurement.h"
#include "core_headers.h"
#include "utf8_scalar.h"
#include "editor/display_units.h"
#include "editor/platform/native_drawing_error.h"
#include <wx/dc.h>
#include <wx/font.h>
#include <wx/fontutil.h>
#include <wx/display.h>
#include <wx/graphics.h>
#include <gtk/gtk.h>
#include <pango/pangocairo.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace Scintilla::Internal {
namespace {
constexpr size_t Utf8MaximumBytes = 6;
template <typename T> struct ObjectUnref {
    void operator()(T* object) const { g_object_unref(object); }
};
template <typename T> using ObjectPtr = std::unique_ptr<T, ObjectUnref<T>>;
using FontDescription = std::unique_ptr<PangoFontDescription, decltype(&pango_font_description_free)>;
using FontOptions = std::unique_ptr<cairo_font_options_t, decltype(&cairo_font_options_destroy)>;
using LayoutIterator = std::unique_ptr<PangoLayoutIter, decltype(&pango_layout_iter_free)>;

struct WorkerState {
    ObjectPtr<PangoFontMap> map;
    ObjectPtr<PangoContext> context;
    ObjectPtr<PangoLayout> layout;
    std::unique_ptr<WorkerState> next;
    uint64_t snapshot = 0;

    WorkerState(cairo_font_type_t type, double resolution) : map(pango_cairo_font_map_new_for_font_type(type)) {
        if (!map) throw NativeDrawingError("The native Pango measurement font map is unavailable");
        pango_cairo_font_map_set_resolution(PANGO_CAIRO_FONT_MAP(map.get()), resolution);
        context.reset(pango_font_map_create_context(map.get()));
        layout.reset(pango_layout_new(context.get()));
    }
};

struct WorkerPool {
    const cairo_font_type_t type;
    const double resolution;
    std::mutex mutex;
    std::unique_ptr<WorkerState> idle;

    WorkerPool(cairo_font_type_t type_, double resolution_) : type(type_), resolution(resolution_) {}
    std::unique_ptr<WorkerState> Acquire() {
        {
            const std::lock_guard lock(mutex);
            if (idle) {
                auto state = std::move(idle);
                idle = std::move(state->next);
                return state;
            }
        }
        return std::make_unique<WorkerState>(type, resolution);
    }
    void Release(std::unique_ptr<WorkerState> state) {
        const std::lock_guard lock(mutex);
        state->next = std::move(idle);
        idle = std::move(state);
    }
};

std::shared_ptr<WorkerPool> MeasurementPool(PangoFontMap* source) {
    // Only GUI-thread construction inspects the source. Each borrowed worker
    // state owns a separate native font map/context/layout with exclusive use.
    struct Cache {
        PangoFontMap* source = nullptr;
        guint serial = 0;
        double resolution = 0;
        std::shared_ptr<WorkerPool> pool;
    };
    static thread_local Cache cache;
    const auto serial = pango_font_map_get_serial(source);
    const auto resolution = pango_cairo_font_map_get_resolution(PANGO_CAIRO_FONT_MAP(source));
    if (cache.source != source || cache.serial != serial || cache.resolution != resolution) {
        auto pool =
            std::make_shared<WorkerPool>(pango_cairo_font_map_get_font_type(PANGO_CAIRO_FONT_MAP(source)), resolution);
        cache = {source, serial, resolution, std::move(pool)};
    }
    return cache.pool;
}

WorkerState& ThreadState(const std::shared_ptr<WorkerPool>& pool) {
    struct Lease {
        std::shared_ptr<WorkerPool> owner;
        std::unique_ptr<WorkerState> state;
        explicit Lease(std::shared_ptr<WorkerPool> pool_) : owner(std::move(pool_)), state(owner->Acquire()) {}
        ~Lease() { owner->Release(std::move(state)); }
    };
    // Linux's original async workers are short-lived. Return their states to
    // the GUI-owned pool at thread exit so subsequent jobs keep native caches.
    static thread_local std::unique_ptr<Lease> lease;
    if (!lease || lease->owner != pool) {
        lease.reset();
        lease = std::make_unique<Lease>(pool);
    }
    return *lease->state;
}

struct Characters {
    std::string text;
    size_t count = 0;
};

Characters Decode(std::string_view text, bool utf8) {
    if (text.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        throw std::length_error("Pango text measurement exceeds its native length limit");
    Characters characters;
    if (utf8) {
        // Validate each NUL-delimited piece because GLib's bounded validator
        // treats an embedded NUL as invalid UTF-8.
        for (size_t start = 0; start < text.size();) {
            const auto nul = text.find('\0', start);
            const auto end = nul == std::string_view::npos ? text.size() : nul;
            const auto length = static_cast<gssize>(end - start);
            if (!g_utf8_validate(text.data() + start, length, nullptr)) {
                characters.text = WindowsUtf8::ReplaceInvalid(text);
                characters.count =
                    static_cast<size_t>(std::count_if(characters.text.begin(), characters.text.end(),
                                                      [](unsigned char ch) { return (ch & 0xc0) != 0x80; }));
                break;
            }
            characters.count += static_cast<size_t>(g_utf8_strlen(text.data() + start, length));
            if (nul == std::string_view::npos) break;
            ++characters.count;
            start = end + 1;
        }
        if (characters.text.empty()) characters.text.assign(text);
    } else {
        // wxString::From8BitData maps each byte directly to its Latin-1 value.
        characters.count = text.size();
        characters.text.reserve(text.size());
        for (const unsigned char character : text) {
            std::array<char, Utf8MaximumBytes> encoded;
            const auto length = g_unichar_to_utf8(character, encoded.data());
            characters.text.append(encoded.data(), static_cast<size_t>(length));
        }
    }
    if (characters.text.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        throw std::length_error("Pango text measurement exceeds its native length limit");
    return characters;
}

// Match wxCairoContext::GetPartialTextExtents in wxWidgets 3.3.3, including
// its compact cursor-cluster array and padding to the Unicode character count.
std::vector<int> PartialExtents(PangoLayout* layout, size_t characterCount, bool printableAscii) {
    std::vector<int> extents;
    int width = 0;
    if (pango_layout_get_character_count(layout)) {
        int attributeCount = 0;
        const auto* attributes = pango_layout_get_log_attrs_readonly(layout, &attributeCount);
        LayoutIterator iterator(pango_layout_get_iter(layout), &pango_layout_iter_free);
        int byteIndex = 0;
        PangoRectangle rectangle;
        for (int character = 1; pango_layout_iter_next_char(iterator.get()); ++character) {
            if (character >= attributeCount)
                throw NativeDrawingError("Pango layout character attributes do not match its text");
            byteIndex = pango_layout_iter_get_index(iterator.get());
            if (!attributes[character].is_cursor_position) continue;
            // Printable ASCII has one cursor position per character. Reuse the
            // iterator's rectangle instead of rescanning the run for every byte.
            // Grapheme and control-character rectangles retain wxCairo's path.
            if (printableAscii)
                pango_layout_iter_get_char_extents(iterator.get(), &rectangle);
            else
                pango_layout_index_to_pos(layout, byteIndex, &rectangle);
            width = rectangle.width < 0 ? rectangle.x + rectangle.width : rectangle.x;
            extents.push_back(PANGO_PIXELS(width));
        }
        pango_layout_index_to_pos(layout, byteIndex, &rectangle);
        width = rectangle.width < 0 ? rectangle.x : rectangle.x + rectangle.width;
        extents.push_back(PANGO_PIXELS(width));
    }
    extents.resize(characterCount, PANGO_PIXELS(width));
    return extents;
}
} // namespace

struct MeasurementFont::Data {
    FontDescription description{nullptr, &pango_font_description_free};
    PangoLanguage* language = nullptr;
    std::unique_ptr<PangoAttrList, decltype(&pango_attr_list_unref)> attributes{nullptr, &pango_attr_list_unref};
};

MeasurementFont::MeasurementFont(const wxFont& font, std::string_view locale) : data_(std::make_unique<Data>()) {
    const auto* info = font.GetNativeFontInfo();
    if (!info || !info->description) throw NativeDrawingError("The native measurement font is unavailable");
    data_->description.reset(pango_font_description_copy(info->description));
    if (!locale.empty()) {
        data_->language = pango_language_from_string(std::string(locale).c_str());
        data_->attributes.reset(pango_attr_list_new());
        pango_attr_list_insert(data_->attributes.get(), pango_attr_language_new(data_->language));
    }
}

MeasurementFont::~MeasurementFont() = default;

struct TextMeasurement::Data {
    std::shared_ptr<WorkerPool> pool;
    FontOptions options{nullptr, &cairo_font_options_destroy};
    std::optional<PangoMatrix> matrix;
    double resolution = 0;
    PangoDirection direction{};
    PangoGravity gravity{};
    PangoGravityHint gravityHint{};
    gboolean rounded = true;
    PangoLanguage* language = nullptr;
    double fontScale = 1;
    float printerPointAdjustment = 0;
    const uint64_t serial = NextSerial();

    static uint64_t NextSerial() {
        static std::atomic<uint64_t> next{1};
        return next.fetch_add(1);
    }
    WorkerState& Context() const {
        auto& worker = ThreadState(pool);
        if (worker.snapshot != serial) {
            pango_cairo_context_set_resolution(worker.context.get(), resolution);
            pango_context_set_matrix(worker.context.get(), matrix ? &*matrix : nullptr);
            pango_context_set_base_dir(worker.context.get(), direction);
            pango_context_set_base_gravity(worker.context.get(), gravity);
            pango_context_set_gravity_hint(worker.context.get(), gravityHint);
            pango_context_set_round_glyph_positions(worker.context.get(), rounded);
            pango_context_set_language(worker.context.get(), language);
            pango_cairo_context_set_font_options(worker.context.get(), options.get());
            pango_layout_context_changed(worker.layout.get());
            worker.snapshot = serial;
        }
        return worker;
    }

    void Snapshot(PangoContext* source) {
        if (!source) throw NativeDrawingError("The native Pango measurement context is unavailable");
        auto* fontMap = pango_context_get_font_map(source);
        if (!fontMap) throw NativeDrawingError("The native Pango measurement font map is unavailable");
        pool = MeasurementPool(fontMap);
        resolution = pango_cairo_context_get_resolution(source);
        if (const auto* transform = pango_context_get_matrix(source)) matrix = *transform;
        direction = pango_context_get_base_dir(source);
        gravity = pango_context_get_base_gravity(source);
        gravityHint = pango_context_get_gravity_hint(source);
        rounded = pango_context_get_round_glyph_positions(source);
        language = pango_context_get_language(source);
    }

    void SetText(WorkerState& worker, const MeasurementFont::Data& font, const Characters& characters) const {
        FontDescription scaled(nullptr, &pango_font_description_free);
        const auto* description = font.description.get();
        if (fontScale != 1 || printerPointAdjustment != 0) {
            scaled.reset(pango_font_description_copy(description));
            // wxFont::Scaled(float) scales fractional points, then rounds back
            // to Pango units with wxRound(), even for an absolute-size font.
            const double points = static_cast<double>(pango_font_description_get_size(description)) / PANGO_SCALE;
            auto size = static_cast<int>(std::lround(points * fontScale * PANGO_SCALE));
            // The printer DC truncates its adjustment after wxFont has rounded.
            if (printerPointAdjustment != 0) size = static_cast<int>(static_cast<float>(size) * printerPointAdjustment);
            pango_font_description_set_size(scaled.get(), size);
            description = scaled.get();
        }
        pango_layout_set_font_description(worker.layout.get(), description);
        pango_layout_set_attributes(worker.layout.get(), font.attributes.get());
        pango_layout_set_text(worker.layout.get(), characters.text.data(), static_cast<int>(characters.text.size()));
    }
};

TextMeasurement::TextMeasurement(wxDC& dc) : data_(std::make_unique<Data>()) {
    auto* graphics = dc.GetGraphicsContext();
    auto* cairo = graphics ? static_cast<cairo_t*>(graphics->GetNativeContext()) : nullptr;
    if (!cairo || cairo_status(cairo) != CAIRO_STATUS_SUCCESS)
        throw NativeDrawingError("The native Cairo measurement context is unavailable");

    ObjectPtr<PangoContext> source(pango_cairo_create_context(cairo));
    data_->Snapshot(source.get());

    // pango_cairo_context_get_font_options omits the target surface options.
    // Merge both sources exactly as pango_cairo_update_context does internally.
    FontOptions options(cairo_font_options_create(), &cairo_font_options_destroy);
    FontOptions explicitOptions(cairo_font_options_create(), &cairo_font_options_destroy);
    cairo_surface_get_font_options(cairo_get_target(cairo), options.get());
    cairo_get_font_options(cairo, explicitOptions.get());
    if (cairo_font_options_status(explicitOptions.get()) != CAIRO_STATUS_SUCCESS)
        throw NativeDrawingError("The native Cairo measurement context font options are unavailable");
    cairo_font_options_merge(options.get(), explicitOptions.get());
    if (cairo_font_options_status(options.get()) != CAIRO_STATUS_SUCCESS)
        throw NativeDrawingError("The native Cairo measurement font options are unavailable");
    data_->options = std::move(options);

    auto* screen = gdk_screen_get_default();
    data_->fontScale = screen ? static_cast<float>(gdk_screen_get_resolution(screen) / DisplayUnits::DefaultDpi) : 1;
}

TextMeasurement::TextMeasurement(GtkPrintContext& printer, int fontDpi) : data_(std::make_unique<Data>()) {
    // Match wxGtkPrinterDC's Pango layout, including GTK's print resolution and
    // disabled hint metrics. Snapshot it here, before the workers use it.
    const ObjectPtr<PangoLayout> layout(gtk_print_context_create_pango_layout(&printer));
    if (!layout) throw NativeDrawingError("The native Pango printer layout is unavailable");
    auto* source = pango_layout_get_context(layout.get());
    data_->Snapshot(source);
    const auto* options = pango_cairo_context_get_font_options(source);
    if (options) data_->options.reset(cairo_font_options_copy(options));
    // FontForPrinter and wxGtkPrinterDCImpl::SetFont respectively apply these
    // factors; capture both to reproduce their rounding on the workers.
    const auto screenDpi = wxDisplay::GetStdPPIValue();
    data_->fontScale = static_cast<double>(fontDpi) / screenDpi;
    data_->printerPointAdjustment = static_cast<float>(screenDpi) / DisplayUnits::PointsPerInch;
}

TextMeasurement::~TextMeasurement() = default;

namespace {
using Attributes = std::unique_ptr<PangoAttrList, decltype(&pango_attr_list_unref)>;
struct ScreenCharacter {
    size_t sourceStart;
    size_t sourceEnd;
    int nativeStart;
    int nativeEnd;
    double representation;
    bool tab;
};

int PangoUnits(double pixels) noexcept {
    const auto units = std::round(pixels * PANGO_SCALE);
    return static_cast<int>(std::clamp(units, static_cast<double>(std::numeric_limits<int>::min()),
                                       static_cast<double>(std::numeric_limits<int>::max())));
}

class PangoScreenLineLayout final : public IScreenLineLayout {
public:
    PangoScreenLineLayout(ObjectPtr<PangoLayout> layout, std::string text, std::vector<ScreenCharacter> characters,
                          size_t sourceLength, cairo_t* target, double width, double height, bool rightToLeft)
        : layout_(std::move(layout)), text_(std::move(text)), characters_(std::move(characters)),
          sourceLength_(sourceLength), target_(target), height_(height) {
        int nativeWidth = 0;
        pango_layout_get_size(layout_.get(), &nativeWidth, nullptr);
        offset_ = rightToLeft ? std::max(0.0, width - static_cast<double>(nativeWidth) / PANGO_SCALE) : 0;
        int attributeCount = 0;
        const auto* attributes = pango_layout_get_log_attrs_readonly(layout_.get(), &attributeCount);
        const char* position = text_.data();
        for (int character = 0; character < attributeCount; ++character) {
            if (attributes[character].is_cursor_position)
                cursorBytes_.push_back(static_cast<int>(position - text_.data()));
            if (position < text_.data() + text_.size()) position = g_utf8_next_char(position);
        }
    }

    size_t PositionFromX(XYPOSITION xDistance, bool charPosition) override {
        int index = 0, trailing = 0;
        pango_layout_xy_to_index(layout_.get(), PangoUnits(xDistance - offset_), 0, &index, &trailing);
        index = std::clamp(index, 0, static_cast<int>(text_.size()));
        const char* position = text_.data() + index;
        if (!charPosition)
            while (trailing-- > 0 && position < text_.data() + text_.size())
                position = g_utf8_next_char(position);
        const auto native = CursorBoundary(static_cast<int>(position - text_.data()));
        return SourcePosition(native);
    }

    XYPOSITION XFromPosition(size_t position) noexcept override {
        auto* line = pango_layout_get_line_readonly(layout_.get(), 0);
        if (!line) return offset_;
        int x = 0;
        pango_layout_line_index_to_x(line, CursorBoundary(NativePosition(position)), false, &x);
        return offset_ + static_cast<double>(x) / PANGO_SCALE;
    }

    std::vector<Interval> FindRangeIntervals(size_t start, size_t end) override {
        std::vector<Interval> result;
        if (start >= end) return result;
        auto* line = pango_layout_get_line_readonly(layout_.get(), 0);
        if (!line) return result;
        int* ranges = nullptr;
        int count = 0;
        pango_layout_line_get_x_ranges(line, NativePosition(start), NativePosition(end), &ranges, &count);
        const std::unique_ptr<int, decltype(&g_free)> ownedRanges(ranges, &g_free);
        result.reserve(count);
        for (int range = 0; range < count; ++range) {
            const size_t index = 2 * static_cast<size_t>(range);
            result.push_back({offset_ + static_cast<double>(ranges[index]) / PANGO_SCALE,
                              offset_ + static_cast<double>(ranges[index + 1]) / PANGO_SCALE});
        }
        return result;
    }

    bool DrawText(Point origin, XYPOSITION baseline, size_t start, size_t end, ColourRGBA foreground) override {
        const auto intervals = FindRangeIntervals(start, end);
        if (intervals.empty()) return true;
        cairo_save(target_);
        for (const auto interval : intervals)
            cairo_rectangle(target_, origin.x + interval.left, origin.y, interval.Width(), height_);
        cairo_clip(target_);
        cairo_set_operator(target_, CAIRO_OPERATOR_OVER);
        constexpr double ColourMaximum = 255;
        cairo_set_source_rgba(target_, foreground.GetRed() / ColourMaximum, foreground.GetGreen() / ColourMaximum,
                              foreground.GetBlue() / ColourMaximum, foreground.GetAlpha() / ColourMaximum);
        cairo_move_to(target_, origin.x + offset_,
                      baseline - static_cast<double>(pango_layout_get_baseline(layout_.get())) / PANGO_SCALE);
        pango_cairo_show_layout(target_, layout_.get());
        cairo_restore(target_);
        return true;
    }

private:
    int NativePosition(size_t position) const noexcept {
        if (position >= sourceLength_) return static_cast<int>(text_.size());
        const auto found = std::upper_bound(
            characters_.begin(), characters_.end(), position,
            [](size_t value, const ScreenCharacter& character) { return value < character.sourceStart; });
        return found == characters_.begin() ? 0 : std::prev(found)->nativeStart;
    }
    size_t SourcePosition(int position) const noexcept {
        if (position >= static_cast<int>(text_.size())) return sourceLength_;
        const auto found =
            std::upper_bound(characters_.begin(), characters_.end(), position,
                             [](int value, const ScreenCharacter& character) { return value < character.nativeStart; });
        return found == characters_.begin() ? 0 : std::prev(found)->sourceStart;
    }
    int CursorBoundary(int position) const noexcept {
        const auto boundary = std::upper_bound(cursorBytes_.begin(), cursorBytes_.end(), position);
        return boundary == cursorBytes_.begin() ? 0 : *std::prev(boundary);
    }
    ObjectPtr<PangoLayout> layout_;
    const std::string text_;
    const std::vector<ScreenCharacter> characters_;
    const size_t sourceLength_;
    cairo_t* target_;
    double height_;
    double offset_ = 0;
    std::vector<int> cursorBytes_;
};
} // namespace

std::unique_ptr<IScreenLineLayout> TextMeasurement::Layout(wxDC& dc, const IScreenLine& line, bool rightToLeft,
                                                           const MeasurementFont& (*fontOf)(const Font*)) const {
    auto* cairo = static_cast<cairo_t*>(dc.GetImpl()->GetCairoContext());
    if (!cairo || cairo_status(cairo) != CAIRO_STATUS_SUCCESS)
        throw NativeDrawingError("The native Cairo screen-line context is unavailable");
    auto native = std::make_unique<WorkerState>(data_->pool->type, data_->pool->resolution);
    auto* context = native->context.get();
    pango_cairo_context_set_resolution(context, data_->resolution);
    pango_context_set_matrix(context, data_->matrix ? &*data_->matrix : nullptr);
    pango_context_set_base_dir(context, rightToLeft ? PANGO_DIRECTION_RTL : PANGO_DIRECTION_LTR);
    pango_context_set_base_gravity(context, data_->gravity);
    pango_context_set_gravity_hint(context, data_->gravityHint);
    pango_context_set_round_glyph_positions(context, data_->rounded);
    pango_context_set_language(context, data_->language);
    pango_cairo_context_set_font_options(context, data_->options.get());
    auto* layout = native->layout.get();
    pango_layout_set_auto_dir(layout, false);
    pango_layout_set_single_paragraph_mode(layout, true);
    // The core already chose this screen subline. Keep it unwrapped and apply
    // leading alignment ourselves while keeping long RTL lines reachable.
    pango_layout_set_width(layout, -1);

    const auto source = line.Text();
    if (source.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
        throw std::length_error("Pango screen-line text exceeds its native length limit");
    std::string text;
    std::vector<ScreenCharacter> characters;
    for (size_t position = 0; position < source.size();) {
        const auto value =
            g_utf8_get_char_validated(source.data() + position, static_cast<gssize>(source.size() - position));
        const bool valid = value != static_cast<gunichar>(-1) && value != static_cast<gunichar>(-2);
        const auto length =
            valid ? static_cast<size_t>(g_utf8_next_char(source.data() + position) - (source.data() + position)) : 1;
        const auto start = text.size();
        const bool tab = source[position] == '\t';
        // Pango handles horizontal tabs before shape attributes. Vertical tab
        // has the same bidi segment-separator class but accepts our exact shape
        // width in single-paragraph mode. SOH similarly preserves NUL's BN class.
        if (tab)
            text += '\v';
        else if (source[position] == '\0')
            text += '\x01';
        else if (!valid)
            text += "\xef\xbf\xbc";
        else
            text.append(source.substr(position, length));
        if (text.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
            throw std::length_error("Pango screen-line representations exceed its native length limit");
        characters.push_back({position, position + length, static_cast<int>(start), static_cast<int>(text.size()),
                              line.RepresentationWidth(position), tab});
        position += length;
    }
    Attributes attributes(pango_attr_list_new(), &pango_attr_list_unref);
    const auto addAttribute = [&attributes](PangoAttribute* attribute, const ScreenCharacter& character) {
        attribute->start_index = character.nativeStart;
        attribute->end_index = character.nativeEnd;
        pango_attr_list_insert(attributes.get(), attribute);
    };
    for (size_t index = 0; index < characters.size();) {
        auto character = characters[index];
        const auto& font = *fontOf(line.FontOfPosition(character.sourceStart)).data_;
        ++index;
        while (index < characters.size() &&
               fontOf(line.FontOfPosition(characters[index].sourceStart)).data_.get() == &font) {
            character.sourceEnd = characters[index].sourceEnd;
            character.nativeEnd = characters[index].nativeEnd;
            ++index;
        }
        FontDescription description(pango_font_description_copy(font.description.get()), &pango_font_description_free);
        if (data_->fontScale != 1 || data_->printerPointAdjustment != 0) {
            const double points = static_cast<double>(pango_font_description_get_size(description.get())) / PANGO_SCALE;
            auto size = static_cast<int>(std::lround(points * data_->fontScale * PANGO_SCALE));
            if (data_->printerPointAdjustment != 0)
                size = static_cast<int>(static_cast<float>(size) * data_->printerPointAdjustment);
            pango_font_description_set_size(description.get(), size);
        }
        addAttribute(pango_attr_font_desc_new(description.get()), character);
        if (font.language) addAttribute(pango_attr_language_new(font.language), character);
    }
    for (const auto& character : characters) {
        auto width = character.representation;
        if (character.tab && width == 0) {
            pango_layout_set_attributes(layout, attributes.get());
            pango_layout_set_text(layout, text.data(), character.nativeStart);
            int prefixWidth = 0;
            pango_layout_get_size(layout, &prefixWidth, nullptr);
            const double logicalAdvance = static_cast<double>(prefixWidth) / PANGO_SCALE;
            width = line.TabPositionAfter(logicalAdvance) - logicalAdvance;
        }
        if (width > 0) {
            const PangoRectangle ink{};
            const PangoRectangle logical{0, 0, PangoUnits(width), 0};
            addAttribute(pango_attr_shape_new(&ink, &logical), character);
        }
    }
    pango_layout_set_attributes(layout, attributes.get());
    pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
    return std::make_unique<PangoScreenLineLayout>(std::move(native->layout), std::move(text), std::move(characters),
                                                   source.size(), cairo, line.Width(), line.Height(), rightToLeft);
}

void TextMeasurement::MeasureWidths(const MeasurementFont& font, std::string_view text, bool utf8,
                                    double* positions) const {
    const auto characters = Decode(text, utf8);
    auto& worker = data_->Context();
    data_->SetText(worker, *font.data_, characters);
    const bool printableAscii = std::all_of(characters.text.begin(), characters.text.end(),
                                            [](unsigned char ch) { return ch >= ' ' && ch < 0x7f; });
    const auto extents = PartialExtents(worker.layout.get(), characters.count, printableAscii);
    std::vector<PangoLogAttr> cursorPositions;
    if (utf8 && !extents.empty() &&
        std::any_of(text.begin(), text.end(), [](unsigned char ch) { return ch >= 0x80; })) {
        cursorPositions.resize(characters.count + 1);
        pango_get_log_attrs(characters.text.data(), static_cast<int>(characters.text.size()), 0,
                            font.data_->language ? font.data_->language : data_->language, cursorPositions.data(),
                            static_cast<int>(cursorPositions.size()));
    }
    size_t character = 0;
    size_t cursorExtent = 0;
    for (size_t byte = 0; byte < text.size();) {
        const auto length = utf8 ? WindowsUtf8::ReadScalar(text.substr(byte)).consumed : 1;
        ++character;
        size_t extent = character - 1;
        if (!cursorPositions.empty()) {
            extent = cursorExtent;
            if (cursorPositions[character].is_cursor_position) ++cursorExtent;
        }
        const double width = extent < extents.size() ? extents[extent] : 0;
        std::fill_n(positions + byte, length, width);
        byte += length;
    }
}

double TextMeasurement::WidthText(const MeasurementFont& font, std::string_view text, bool utf8) const {
    const auto characters = Decode(text, utf8);
    auto& worker = data_->Context();
    data_->SetText(worker, *font.data_, characters);
    int width = 0;
    pango_layout_get_pixel_size(worker.layout.get(), &width, nullptr);
    return width;
}

void TextMeasurement::DrawText(wxDC& dc, const MeasurementFont& font, std::string_view text, bool utf8, int x,
                               int y) const {
    auto* cairo = static_cast<cairo_t*>(dc.GetImpl()->GetCairoContext());
    if (!cairo || cairo_status(cairo) != CAIRO_STATUS_SUCCESS)
        throw NativeDrawingError("The native Cairo text drawing context is unavailable");
    const auto characters = Decode(text, utf8);
    auto& worker = data_->Context();
    data_->SetText(worker, *font.data_, characters);
    const auto colour = dc.GetTextForeground();
    cairo_save(cairo);
    cairo_set_operator(cairo, CAIRO_OPERATOR_OVER);
    cairo_set_source_rgba(cairo, colour.Red() / 255.0, colour.Green() / 255.0, colour.Blue() / 255.0,
                          colour.Alpha() / 255.0);
    cairo_move_to(cairo, x, y);
    pango_cairo_show_layout(cairo, worker.layout.get());
    cairo_restore(cairo);
}
} // namespace Scintilla::Internal
