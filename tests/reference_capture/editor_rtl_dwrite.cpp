// Independent #326 oracle: Windows SDK only; no wxnotepad/Scintilla layout code.
#define NOMINMAX
#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t Text[] = L"abc \u05d0\u05d1\u05d2 123";
constexpr wchar_t MixedText[] = L"\u05d0\u05d1\u05d2 \u0633\u0644\u0627\u0645 abc 123 | "
                                L"\u05d0\u05d1\u05d2 \u0633\u0644\u0627\u0645 abc 123 | "
                                L"\u05d0\u05d1\u05d2 \u0633\u0644\u0627\u0645 abc 123 | "
                                L"\u05d0\u05d1\u05d2 \u0633\u0644\u0627\u0645 abc 123";
constexpr wchar_t Font[] = L"Segoe UI";
constexpr UINT32 TextLength = static_cast<UINT32>(std::size(Text) - 1);
constexpr float Points = 16.0F;
constexpr float PointsPerInch = 72.0F;
constexpr float LayoutHeight = 200.0F;
constexpr BYTE DarkChannelThreshold = 128;
void Check(HRESULT result) {
    if (FAILED(result)) throw std::runtime_error("independent DirectWrite oracle failed");
}

struct DrawnRun {
    float baselineX;
    float baselineY;
    UINT32 bidiLevel;
    UINT32 glyphCount;
    UINT32 textPosition;
    UINT32 textLength;
    RECT inkBounds;
};

class BitmapRenderer final : public IDWriteTextRenderer {
    LONG references_ = 1;
    ComPtr<IDWriteBitmapRenderTarget> target_;
    ComPtr<IDWriteRenderingParams> parameters_;

public:
    std::vector<DrawnRun> runs;
    BitmapRenderer(IDWriteBitmapRenderTarget* target, IDWriteRenderingParams* parameters)
        : target_(target), parameters_(parameters) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID identity, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (identity != __uuidof(IUnknown) && identity != __uuidof(IDWritePixelSnapping) &&
            identity != __uuidof(IDWriteTextRenderer))
            return E_NOINTERFACE;
        *object = static_cast<IDWriteTextRenderer*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&references_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = static_cast<ULONG>(InterlockedDecrement(&references_));
        if (!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override {
        *disabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
        *transform = {1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixels) override {
        *pixels = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE measuring,
                                           const DWRITE_GLYPH_RUN* glyphs,
                                           const DWRITE_GLYPH_RUN_DESCRIPTION* description, IUnknown*) override {
        RECT bounds{};
        const auto result = target_->DrawGlyphRun(x, y, measuring, glyphs, parameters_.Get(), RGB(0, 0, 0), &bounds);
        if (SUCCEEDED(result)) {
            try {
                runs.push_back({x, y, glyphs->bidiLevel, glyphs->glyphCount,
                                description ? description->textPosition : 0,
                                description ? description->stringLength : 0, bounds});
            } catch (const std::bad_alloc&) {
                return E_OUTOFMEMORY;
            }
        }
        return result;
    }
    // The fixed plain-font oracle has no decorations or inline objects.
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL,
                                               IUnknown*) override {
        return E_NOTIMPL;
    }
};

// Own the capture DIB separately from DirectWrite's selected internal bitmap.
class RasterPixels final {
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    BYTE* pixels_ = nullptr;

public:
    ~RasterPixels() {
        if (previous_ && previous_ != HGDI_ERROR) SelectObject(dc_, previous_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc_) DeleteDC(dc_);
    }
    const BYTE* Copy(HDC source, int width, int height) {
        dc_ = CreateCompatibleDC(source);
        if (!dc_) throw std::runtime_error("independent raster memory DC failed");
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* pixels = nullptr;
        bitmap_ = CreateDIBSection(source, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!bitmap_ || !pixels) throw std::runtime_error("independent raster DIB allocation failed");
        pixels_ = static_cast<BYTE*>(pixels);
        previous_ = SelectObject(dc_, bitmap_);
        if (!previous_ || previous_ == HGDI_ERROR || !BitBlt(dc_, 0, 0, width, height, source, 0, 0, SRCCOPY))
            throw std::runtime_error("independent raster copy failed");
        GdiFlush();
        return pixels_;
    }
};

void PrintPaint(IDWriteFactory& factory, IDWriteTextLayout& layout, float layoutWidth) {
    const auto width = static_cast<int>(std::ceil(layoutWidth));
    constexpr auto height = static_cast<int>(LayoutHeight);
    ComPtr<IDWriteGdiInterop> interop;
    Check(factory.GetGdiInterop(&interop));
    ComPtr<IDWriteBitmapRenderTarget> target;
    Check(interop->CreateBitmapRenderTarget(nullptr, static_cast<UINT32>(width), height, &target));
    Check(target->SetPixelsPerDip(1));
    const auto memory = target->GetMemoryDC();
    if (!PatBlt(memory, 0, 0, width, height, WHITENESS))
        throw std::runtime_error("independent raster white background failed");
    ComPtr<IDWriteRenderingParams> parameters;
    Check(factory.CreateRenderingParams(&parameters));
    ComPtr<BitmapRenderer> renderer;
    renderer.Attach(new BitmapRenderer(target.Get(), parameters.Get()));
    Check(layout.Draw(nullptr, renderer.Get(), 0, 0));
    RasterPixels raster;
    const auto* pixels = raster.Copy(memory, width, height);
    std::vector<int> columns;
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            const auto* pixel = pixels + (static_cast<size_t>(y) * width + x) * 4;
            if (std::min({pixel[0], pixel[1], pixel[2]}) < DarkChannelThreshold) {
                columns.push_back(x);
                break;
            }
        }
    }
    if (columns.empty()) throw std::runtime_error("independent glyph raster contains no ink");
    std::printf(",\"paint\":{\"width\":%d,\"height\":%d,\"pixels_per_dip\":1,\"dark_channel_threshold\":%u,"
                "\"gamma\":%.6f,\"cleartype_level\":%.6f,\"rendering_mode\":%u,\"ink_columns\":[",
                width, height, static_cast<unsigned>(DarkChannelThreshold), parameters->GetGamma(),
                parameters->GetClearTypeLevel(), static_cast<unsigned>(parameters->GetRenderingMode()));
    for (size_t index = 0; index < columns.size(); ++index)
        std::printf("%s%d", index ? "," : "", columns[index]);
    std::printf("],\"glyph_runs\":[");
    for (size_t index = 0; index < renderer->runs.size(); ++index) {
        const auto& run = renderer->runs[index];
        std::printf("%s{\"baseline_x\":%.6f,\"baseline_y\":%.6f,\"bidi_level\":%u,\"glyph_count\":%u,"
                    "\"utf16_start\":%u,\"utf16_length\":%u,\"ink_bounds\":[%ld,%ld,%ld,%ld]}",
                    index ? "," : "", run.baselineX, run.baselineY, run.bidiLevel, run.glyphCount, run.textPosition,
                    run.textLength, run.inkBounds.left, run.inkBounds.top, run.inkBounds.right, run.inkBounds.bottom);
    }
    std::printf("]}");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 3 || argc > 5)
            throw std::runtime_error("usage: editor_rtl_dwrite DPI WIDTH_PIXELS [LTR|RTL] [mixed]");
        const bool optional = argc > 3;
        const bool ltr = optional && std::strcmp(argv[3], "LTR") == 0;
        if (optional && !ltr && std::strcmp(argv[3], "RTL") != 0)
            throw std::runtime_error("optional direction must be LTR or RTL");
        const bool mixed = argc == 5;
        if (mixed && std::strcmp(argv[4], "mixed") != 0) throw std::runtime_error("optional sample must be mixed");
        const wchar_t* text = mixed ? MixedText : Text;
        const UINT32 textLength = mixed ? static_cast<UINT32>(std::size(MixedText) - 1) : TextLength;
        const float dpi = std::strtof(argv[1], nullptr);
        const float width = std::strtof(argv[2], nullptr);
        if (dpi <= 0 || width < 100) throw std::runtime_error("invalid fixed native dimensions");
        ComPtr<IDWriteFactory> factory;
        Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(factory.GetAddressOf())));
        ComPtr<IDWriteTextFormat> format;
        Check(factory->CreateTextFormat(Font, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                        DWRITE_FONT_STRETCH_NORMAL, Points * dpi / PointsPerInch, L"en-US", &format));
        Check(format->SetReadingDirection(ltr ? DWRITE_READING_DIRECTION_LEFT_TO_RIGHT
                                              : DWRITE_READING_DIRECTION_RIGHT_TO_LEFT));
        Check(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING));
        Check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        ComPtr<IDWriteTextLayout> layout;
        Check(factory->CreateTextLayout(text, textLength, format.Get(), width, LayoutHeight, &layout));
        DWRITE_TEXT_METRICS metrics{};
        Check(layout->GetMetrics(&metrics));
        std::printf("{\"source\":\"Windows SDK DirectWrite, independent explicit base %s\","
                    "\"font\":\"Segoe UI\",\"points\":16,\"dpi\":%.6f,\"layout_width\":%.6f,"
                    "\"text_width\":%.6f,\"carets\":[",
                    ltr ? "LTR" : "RTL", dpi, width, metrics.widthIncludingTrailingWhitespace);
        for (UINT32 position = 0; position <= textLength; ++position) {
            float x = 0, y = 0;
            DWRITE_HIT_TEST_METRICS hit{};
            Check(layout->HitTestTextPosition(position, FALSE, &x, &y, &hit));
            std::printf("%s{\"utf16\":%u,\"x\":%.6f,\"y\":%.6f}", position ? "," : "", position, x, y);
        }
        std::printf("],\"probes\":[");
        for (UINT32 position = 0; position < textLength; ++position) {
            float x = 0, y = 0;
            DWRITE_HIT_TEST_METRICS cluster{};
            Check(layout->HitTestTextPosition(position, FALSE, &x, &y, &cluster));
            // A quarter-cluster point stays clear of the native half-way ambiguity.
            const float probeX = cluster.left + cluster.width * (cluster.bidiLevel % 2 ? 0.75F : 0.25F);
            const float probeY = cluster.top + cluster.height / 2;
            BOOL trailing = FALSE, inside = FALSE;
            DWRITE_HIT_TEST_METRICS hit{};
            Check(layout->HitTestPoint(probeX, probeY, &trailing, &inside, &hit));
            if (!inside) throw std::runtime_error("independent cluster probe must be inside text");
            const UINT32 caret = hit.textPosition + (trailing ? hit.length : 0);
            std::printf("%s{\"utf16\":%u,\"x\":%.6f,\"y\":%.6f,\"bidi_level\":%u}", position ? "," : "", caret, probeX,
                        probeY, cluster.bidiLevel);
        }
        std::printf("],\"ranges\":[");
        // Fixed logical Hebrew slice, independently of product byte positions.
        const UINT32 hebrewStart = mixed ? 0 : 4;
        UINT32 count = 0;
        layout->HitTestTextRange(hebrewStart, 3, 0, 0, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> ranges(count);
        Check(layout->HitTestTextRange(hebrewStart, 3, 0, 0, ranges.data(), count, &count));
        for (UINT32 index = 0; index < count; ++index) {
            const auto& range = ranges[index];
            std::printf("%s{\"utf16\":%u,\"length\":%u,\"left\":%.6f,\"width\":%.6f}", index ? "," : "",
                        range.textPosition, range.length, range.left, range.width);
        }
        std::printf("]");
        if (optional) {
            std::printf(",\"base_direction\":\"%s\",\"sample\":\"%s\",\"utf16_length\":%u,\"layout_left\":%.6f",
                        ltr ? "LTR" : "RTL", mixed ? "mixed" : "original", textLength, metrics.left);
        }
        PrintPaint(*factory.Get(), *layout.Get(), width);
        std::printf("}\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
