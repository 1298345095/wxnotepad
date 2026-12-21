#pragma once

#include "editor/editor_control.h"
#include <string_view>
#include <utility>

// Some Notepad4 commands reposition the selection even when read-only protection rejects the edit.
void SetSelectionAfterEdit(EditorControl& editor, intptr_t anchor, intptr_t caret);
std::pair<intptr_t, intptr_t> AlignedSelectionRange(EditorControl& editor);
void EncloseTextRange(EditorControl& editor, intptr_t start, intptr_t end, std::string_view prefix,
                      std::string_view suffix);
void RepairJoinedCharacters(EditorControl& editor);
void RepairLineEditSelections(EditorControl& editor, uint64_t previousRevision, bool mayJoinLines);
inline void RepairJoinedCharacters(EditorControl& editor, intptr_t previousLineCount) {
    if (editor.Send(Scintilla::Message::GetLineCount) < previousLineCount || editor.UsesNativeCharacterBoundaries())
        RepairJoinedCharacters(editor);
}

inline bool IsProtectedEdit(EditorControl& editor, intptr_t start, intptr_t end) {
    if (start != end) return editor.RangeContainsProtected(start, end);
    // Scintilla allows the two edges of a protected span, but skips
    // insertion points between protected bytes.
    return start > 0 && editor.RangeContainsProtected(start - 1, start) &&
           start < editor.Send(Scintilla::Message::GetLength) && editor.RangeContainsProtected(start, start + 1);
}

inline bool DeleteTextRange(EditorControl& editor, intptr_t start, intptr_t end) {
    if (start >= end) return true;
    const auto revision = editor.DocumentRevision();
    editor.Send(Scintilla::Message::DeleteRange, start, end - start);
    return editor.DocumentRevision() != revision;
}

// Delimiter and line commands repair selections even on read-only documents.
// A failed writable insertion must stop the command before it uses offsets
// calculated for text that was never inserted.
class TargetEditGroup final {
public:
    explicit TargetEditGroup(EditorControl& editor, bool manageUndo = true) : editor_(editor), manageUndo_(manageUndo) {
        if (manageUndo_) editor_.Send(Scintilla::Message::BeginUndoAction);
    }
    ~TargetEditGroup() {
        if (manageUndo_) editor_.Send(Scintilla::Message::EndUndoAction);
    }
    TargetEditGroup(const TargetEditGroup&) = delete;
    TargetEditGroup& operator=(const TargetEditGroup&) = delete;

    bool Insert(intptr_t position, std::string_view text) const {
        using enum Scintilla::Message;
        editor_.Send(SetTargetRange, position, position);
        const auto inserted = editor_.Send(ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
        return inserted == static_cast<intptr_t>(text.size()) || editor_.Send(GetReadOnly);
    }

private:
    EditorControl& editor_;
    const bool manageUndo_;
};
