#include "editor/editor_control.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/win_edit_line_endings.h"
#include <ScintillaTypes.h>
#include <string>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
std::string EnclosureBytes(const wxString& text, Scintilla::EndOfLine mode) {
    auto bytes = text.ToStdString(wxConvUTF8);
    ConvertWinEditLineEndings(bytes, mode);
    return bytes;
}
} // namespace

bool EditorControl::EncloseSelection(const wxString& before, const wxString& after) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditEncloseSelection.
    if (IsRectangularSelection(*this)) return false;
    if (before.empty() && after.empty()) return true;
    const auto [start, end] = AlignedSelectionRange(*this);
    const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
    const auto prefix = EnclosureBytes(before, mode);
    const auto suffix = EnclosureBytes(after, mode);
    EncloseTextRange(*this, start, end, prefix, suffix);
    return true;
}

void EncloseTextRange(EditorControl& editor, intptr_t start, intptr_t end, std::string_view prefix,
                      std::string_view suffix) {
    using enum Scintilla::Message;
    // Check both positions before the prefix can shift the suffix.
    if ((!prefix.empty() && IsProtectedEdit(editor, start, start)) ||
        (!suffix.empty() && IsProtectedEdit(editor, end, end)))
        return;
    const bool reversed = editor.Send(GetCurrentPos) < editor.Send(GetAnchor);
    const auto length = static_cast<intptr_t>(prefix.size());
    const TargetEditGroup group(editor);
    if (start == end && !prefix.empty() && !suffix.empty()) {
        // At a single insertion point the prefix must never meet the
        // original suffix. A temporary CRLF can move the row's markers.
        if (!group.Insert(start, std::string(prefix).append(suffix))) return;
    } else {
        if (!prefix.empty() && !group.Insert(start, prefix)) return;
        if (!suffix.empty() && !group.Insert(end + length, suffix)) return;
    }
    SetSelectionAfterEdit(editor, (reversed ? end : start) + length, (reversed ? start : end) + length);
}
