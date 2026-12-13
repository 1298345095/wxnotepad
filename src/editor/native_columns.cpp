#include "editor/editor_core.h"
#include "editor/go_to_location.h"
#include "editor/native_byte_runs.h"
#include <limits>

namespace core = Scintilla::Internal;
using Scintilla::ColumnType;
using Scintilla::Message;

namespace {
// Document::FindColumn, GetColumn and CountCharactersAndColumns at
// Notepad4 89b8b36. Only marked spans use the document's native code page.
struct Measurements {
    intptr_t position;
    intptr_t characters;
    intptr_t column;
};

Measurements Measure(const core::Document& doc, const NativeByteRanges& raw, int page, Measurements result,
                     intptr_t end, unsigned tabWidth, intptr_t target = std::numeric_limits<intptr_t>::max()) {
    auto range = std::ranges::upper_bound(raw, result.position, {}, &NativeByteRange::end);
    const bool dbcs = core::IsDBCSCodePage(page);
    while (result.position < end && result.column < target) {
        const auto pos = result.position;
        const auto ch = doc.UCharAt(pos);
        const auto nextColumn = ch == '\t' && tabWidth ? (result.column / tabWidth + 1) * tabWidth : result.column + 1;
        if (nextColumn > target) break;
        while (range != raw.end() && range->end <= pos)
            ++range;
        auto next = pos + 1;
        if (range != raw.end() && range->start <= pos) {
            if (dbcs && next < range->end && core::DBCSIsLeadByte(page, ch) &&
                core::DBCSIsTrailByte(page, doc.UCharAt(next)))
                ++next;
        } else if (ch >= 0x80) {
            next = doc.NextPosition(pos, 1);
            if (range != raw.end() && next > range->start) next = pos + 1;
        }
        if (next > end) break;
        result.position = next;
        ++result.characters;
        result.column = nextColumn;
    }
    return result;
}
} // namespace

intptr_t EditorControl::Core::NativeColumn(Message message, uintptr_t wParam, intptr_t lParam) {
    const auto raw = RawNativeBytes();
    const auto page = static_cast<int>(*window_.nativeBufferCodePage_);
    const auto tabs = static_cast<unsigned>(pdoc->tabInChars);
    const auto original = [&] { return ScintillaBase::WndProc(message, wParam, lParam); };
    if (message == Message::PositionBefore || message == Message::PositionAfter) {
        const auto length = pdoc->LengthNoExcept();
        if (wParam > static_cast<uintptr_t>(length)) return original();
        const auto step = message == Message::PositionAfter ? 1 : -1;
        const auto next = static_cast<intptr_t>(wParam) + step;
        // The UTF-8 core may split a native pair or join bytes belonging to
        // different native characters. Keep the core's CRLF and edge handling.
        if (next <= 0 || next >= length || pdoc->CharAt(next) == '\n' ||
            !NativeByteRuns::Intersects(*raw, next, next + 1))
            return original();
        return window_.IsNativeTrailByte(next) ? next + step : next;
    }
    if (message == Message::CountCharacters || message == Message::CountCharactersAndColumns) {
        auto* count = message == Message::CountCharactersAndColumns
                          ? reinterpret_cast<Scintilla::TextToFindFull*>(lParam)
                          : nullptr;
        auto start = count ? count->chrg.cpMin : static_cast<intptr_t>(wParam);
        const auto end = count ? count->chrg.cpMax : lParam;
        if (!NativeByteRuns::Intersects(*raw, start, end)) return original();
        if (window_.IsNativeTrailByte(start)) --start;
        const Measurements initial{start, count ? count->chrgText.cpMin : 0, count ? count->chrgText.cpMax : 0};
        const auto result = Measure(*pdoc, *raw, page, initial, end, tabs);
        if (!count) return result.characters;
        count->chrgText = {result.characters, result.column};
        return 0;
    }
    if (message == Message::GetColumn) {
        const auto pos = static_cast<intptr_t>(wParam);
        const auto line = lParam < 0 ? pdoc->SciLineFromPosition(pos) : lParam;
        const auto start = pdoc->LineStart(line);
        const auto end = std::min(pos, pdoc->LineEnd(line));
        if (!NativeByteRuns::Intersects(*raw, start, end)) return original();
        return Measure(*pdoc, *raw, page, {start, 0, 0}, end, tabs).column;
    }
    const auto* range =
        message == Message::FindColumnEx ? reinterpret_cast<const Scintilla::CharacterRangeFull*>(lParam) : nullptr;
    const auto line = range ? range->cpMin : static_cast<intptr_t>(wParam);
    const auto target = range ? range->cpMax : lParam;
    const auto type = range ? static_cast<ColumnType>(wParam) : ColumnType::Default;
    const auto start = pdoc->LineStart(line);
    const auto end = pdoc->LineEnd(line);
    if (target <= 0) return start;
    if (type == ColumnType::Byte) {
        if (target >= end - start) return end;
        const auto byte = start + target;
        if (!NativeByteRuns::Intersects(*raw, byte, byte + 1)) return original();
        return byte - window_.IsNativeTrailByte(byte);
    }
    if (!NativeByteRuns::Intersects(*raw, start, end)) return original();
    const auto explicitWidth = static_cast<unsigned>(type) >> InitialLocation::TabWidthShift;
    const auto width = type == ColumnType::Character ? 0 : explicitWidth ? explicitWidth : tabs;
    return Measure(*pdoc, *raw, page, {start, 0, 0}, end, width, target).position;
}
