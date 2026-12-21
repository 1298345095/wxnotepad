#pragma once

#include "editor/editor_control.h"
#include <string_view>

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
