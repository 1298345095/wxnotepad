#include "settings/print_options.h"
#include "settings/ini_document.h"
#include <algorithm>

namespace {
constexpr std::array MarginKeys = {"PrintMarginLeft", "PrintMarginTop", "PrintMarginRight", "PrintMarginBottom"};

void VisitPrintFields(const auto& visit) {
    visit("PrintHeader", &PrintOptions::header, PrintHeader::FilenameAndDateTime, PrintHeader::Blank);
    visit("PrintFooter", &PrintOptions::footer, PrintFooter::PageNumber, PrintFooter::Blank);
    visit("PrintColorMode", &PrintOptions::colour, Scintilla::PrintOption::Normal,
          Scintilla::PrintOption::ScreenColours);
    visit("PrintZoom", &PrintOptions::zoom, Scintilla::MinZoomLevel, Scintilla::MaxZoomLevel);
}
} // namespace

namespace PrintOptionsIO {
PrintOptions Read(const IniDocument& document) {
    PrintOptions values;
    VisitPrintFields([&]<typename T>(const char* key, T PrintOptions::* member, T minimum, T maximum) {
        const int value = document.ReadInt(key, static_cast<int>(values.*member));
        values.*member = static_cast<T>(std::clamp(value, static_cast<int>(minimum), static_cast<int>(maximum)));
    });
    for (size_t index = 0; index < MarginKeys.size(); ++index)
        values.margins[index] = std::max(document.ReadInt(MarginKeys[index], values.margins[index]), -1);
    return values;
}

void Write(IniDocument& document, const PrintOptions& values, const PrintOptions* previous) {
    const PrintOptions defaults;
    VisitPrintFields([&](const char* key, auto member, auto, auto) {
        if (!previous || values.*member != previous->*member)
            document.WriteInt(key, static_cast<int>(values.*member), static_cast<int>(defaults.*member));
    });
    for (size_t index = 0; index < MarginKeys.size(); ++index) {
        if (!previous || values.margins[index] != previous->margins[index])
            document.WriteInt(MarginKeys[index], values.margins[index], defaults.margins[index]);
    }
}
} // namespace PrintOptionsIO
