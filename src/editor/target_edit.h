#pragma once

#include "editor/editor_control.h"
#include <string_view>

// Delimiter and line commands repair selections even on read-only documents.
// A failed writable insertion must stop the command before it uses offsets
// calculated for text that was never inserted.
class LineInsertionGroup final {
public:
    explicit LineInsertionGroup(EditorControl& editor) : editor_(editor) {
        editor_.Send(Scintilla::Message::BeginUndoAction);
    }
    ~LineInsertionGroup() { editor_.Send(Scintilla::Message::EndUndoAction); }
    LineInsertionGroup(const LineInsertionGroup&) = delete;
    LineInsertionGroup& operator=(const LineInsertionGroup&) = delete;

    bool Insert(intptr_t position, std::string_view text) const {
        using enum Scintilla::Message;
        editor_.Send(SetTargetRange, position, position);
        const auto inserted = editor_.Send(ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.data()));
        return inserted == static_cast<intptr_t>(text.size()) || editor_.Send(GetReadOnly);
    }

private:
    EditorControl& editor_;
};
