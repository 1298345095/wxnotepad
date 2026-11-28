#include "app/editor_frame.h"
#include "app/expression_evaluator.h"
#include "editor/editor_control.h"
#include "editor/platform/native_encoding.h"
#include <wx/msgdlg.h>
#include <wx/translation.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Adapted from Notepad4 89b8b36 Bridge.cpp::EditCalculateExpr.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
intptr_t NativeErrorPosition(EditorControl& editor, const std::vector<std::pair<intptr_t, intptr_t>>& ranges,
                             const std::string& separator, size_t sourceOffset) {
    using Scintilla::Message;
    const auto raw = editor.RawNativeBytes();
    std::string preceding;
    auto target = ranges.front().first;
    for (size_t index = 0; index < ranges.size(); ++index) {
        const auto [first, last] = ranges[index];
        const auto length = static_cast<size_t>(last - first);
        const auto* bytes = reinterpret_cast<const char*>(editor.Send(Message::GetRangePointer, first, last - first));
        const auto text = length ? std::string_view(bytes, length) : std::string_view{};
        for (auto position = first;; position = std::min(editor.Send(Message::PositionAfter, position), last)) {
            auto prefix = preceding + NativeBytesFromRanges(text.substr(0, position - first), first, *raw);
            std::replace(prefix.begin(), prefix.end(), '\0', ' ');
            const auto evaluatedBytes = NativeDefaultEncodingUnicode(prefix).size();
            if (evaluatedBytes <= sourceOffset) {
                target = position;
            } else {
                // An incomplete native character may shrink when its next byte
                // arrives. Pass one full UTF-8 character before ending the scan.
                constexpr size_t MaximumUtf8CharacterBytes = 4;
                if (evaluatedBytes - sourceOffset > MaximumUtf8CharacterBytes) return target;
            }
            if (position == last) break;
        }
        preceding += NativeBytesFromRanges(text, first, *raw);
        if (index + 1 < ranges.size()) preceding += separator;
    }
    return target;
}

intptr_t ErrorPosition(EditorControl& editor, const ExpressionEvaluation& result, bool nativeDefaultEncoding) {
    using Scintilla::Message;
    // GetSelText concatenates sorted selections, regardless of the main range.
    // Map the engine's source-byte offset through that same public boundary.
    std::vector<std::pair<intptr_t, intptr_t>> ranges;
    for (intptr_t index = 0; index < editor.Send(Message::GetSelections); ++index) {
        const auto selection = static_cast<uintptr_t>(index);
        ranges.emplace_back(editor.Send(Message::GetSelectionNStart, selection),
                            editor.Send(Message::GetSelectionNEnd, selection));
    }
    std::ranges::sort(ranges);
    const auto separatorBytes = static_cast<size_t>(editor.Send(Message::GetCopySeparator));
    std::string separator;
    if (separatorBytes) {
        separator.resize(separatorBytes + 1);
        editor.Send(Message::GetCopySeparator, 0, reinterpret_cast<intptr_t>(separator.data()));
        separator.resize(separatorBytes);
    } else {
        const auto eol = static_cast<Scintilla::EndOfLine>(editor.Send(Message::GetEOLMode));
        separator = eol == Scintilla::EndOfLine::CrLf ? "\r\n" : eol == Scintilla::EndOfLine::Cr ? "\r" : "\n";
    }
    if (nativeDefaultEncoding) return NativeErrorPosition(editor, ranges, separator, result.sourceOffset);
    auto offset = result.sourceOffset;
    auto position = ranges.front().first;
    auto target = position;
    for (size_t index = 0; index < ranges.size(); ++index) {
        const auto [first, last] = ranges[index];
        position = first;
        const auto length = static_cast<size_t>(last - first);
        if (offset <= length || index + 1 == ranges.size()) {
            target = first + static_cast<intptr_t>(std::min(offset, length));
            break;
        }
        offset -= length;
        if (offset < separator.size()) {
            target = last;
            break;
        }
        offset -= separator.size();
    }
    // Only real selected UTF-8 character boundaries can anchor the popup.
    while (position < target) {
        const auto next = editor.Send(Message::PositionAfter, position);
        if (next > target) break;
        position = next;
    }
    return position;
}
} // namespace

void EditorFrame::CalculateExpression() {
    using Scintilla::Message;
    if (editor_->Send(Message::GetSelectionEmpty)) return;
    if (editor_->Send(Message::SelectionIsRectangle)) {
        wxMessageBox(_("This operation can't be performed within a rectangular selection."), "wxnotepad",
                     wxOK | wxICON_WARNING, this);
        return;
    }
    const auto length = editor_->Send(Message::GetSelText);
    std::string selected(static_cast<size_t>(length) + 1, '\0');
    editor_->Send(Message::GetSelText, 0, reinterpret_cast<intptr_t>(selected.data()));
    auto originalSourceBytes = selected.size();
    if (document_.IsDefaultEncoding()) {
        const auto native = editor_->NativeSelectedBytes(false);
        originalSourceBytes = native.size() + 1;
        selected = NativeDefaultEncodingUnicode(native);
    }
    constexpr size_t OriginalMinimumCharacters = 1024;
    constexpr size_t OriginalAllocationAlignment = 16;
    const auto allocated = std::max(OriginalMinimumCharacters, (originalSourceBytes + OriginalAllocationAlignment - 1) &
                                                                   ~(OriginalAllocationAlignment - 1));
    auto result = EvaluateExpression(wxString::FromUTF8(selected.c_str()), allocated * 2 + OriginalMinimumCharacters);
    if (document_.IsDefaultEncoding()) {
        result.text = NativeDefaultEncodingText(result.text);
        result.error = NativeDefaultEncodingText(result.error);
    }
    const auto end = editor_->Send(Message::GetSelectionEnd);
    if (!result.error.empty()) {
        const auto position = ErrorPosition(*editor_, result, document_.IsDefaultEncoding());
        const auto error = result.error.utf8_string();
        editor_->Send(Message::ShowNotification, static_cast<uintptr_t>(position) << 2,
                      reinterpret_cast<intptr_t>(error.c_str()));
    } else if (!result.text.empty()) {
        const auto inserted = (" " + result.text).utf8_string();
        editor_->Send(Message::InsertText, end, reinterpret_cast<intptr_t>(inserted.c_str()));
        editor_->Send(Message::SetSel, end, end + static_cast<intptr_t>(inserted.size()));
    }
}
