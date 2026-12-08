#pragma once

// Independent native reference: no product layout or measurement helpers.
#include <pango/pangocairo.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace PangoReference {
struct Hit {
    double x;
    size_t position;
    double caretX = 0;
};
struct Range {
    double left;
    double right;
};
struct Line {
    std::vector<bool> inkColumns;
    double first = 0;
    double hebrew = 0;
    double firstCharacterWidth = 0;
    double baseline = 0;
    double resetX = 0;
    std::vector<Hit> hits;
    std::vector<Range> selection;
};
inline Line Shape(std::string_view text, int width, int height, int tabCharacters = 0, bool clusters = false,
                  bool styled = false, bool boundaries = false, PangoDirection direction = PANGO_DIRECTION_RTL) {
    auto* image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    auto* cairo = cairo_create(image);
    cairo_set_source_rgb(cairo, 1, 1, 1);
    cairo_paint(cairo);
    auto* context = pango_cairo_create_context(cairo);
    pango_cairo_context_set_resolution(context, 96);
    pango_context_set_base_dir(context, direction);
    auto* layout = pango_layout_new(context);
    pango_layout_set_auto_dir(layout, false);
    auto* font = pango_font_description_from_string("DejaVu Sans 12");
    pango_layout_set_font_description(layout, font);
    if (styled) {
        auto* emphasis = pango_font_description_from_string("DejaVu Serif Bold 16");
        auto* attributes = pango_attr_list_new();
        auto* attribute = pango_attr_font_desc_new(emphasis);
        attribute->start_index = 4;
        attribute->end_index = 14;
        pango_attr_list_insert(attributes, attribute);
        pango_layout_set_attributes(layout, attributes);
        pango_attr_list_unref(attributes);
        pango_font_description_free(emphasis);
    }
    if (tabCharacters) {
        pango_layout_set_text(layout, " ", 1);
        int spaceWidth = 0;
        pango_layout_get_size(layout, &spaceWidth, nullptr);
        auto* tabs = pango_tab_array_new(1, false);
        pango_tab_array_set_tab(tabs, 0, PANGO_TAB_LEFT, tabCharacters * spaceWidth);
        pango_layout_set_tabs(layout, tabs);
        pango_tab_array_free(tabs);
    }
    pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
    pango_layout_set_width(layout, width * PANGO_SCALE);
    pango_layout_set_alignment(layout, direction == PANGO_DIRECTION_RTL ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
    cairo_set_source_rgb(cairo, 0, 0, 0);
    pango_cairo_show_layout(cairo, layout);
    cairo_surface_flush(image);
    Line result;
    result.inkColumns.resize(width);
    const auto* pixels = cairo_image_surface_get_data(image);
    const auto stride = cairo_image_surface_get_stride(image);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            if (pixels[y * stride + x * 4] < 128 && pixels[y * stride + x * 4 + 1] < 128 &&
                pixels[y * stride + x * 4 + 2] < 128)
                result.inkColumns[x] = true;
    PangoRectangle first{}, hebrew{}, next{};
    pango_layout_index_to_pos(layout, 0, &first);
    pango_layout_index_to_pos(layout, styled ? 6 : 4, &hebrew);
    pango_layout_index_to_pos(layout, static_cast<int>(g_utf8_next_char(text.data()) - text.data()), &next);
    result.first = static_cast<double>(first.x) / PANGO_SCALE;
    result.hebrew = static_cast<double>(hebrew.x) / PANGO_SCALE;
    result.firstCharacterWidth = static_cast<double>(next.x - first.x) / PANGO_SCALE;
    result.baseline = static_cast<double>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
    PangoRectangle reset{};
    pango_layout_index_to_pos(layout, 2, &reset);
    result.resetX = static_cast<double>(reset.x + reset.width / 4) / PANGO_SCALE;
    if (tabCharacters) {
        PangoRectangle tab{};
        pango_layout_index_to_pos(layout, 3, &tab);
        for (const double fraction : {0.25, 0.75}) {
            const int x = tab.x + tab.width * fraction;
            int index = 0, trailing = 0;
            pango_layout_xy_to_index(layout, x, 0, &index, &trailing);
            const auto* insertion = g_utf8_offset_to_pointer(text.data() + index, trailing);
            result.hits.push_back({static_cast<double>(x) / PANGO_SCALE, static_cast<size_t>(insertion - text.data())});
        }
    }
    if (clusters) {
        for (const std::string_view cluster : {"á", "👩‍💻", "لا"}) {
            const auto start = text.find(cluster);
            if (start == std::string_view::npos)
                throw std::runtime_error("independent cluster sample contains its span");
            int* ranges = nullptr;
            int count = 0;
            pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(layout, 0), start, start + cluster.size(),
                                           &ranges, &count);
            for (int range = 0; range < count; ++range)
                for (const double fraction : {0.25, 0.75}) {
                    // Query the same integer logical pixel that the native pointer can deliver.
                    const int x = static_cast<int>(std::ceil(
                                      (ranges[2 * range] + (ranges[2 * range + 1] - ranges[2 * range]) * fraction) /
                                      PANGO_SCALE)) *
                                  PANGO_SCALE;
                    int index = 0, trailing = 0;
                    pango_layout_xy_to_index(layout, x, 0, &index, &trailing);
                    const auto* insertion = g_utf8_offset_to_pointer(text.data() + index, trailing);
                    result.hits.push_back(
                        {static_cast<double>(x) / PANGO_SCALE, static_cast<size_t>(insertion - text.data())});
                }
            g_free(ranges);
        }
    }
    if (styled) {
        int* ranges = nullptr;
        int count = 0;
        pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(layout, 0), 2, 8, &ranges, &count);
        for (int range = 0; range < count; ++range) {
            const double left = static_cast<double>(ranges[2 * range]) / PANGO_SCALE;
            const double right = static_cast<double>(ranges[2 * range + 1]) / PANGO_SCALE;
            if (!result.selection.empty() && result.selection.back().right == left)
                result.selection.back().right = right;
            else
                result.selection.push_back({left, right});
        }
        g_free(ranges);
    }
    if (boundaries) {
        for (const size_t character : {size_t{0}, text.find_last_not_of(' ')}) {
            PangoRectangle rectangle{};
            pango_layout_index_to_pos(layout, static_cast<int>(character), &rectangle);
            for (const double fraction : {0.25, 0.75}) {
                const int x = rectangle.x + rectangle.width * fraction;
                int index = 0, trailing = 0;
                pango_layout_xy_to_index(layout, x, 0, &index, &trailing);
                const auto* insertion = g_utf8_offset_to_pointer(text.data() + index, trailing);
                const size_t position = static_cast<size_t>(insertion - text.data());
                PangoRectangle caret{};
                pango_layout_index_to_pos(layout, static_cast<int>(position), &caret);
                result.hits.push_back(
                    {static_cast<double>(x) / PANGO_SCALE, position, static_cast<double>(caret.x) / PANGO_SCALE});
            }
        }
    }
    pango_font_description_free(font);
    g_object_unref(layout);
    g_object_unref(context);
    cairo_destroy(cairo);
    cairo_surface_destroy(image);
    return result;
}
inline constexpr int WrappedViewportPixels = 150;
inline constexpr std::array<size_t, 4> WrappedSourceBoundaries{0, 13, 26, 38};
inline std::vector<Line> Wrapped(std::string_view text, int height) {
    if (text != "abcאבג123 DEFדהו456 ghiזחט789")
        throw std::runtime_error("independent wrap oracle uses its fixed source sample");
    auto* fontMap = pango_cairo_font_map_new();
    auto* context = pango_font_map_create_context(fontMap);
    pango_cairo_context_set_resolution(context, 96);
    auto* layout = pango_layout_new(context);
    auto* font = pango_font_description_from_string("DejaVu Sans 12");
    pango_layout_set_font_description(layout, font);
    std::vector<Line> result;
    bool widthsSeparate = true;
    constexpr int MinimumWrapGapPixels = 15;
    for (size_t line = 0; line + 1 < WrappedSourceBoundaries.size(); ++line) {
        const auto start = WrappedSourceBoundaries[line];
        const auto end = WrappedSourceBoundaries[line + 1];
        // The first two fixed spans include the separating U+0020 source byte.
        const auto subline = text.substr(start, end - start);
        pango_layout_set_text(layout, subline.data(), static_cast<int>(subline.size()));
        int width = 0;
        pango_layout_get_size(layout, &width, nullptr);
        widthsSeparate &= width <= (WrappedViewportPixels - MinimumWrapGapPixels) * PANGO_SCALE;
        if (line + 2 < WrappedSourceBoundaries.size()) {
            const auto pair = text.substr(start, WrappedSourceBoundaries[line + 2] - start);
            pango_layout_set_text(layout, pair.data(), static_cast<int>(pair.size()));
            pango_layout_get_size(layout, &width, nullptr);
            widthsSeparate &= width >= (WrappedViewportPixels + MinimumWrapGapPixels) * PANGO_SCALE;
        }
        result.push_back(Shape(subline, WrappedViewportPixels, height, 0, false, false, true));
    }
    pango_font_description_free(font);
    g_object_unref(layout);
    g_object_unref(context);
    g_object_unref(fontMap);
    if (!widthsSeparate)
        throw std::runtime_error("independent Pango widths establish the fixed one-word-per-row spans");
    return result;
}
struct ScrollCluster {
    double left;
    double right;
    std::array<Hit, 2> halves;
};
struct ScrollingLine {
    int width;
    Line shape;
    std::vector<ScrollCluster> clusters;
};
inline ScrollingLine Scrolling(std::string_view text, int height) {
    if (text != "abcאבג123 DEFדהו456 ghiזחט789")
        throw std::runtime_error("independent scroll oracle uses its fixed source sample");
    auto* fontMap = pango_cairo_font_map_new();
    auto* context = pango_font_map_create_context(fontMap);
    pango_cairo_context_set_resolution(context, 96);
    pango_context_set_base_dir(context, PANGO_DIRECTION_RTL);
    auto* layout = pango_layout_new(context);
    pango_layout_set_auto_dir(layout, false);
    pango_layout_set_single_paragraph_mode(layout, true);
    auto* font = pango_font_description_from_string("DejaVu Sans 12");
    pango_layout_set_font_description(layout, font);
    pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
    int units = 0;
    pango_layout_get_size(layout, &units, nullptr);
    const int width = (units + PANGO_SCALE - 1) / PANGO_SCALE;
    ScrollingLine result{width, Shape(text, width, height), {}};
    for (const char* character = text.data(); character < text.data() + text.size();
         character = g_utf8_next_char(character)) {
        const int index = static_cast<int>(character - text.data());
        PangoRectangle rectangle{};
        pango_layout_index_to_pos(layout, index, &rectangle);
        const auto left = std::min(rectangle.x, rectangle.x + rectangle.width);
        const auto right = std::max(rectangle.x, rectangle.x + rectangle.width);
        ScrollCluster cluster{static_cast<double>(left) / PANGO_SCALE, static_cast<double>(right) / PANGO_SCALE, {}};
        for (size_t half = 0; half < cluster.halves.size(); ++half) {
            const double fraction = half == 0 ? 0.25 : 0.75;
            const int x = static_cast<int>(left + (right - left) * fraction);
            int hitIndex = 0, trailing = 0;
            pango_layout_xy_to_index(layout, x, 0, &hitIndex, &trailing);
            const auto* insertion = g_utf8_offset_to_pointer(text.data() + hitIndex, trailing);
            const auto position = static_cast<size_t>(insertion - text.data());
            PangoRectangle caret{};
            pango_layout_index_to_pos(layout, static_cast<int>(position), &caret);
            cluster.halves[half] = {static_cast<double>(x) / PANGO_SCALE, position,
                                    static_cast<double>(caret.x) / PANGO_SCALE};
        }
        result.clusters.push_back(cluster);
    }
    std::ranges::sort(result.clusters, {}, &ScrollCluster::left);
    constexpr int SelectionStart = 2;
    constexpr int SelectionEnd = 18;
    int* ranges = nullptr;
    int count = 0;
    pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(layout, 0), SelectionStart, SelectionEnd, &ranges,
                                   &count);
    for (int range = 0; range < count; ++range) {
        const double left = static_cast<double>(ranges[2 * range]) / PANGO_SCALE;
        const double right = static_cast<double>(ranges[2 * range + 1]) / PANGO_SCALE;
        if (!result.shape.selection.empty() && result.shape.selection.back().right == left)
            result.shape.selection.back().right = right;
        else
            result.shape.selection.push_back({left, right});
    }
    g_free(ranges);
    pango_font_description_free(font);
    g_object_unref(layout);
    g_object_unref(context);
    g_object_unref(fontMap);
    return result;
}
struct NulLine {
    int height;
    double baseline;
    Line shape;
    Range box;
    std::vector<bool> blackBox;
    std::vector<bool> whiteLabel;
};
inline NulLine Nul(int width) {
    constexpr std::string_view Display = "abc אבג\x01 123";
    constexpr int RepresentationByte = 10;
    // Pinned Notepad4 ViewStyle::ctrlCharPadding: front blank plus rounded edges.
    constexpr int BlobPaddingPixels = 3;
    constexpr int ReferenceCanvasHeightPixels = 64;
    auto* image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, ReferenceCanvasHeightPixels);
    auto* cairo = cairo_create(image);
    cairo_set_source_rgb(cairo, 1, 1, 1);
    cairo_paint(cairo);
    auto* context = pango_cairo_create_context(cairo);
    pango_cairo_context_set_resolution(context, 96);
    pango_context_set_base_dir(context, PANGO_DIRECTION_RTL);
    auto* layout = pango_layout_new(context);
    pango_layout_set_auto_dir(layout, false);
    pango_layout_set_single_paragraph_mode(layout, true);
    auto* font = pango_font_description_from_string("DejaVu Sans 12");
    pango_layout_set_font_description(layout, font);
    auto* metrics = pango_context_get_metrics(context, font, pango_language_get_default());
    const double ascent = static_cast<double>(pango_font_metrics_get_ascent(metrics)) / PANGO_SCALE;
    const double descent = static_cast<double>(pango_font_metrics_get_descent(metrics)) / PANGO_SCALE;
    pango_font_metrics_unref(metrics);
    pango_layout_set_text(layout, "NUL", 3);
    int labelWidth = 0;
    pango_layout_get_size(layout, &labelWidth, nullptr);
    const int blobWidth = labelWidth + BlobPaddingPixels * PANGO_SCALE;
    auto* attributes = pango_attr_list_new();
    const PangoRectangle ink{};
    const PangoRectangle logical{0, 0, blobWidth, 0};
    auto* shape = pango_attr_shape_new(&ink, &logical);
    shape->start_index = RepresentationByte;
    shape->end_index = RepresentationByte + 1;
    pango_attr_list_insert(attributes, shape);
    pango_layout_set_attributes(layout, attributes);
    pango_layout_set_text(layout, Display.data(), static_cast<int>(Display.size()));
    pango_layout_set_width(layout, width * PANGO_SCALE);
    pango_layout_set_alignment(layout, PANGO_ALIGN_RIGHT);
    NulLine result{};
    result.height = static_cast<int>(std::ceil(ascent + descent));
    result.baseline = ascent;
    int* ranges = nullptr;
    int count = 0;
    pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(layout, 0), RepresentationByte,
                                   RepresentationByte + 1, &ranges, &count);
    const bool usable = count == 1 && ranges[1] - ranges[0] == blobWidth;
    if (usable) {
        result.box = {static_cast<double>(ranges[0]) / PANGO_SCALE, static_cast<double>(ranges[1]) / PANGO_SCALE};
        for (const double fraction : {0.25, 0.75}) {
            const int x = static_cast<int>(ranges[0] + (ranges[1] - ranges[0]) * fraction);
            int index = 0, trailing = 0;
            pango_layout_xy_to_index(layout, x, 0, &index, &trailing);
            const auto* insertion = g_utf8_offset_to_pointer(Display.data() + index, trailing);
            const auto position = static_cast<size_t>(insertion - Display.data());
            PangoRectangle caret{};
            pango_layout_index_to_pos(layout, static_cast<int>(position), &caret);
            result.shape.hits.push_back(
                {static_cast<double>(x) / PANGO_SCALE, position, static_cast<double>(caret.x) / PANGO_SCALE});
        }
    }
    g_free(ranges);
    PangoRectangle reset{};
    pango_layout_index_to_pos(layout, 2, &reset);
    result.shape.resetX = static_cast<double>(reset.x + reset.width / 4) / PANGO_SCALE;
    pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(layout, 0), 2, 12, &ranges, &count);
    for (int range = 0; range < count; ++range) {
        const double left = static_cast<double>(ranges[2 * range]) / PANGO_SCALE;
        const double right = static_cast<double>(ranges[2 * range + 1]) / PANGO_SCALE;
        if (!result.shape.selection.empty() && result.shape.selection.back().right == left)
            result.shape.selection.back().right = right;
        else
            result.shape.selection.push_back({left, right});
    }
    g_free(ranges);
    cairo_set_source_rgb(cairo, 0, 0, 0);
    pango_cairo_show_layout(cairo, layout);
    if (usable) {
        const double left = result.box.left;
        const double blobPixels = result.box.right - left;
        const double capitalHeight = std::ceil(ascent); // Fixed host internal-leading input is zero.
        cairo_rectangle(cairo, left + 1, ascent - capitalHeight + 1, blobPixels - 1, capitalHeight - 1);
        cairo_fill(cairo);
        cairo_rectangle(cairo, left + 2, ascent - capitalHeight, blobPixels - 3, capitalHeight + 1);
        cairo_fill(cairo);
        pango_layout_set_attributes(layout, nullptr);
        pango_layout_set_width(layout, -1);
        pango_layout_set_text(layout, "NUL", 3);
        cairo_save(cairo);
        cairo_rectangle(cairo, left + 2, ascent - capitalHeight, blobPixels - 3, capitalHeight + 1);
        cairo_clip(cairo);
        cairo_set_source_rgb(cairo, 1, 1, 1);
        cairo_move_to(cairo, left + 2, 0);
        pango_cairo_show_layout(cairo, layout);
        cairo_restore(cairo);
    }
    cairo_surface_flush(image);
    const auto* pixels = cairo_image_surface_get_data(image);
    const int stride = cairo_image_surface_get_stride(image);
    result.shape.inkColumns.resize(width);
    result.blackBox.resize(width * result.height);
    result.whiteLabel.resize(width * result.height);
    constexpr int DarkThreshold = 55;
    constexpr int LightThreshold = 200;
    for (int y = 0; y < std::min(result.height, ReferenceCanvasHeightPixels); ++y)
        for (int x = 0; x < width; ++x) {
            const auto* pixel = pixels + y * stride + x * 4;
            if (pixel[0] < 128 && pixel[1] < 128 && pixel[2] < 128) result.shape.inkColumns[x] = true;
            if (x >= result.box.left + 2 && x < result.box.right - 1 && y <= ascent) {
                result.blackBox[y * width + x] =
                    pixel[0] < DarkThreshold && pixel[1] < DarkThreshold && pixel[2] < DarkThreshold;
                result.whiteLabel[y * width + x] =
                    pixel[0] > LightThreshold && pixel[1] > LightThreshold && pixel[2] > LightThreshold;
            }
        }
    pango_attr_list_unref(attributes);
    pango_font_description_free(font);
    g_object_unref(layout);
    g_object_unref(context);
    cairo_destroy(cairo);
    cairo_surface_destroy(image);
    if (!usable || result.height > ReferenceCanvasHeightPixels)
        throw std::runtime_error("independent SOH/BN representation reserves its fixed native label width");
    return result;
}
struct CompatibilityLine {
    int height;
    double width;
    double copyX;
    Line shape;
};
inline CompatibilityLine Compatibility(std::string_view text, int viewportWidth, PangoDirection direction) {
    if (text != "אבג سلام abc 123")
        throw std::runtime_error("independent compatibility oracle uses its fixed first-strong RTL sample");
    auto* fontMap = pango_cairo_font_map_new();
    auto* context = pango_font_map_create_context(fontMap);
    pango_cairo_context_set_resolution(context, 96);
    pango_context_set_base_dir(context, direction);
    auto* font = pango_font_description_from_string("DejaVu Sans 12");
    auto* metrics = pango_context_get_metrics(context, font, pango_language_get_default());
    const int height = static_cast<int>(std::ceil(
        static_cast<double>(pango_font_metrics_get_ascent(metrics) + pango_font_metrics_get_descent(metrics)) /
        PANGO_SCALE));
    pango_font_metrics_unref(metrics);
    auto* layout = pango_layout_new(context);
    pango_layout_set_auto_dir(layout, false);
    pango_layout_set_single_paragraph_mode(layout, true);
    pango_layout_set_font_description(layout, font);
    pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
    int units = 0;
    pango_layout_get_size(layout, &units, nullptr);
    CompatibilityLine result{height, static_cast<double>(units) / PANGO_SCALE, 0,
                             Shape(text, viewportWidth, height, 0, false, false, false, direction)};
    pango_layout_set_width(layout, viewportWidth * PANGO_SCALE);
    pango_layout_set_alignment(layout, direction == PANGO_DIRECTION_RTL ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
    constexpr std::array<std::pair<int, int>, 3> Clusters{{{0, 2}, {9, 13}, {16, 17}}};
    for (const auto [start, end] : Clusters) {
        int* ranges = nullptr;
        int count = 0;
        pango_layout_line_get_x_ranges(pango_layout_get_line_readonly(layout, 0), start, end, &ranges, &count);
        for (int range = 0; range < count; ++range)
            for (const double fraction : {0.25, 0.75}) {
                // The native pointer uses integer logical pixels. Resolve the
                // oracle at that delivered point, not a fractional ligature boundary.
                const int pointerX = static_cast<int>(
                    (ranges[2 * range] + (ranges[2 * range + 1] - ranges[2 * range]) * fraction) / PANGO_SCALE);
                int index = 0, trailing = 0;
                pango_layout_xy_to_index(layout, pointerX * PANGO_SCALE, 0, &index, &trailing);
                const auto* insertion = g_utf8_offset_to_pointer(text.data() + index, trailing);
                const auto position = static_cast<size_t>(insertion - text.data());
                PangoRectangle caret{};
                pango_layout_index_to_pos(layout, static_cast<int>(position), &caret);
                result.shape.hits.push_back(
                    {static_cast<double>(pointerX), position, static_cast<double>(caret.x) / PANGO_SCALE});
            }
        g_free(ranges);
    }
    PangoRectangle reset{}, copy{};
    pango_layout_index_to_pos(layout, 18, &reset);
    pango_layout_index_to_pos(layout, 16, &copy);
    result.shape.resetX = static_cast<double>(reset.x + reset.width / 4) / PANGO_SCALE;
    result.copyX = static_cast<double>(copy.x + copy.width / 4) / PANGO_SCALE;
    pango_font_description_free(font);
    g_object_unref(layout);
    g_object_unref(context);
    g_object_unref(fontMap);
    if (result.width >= viewportWidth)
        throw std::runtime_error("independent compatibility sample fits its fixed unwrapped viewport");
    return result;
}
} // namespace PangoReference
