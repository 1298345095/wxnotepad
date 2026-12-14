#include "editor/editor_control.h"
#include "editor/character_boundary.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/win_edit_line_endings.h"
#include <ScintillaTypes.h>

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
    const auto [start, end] = EnclosureRange(*this);
    const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
    const auto prefix = EnclosureBytes(before, mode);
    const auto suffix = EnclosureBytes(after, mode);
    EncloseTextRange(*this, start, end, prefix, suffix);
    return true;
}

std::pair<intptr_t, intptr_t> EnclosureRange(EditorControl& editor) {
    using enum Scintilla::Message;
    auto start = editor.Send(GetSelectionStart);
    auto end = editor.Send(GetSelectionEnd);
    // Keep a caret empty and expand a byte selection outwards. Resolve both
    // offsets before inserting either delimiter can change the boundaries.
    if (!editor.Send(GetReadOnly)) {
        const bool empty = start == end;
        end = SnapToCharacterBoundary(editor, end, BoundaryDirection::Forward);
        start = empty ? end : SnapToCharacterBoundary(editor, start, BoundaryDirection::Backward);
    }
    return {start, end};
}

void EncloseTextRange(EditorControl& editor, intptr_t start, intptr_t end, std::string_view prefix,
                      std::string_view suffix) {
    using enum Scintilla::Message;
    const bool reversed = editor.Send(GetCurrentPos) < editor.Send(GetAnchor);
    const auto length = static_cast<intptr_t>(prefix.size());
    const TargetEditGroup group(editor);
    if (!prefix.empty() && !group.Insert(start, prefix)) return;
    if (!suffix.empty() && !group.Insert(end + length, suffix)) return;
    SetSelectionAfterEdit(editor, (reversed ? end : start) + length, (reversed ? start : end) + length);
}
