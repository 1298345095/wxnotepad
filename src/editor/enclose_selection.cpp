#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/win_edit_line_endings.h"
#include <ScintillaTypes.h>
#include <wx/scopeguard.h>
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

bool TargetEditGroup::Enclose(intptr_t start, intptr_t end, std::string_view prefix, std::string_view suffix) const {
    if (prefix.empty()) return suffix.empty() || Insert(end, suffix);
    if (suffix.empty()) return Insert(start, prefix);
    // At a single insertion point a temporary CRLF between the prefix
    // and the old suffix could move the row's markers.
    if (start == end) return Insert(start, std::string(prefix).append(suffix));

    const auto insertBoth = [&] {
        if (!Insert(start, prefix)) return false;
        return Insert(end + (editor_.Send(Scintilla::Message::GetTargetEnd) - start), suffix);
    };
    auto& core = *editor_.core_;
    if (core.RawNativeBytes()->empty() || editor_.Send(Scintilla::Message::GetReadOnly)) return insertBoth();
    bool inserted = false;
    core.RunNativeOperation([&] {
        wxON_BLOCK_EXIT_OBJ0(core.nativeBytes_, NativeByteHistory::FinishInsertion);
        core.nativeBytes_.ReserveEnclosure(start, end);
        inserted = insertBoth();
    });
    return inserted;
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
    if (start != end && editor.Send(GetReadOnly)) {
        // The original enclosure command still addresses the proposed
        // suffix after a rejected prefix, including its out-of-range status.
        if (!prefix.empty()) group.Insert(start, prefix);
        if (!suffix.empty()) group.Insert(end + length, suffix);
    } else if (!group.Enclose(start, end, prefix, suffix)) {
        return;
    }
    SetSelectionAfterEdit(editor, (reversed ? end : start) + length, (reversed ? start : end) + length);
}
