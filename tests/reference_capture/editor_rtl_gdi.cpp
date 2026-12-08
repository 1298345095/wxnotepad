// Independent #326 GDI oracle: Windows SDK only, no editor or wxWidgets code.
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

namespace {
constexpr wchar_t Text[] = L"abc \u05d0\u05d1\u05d2 123";
constexpr wchar_t Face[] = L"Segoe UI";
constexpr wchar_t ClassName[] = L"WxNotepadIndependentGdiMirror";
constexpr int TextLength = static_cast<int>(std::size(Text) - 1);
constexpr int FontPoints = 16;
constexpr int PointsPerInch = 72;
constexpr int ProbeDivisor = 4; // A quarter advance avoids caret half-way ties.

void Require(bool success, const char* operation) {
    if (!success) throw std::runtime_error(operation);
}

POINT ScreenPoint(HWND window, POINT point) {
    SetLastError(ERROR_SUCCESS);
    const auto result = MapWindowPoints(window, HWND_DESKTOP, &point, 1);
    Require(result != 0 || GetLastError() == ERROR_SUCCESS, "MapWindowPoints reference point");
    return point;
}

// Never show or activate either window. No caret, input, IME or clipboard APIs.
class Reference final {
    HINSTANCE instance_ = GetModuleHandleW(nullptr);
    ATOM registered_ = 0;
    HWND owner_ = nullptr;
    HWND mirror_ = nullptr;
    HDC dc_ = nullptr;
    HFONT font_ = nullptr;
    HGDIOBJ previous_ = nullptr;

public:
    Reference() = default;
    Reference(const Reference&) = delete;
    Reference& operator=(const Reference&) = delete;
    ~Reference() {
        if (previous_) SelectObject(dc_, previous_);
        if (font_) DeleteObject(font_);
        if (dc_) ReleaseDC(mirror_, dc_);
        if (mirror_) DestroyWindow(mirror_);
        if (owner_) DestroyWindow(owner_);
        if (registered_) UnregisterClassW(ClassName, instance_);
    }
    void Create(int dpi, int width, int height, int screenLeft, int screenTop) {
        WNDCLASSW type{};
        type.lpfnWndProc = DefWindowProcW;
        type.hInstance = instance_;
        type.lpszClassName = ClassName;
        registered_ = RegisterClassW(&type);
        Require(registered_ != 0, "RegisterClassW hidden reference");
        owner_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, ClassName, L"", WS_POPUP, screenLeft, screenTop,
                                 width, height, nullptr, nullptr, instance_, nullptr);
        Require(owner_ != nullptr, "CreateWindowExW hidden owner");
        mirror_ = CreateWindowExW(WS_EX_LAYOUTRTL | WS_EX_NOACTIVATE, ClassName, L"", WS_CHILD, 0, 0, width, height,
                                  owner_, nullptr, instance_, nullptr);
        Require(mirror_ != nullptr, "CreateWindowExW hidden mirror");
        Require(!IsWindowVisible(owner_) && !IsWindowVisible(mirror_), "Reference windows stay invisible");
        Require(GetDpiForWindow(mirror_) == static_cast<UINT>(dpi), "Reference HWND DPI matches native input");
        RECT client{};
        Require(GetClientRect(mirror_, &client) && client.right == width && client.bottom == height,
                "Reference client dimensions match native input");
        dc_ = GetDC(mirror_);
        Require(dc_ != nullptr, "GetDC hidden mirror");
        Require(GetLayout(dc_) != GDI_ERROR && (GetLayout(dc_) & LAYOUT_RTL), "Reference DC inherits RTL");
        font_ = CreateFontW(-MulDiv(FontPoints, dpi, PointsPerInch), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, Face);
        Require(font_ != nullptr, "CreateFontW independent Segoe UI");
        previous_ = SelectObject(dc_, font_);
        Require(previous_ && previous_ != HGDI_ERROR, "SelectObject independent font");
        wchar_t actualFace[LF_FACESIZE]{};
        Require(GetTextFaceW(dc_, LF_FACESIZE, actualFace) > 0 && lstrcmpW(actualFace, Face) == 0,
                "Reference font resolves to Segoe UI");
    }
    void Print(int dpi, int width, int height, int textLeft, int textRight) const {
        TEXTMETRICW metrics{};
        Require(GetTextMetricsW(dc_, &metrics) != FALSE, "GetTextMetricsW independent font");
        std::array<int, TextLength> advances{};
        int fitted = 0;
        SIZE textSize{};
        // Pinned N4 native GDI observations keep logical advances increasing
        // with bidi disabled; the mirrored HWND supplies the physical reversal.
        // This is not a DirectWrite/UBA paragraph-position oracle.
        Require(GetTextExtentExPointW(dc_, Text, TextLength, MAXLONG, &fitted, advances.data(), &textSize) != FALSE &&
                    fitted == TextLength,
                "GetTextExtentExPointW full fixed sample");
        Require(textLeft + textSize.cx < textRight && metrics.tmHeight < height, "Fixed sample fits native viewport");
        const auto nearPoint = ScreenPoint(mirror_, {0, 0});
        const auto farPoint = ScreenPoint(mirror_, {width, height});
        Require(nearPoint.x > farPoint.x && nearPoint.x - farPoint.x == width,
                "Reference HWND maps increasing x physically left");
        const LONG physicalLeft = std::min(nearPoint.x, farPoint.x);
        const LONG physicalTop = std::min(nearPoint.y, farPoint.y);
        std::printf("{\"source\":\"Windows SDK GDI, independent hidden mirrored HWND/DC\","
                    "\"font\":\"Segoe UI\",\"points\":%d,\"dpi\":%d,\"client\":[%d,%d],"
                    "\"text_left\":%d,\"text_right\":%d,\"dc_layout\":%lu,\"text_width\":%ld,"
                    "\"font_height\":%ld,\"font_ascent\":%ld,\"font_descent\":%ld,"
                    "\"hidden\":true,\"physical_client_origin\":[%ld,%ld],\"carets\":[",
                    FontPoints, dpi, width, height, textLeft, textRight, GetLayout(dc_), textSize.cx, metrics.tmHeight,
                    metrics.tmAscent, metrics.tmDescent, physicalLeft, physicalTop);
        for (int index = 0; index <= TextLength; ++index) {
            const int advance = index == 0 ? 0 : advances[index - 1];
            const int logicalX = textLeft + advance;
            const auto physical = ScreenPoint(mirror_, {logicalX, 0});
            POINT clientToScreen{logicalX, 0};
            Require(ClientToScreen(mirror_, &clientToScreen) != FALSE, "ClientToScreen reference boundary");
            std::printf("%s{\"utf16\":%d,\"advance\":%d,\"logical_x\":%d,\"physical_x\":%ld,"
                        "\"client_to_screen_x\":%ld}",
                        index ? "," : "", index, advance, logicalX, physical.x - physicalLeft,
                        clientToScreen.x - physicalLeft);
        }
        std::printf("],\"probes\":[");
        for (int index = 0; index < TextLength; ++index) {
            const int start = index == 0 ? 0 : advances[index - 1];
            const int end = advances[index];
            Require(end > start, "Each fixed BMP scalar has a positive advance");
            const int logicalX = textLeft + start + std::max(1, (end - start) / ProbeDivisor);
            Require(2 * (logicalX - textLeft - start) < end - start, "Probe stays before caret half-way tie");
            const auto physical = ScreenPoint(mirror_, {logicalX, metrics.tmHeight / 2});
            std::printf("%s{\"utf16\":%d,\"logical_x\":%d,\"physical_x\":%ld,\"physical_y\":%ld}", index ? "," : "",
                        index, logicalX, physical.x - physicalLeft, physical.y - physicalTop);
        }
        std::printf("]}\n");
    }
};
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 8)
            throw std::runtime_error(
                "usage: editor_rtl_gdi DPI CLIENT_WIDTH CLIENT_HEIGHT TEXT_LEFT TEXT_RIGHT SCREEN_LEFT SCREEN_TOP");
        Require(SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE,
                "SetProcessDpiAwarenessContext independent reference");
        const int dpi = std::atoi(argv[1]);
        const int width = std::atoi(argv[2]);
        const int height = std::atoi(argv[3]);
        const int textLeft = std::atoi(argv[4]);
        const int textRight = std::atoi(argv[5]);
        const int screenLeft = std::atoi(argv[6]);
        const int screenTop = std::atoi(argv[7]);
        Require(dpi > 0 && width > 0 && height > 0 && textLeft >= 0 && textLeft < textRight && textRight <= width,
                "Valid fixed native dimensions");
        Reference reference;
        reference.Create(dpi, width, height, screenLeft, screenTop);
        reference.Print(dpi, width, height, textLeft, textRight);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s (Win32 error %lu)\n", error.what(), GetLastError());
        return 1;
    }
}
