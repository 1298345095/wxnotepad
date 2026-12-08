// Independent #326 oracle: Windows SDK only; no wxnotepad/Scintilla layout code.
#define NOMINMAX
#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t Text[] = L"abc \u05d0\u05d1\u05d2 123";
constexpr wchar_t Font[] = L"Segoe UI";
constexpr UINT32 TextLength = static_cast<UINT32>(std::size(Text) - 1);
constexpr float Points = 16.0F;
constexpr float PointsPerInch = 72.0F;
constexpr float LayoutHeight = 200.0F;
void Check(HRESULT result) {
    if (FAILED(result)) throw std::runtime_error("independent DirectWrite oracle failed");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 3) throw std::runtime_error("usage: editor_rtl_dwrite DPI WIDTH_PIXELS");
        const float dpi = std::strtof(argv[1], nullptr);
        const float width = std::strtof(argv[2], nullptr);
        if (dpi <= 0 || width < 100) throw std::runtime_error("invalid fixed native dimensions");
        ComPtr<IDWriteFactory> factory;
        Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(factory.GetAddressOf())));
        ComPtr<IDWriteTextFormat> format;
        Check(factory->CreateTextFormat(Font, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                        DWRITE_FONT_STRETCH_NORMAL, Points * dpi / PointsPerInch, L"en-US", &format));
        Check(format->SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT));
        Check(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING));
        Check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
        ComPtr<IDWriteTextLayout> layout;
        Check(factory->CreateTextLayout(Text, TextLength, format.Get(), width, LayoutHeight, &layout));
        DWRITE_TEXT_METRICS metrics{};
        Check(layout->GetMetrics(&metrics));
        std::printf("{\"source\":\"Windows SDK DirectWrite, independent explicit base RTL\","
                    "\"font\":\"Segoe UI\",\"points\":16,\"dpi\":%.6f,\"layout_width\":%.6f,"
                    "\"text_width\":%.6f,\"carets\":[",
                    dpi, width, metrics.widthIncludingTrailingWhitespace);
        for (UINT32 position = 0; position <= TextLength; ++position) {
            float x = 0, y = 0;
            DWRITE_HIT_TEST_METRICS hit{};
            Check(layout->HitTestTextPosition(position, FALSE, &x, &y, &hit));
            std::printf("%s{\"utf16\":%u,\"x\":%.6f,\"y\":%.6f}", position ? "," : "", position, x, y);
        }
        std::printf("],\"probes\":[");
        for (UINT32 position = 0; position < TextLength; ++position) {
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
        // Fixed logical Hebrew slice (UTF-16 4..7), independently of product byte positions.
        UINT32 count = 0;
        layout->HitTestTextRange(4, 3, 0, 0, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> ranges(count);
        Check(layout->HitTestTextRange(4, 3, 0, 0, ranges.data(), count, &count));
        for (UINT32 index = 0; index < count; ++index) {
            const auto& range = ranges[index];
            std::printf("%s{\"utf16\":%u,\"length\":%u,\"left\":%.6f,\"width\":%.6f}", index ? "," : "",
                        range.textPosition, range.length, range.left, range.width);
        }
        std::printf("]}\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
