#include "editor/go_to_location.h"
#include <utility>
#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <cwchar>

namespace {
intptr_t ColumnPosition(EditorControl& editor, intptr_t line, intptr_t column, unsigned type) {
    using Scintilla::ColumnType;
    using Scintilla::Message;
    if (column < 0) {
        type = std::to_underlying(ColumnType::Character);
        column = -(column + 1);
    } else {
        --column;
    }
    // FindColumn adds the line start to byte and character offsets before
    // clamping. Keep saturated input out of that addition on later lines.
    if (column > 0 &&
        (type == std::to_underlying(ColumnType::Byte) || type == std::to_underlying(ColumnType::Character))) {
        const auto end = editor.Send(Message::GetLineEndPosition, line);
        if (column >= end - editor.Send(Message::PositionFromLine, line)) return end;
    }
    const Scintilla::CharacterRangeFull range{line, column};
    return editor.Send(Message::FindColumnEx, type, reinterpret_cast<intptr_t>(&range));
}
} // namespace

// Adapted from Notepad4 EditLineNumDlgProc, EditJumpTo and EditSelectEx at
// 89b8b36e0ee2c23f73be922315f17261ccfbbe1a; see licenses/Notepad4.txt.
GoToResult GoToLocation(EditorControl& editor, const wxString& line, const wxString& column) {
    using Scintilla::Message;
    const auto parse = [](const wxString& input, intptr_t& value) {
        const auto& text = input.ToStdWstring();
        wchar_t* end = nullptr;
        // CRTStrToInt64 accepts a decimal prefix and saturates on overflow.
        value = static_cast<intptr_t>(std::wcstoll(text.c_str(), &end, 10));
        return end != text.c_str();
    };
    intptr_t newLine = 0;
    intptr_t newColumn = 0;
    const bool translatedLine = parse(line, newLine);
    bool translatedColumn;
    if (column.empty()) {
        newColumn = 1;
        translatedColumn = translatedLine;
    } else {
        translatedColumn = parse(column, newColumn);
    }
    if (!(translatedLine || translatedColumn)) return GoToResult::InvalidLine;

    intptr_t position;
    if (translatedColumn && !translatedLine) {
        if (newColumn <= 0 || newColumn > editor.Send(Message::GetLength)) return GoToResult::InvalidColumn;
        const auto byte = newColumn - 1;
        if (NativeByteRuns::Intersects(*editor.RawNativeBytes(), byte, newColumn))
            position = byte - editor.IsNativeTrailByte(byte);
        else
            position = editor.Send(Message::PositionBefore, newColumn);
    } else {
        if (newLine <= 0 || newLine > editor.Send(Message::GetLineCount))
            return newColumn > 0 ? GoToResult::InvalidLine : GoToResult::InvalidColumn;
        position = ColumnPosition(editor, newLine - 1, newColumn, std::to_underlying(Scintilla::ColumnType::Default));
    }

    editor.JumpToPosition(position);
    return GoToResult::Moved;
}

bool GoToLogicalLine(EditorControl& editor, const wxString& input) {
    return GoToLocation(editor, input, {}) == GoToResult::Moved;
}

void GoToInitialLocation(EditorControl& editor, InitialLocation location) {
    using Scintilla::Message;
    intptr_t position;
    if (location.line < 0 || location.line > editor.Send(Message::GetLineCount)) {
        position = editor.Send(Message::GetLength);
    } else {
        position = ColumnPosition(editor, location.line ? location.line - 1 : 0, location.column, location.columnType);
    }
    editor.JumpToInitialPosition(position);
}
