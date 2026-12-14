#pragma once

#include "editor/editor_control.h"
#include <SciLexer.h>
#include <stdexcept>

namespace TestEditor {
class ProtectedStyle {
public:
    explicit ProtectedStyle(EditorControl* editor)
        : editor_(editor), lexer_(editor->Send(Scintilla::Message::GetLexer)) {
        using enum Scintilla::Message;
        editor_->Send(SetLexer, SCLEX_CONTAINER);
        editor_->Send(StyleSetChangeable, locked, 0);
        editor_->Send(TextHeight);
    }
    ProtectedStyle(const ProtectedStyle&) = delete;
    ProtectedStyle& operator=(const ProtectedStyle&) = delete;
    ~ProtectedStyle() {
        editor_->Send(Scintilla::Message::StyleSetChangeable, locked, 1);
        editor_->Send(Scintilla::Message::SetLexer, lexer_);
    }
    void Protect(intptr_t position) const {
        using enum Scintilla::Message;
        editor_->Send(StartStyling, position);
        editor_->Send(SetStyling, 1, locked);
        if (editor_->Send(GetStyleIndexAt, position) != locked) throw std::runtime_error("protected style missing");
    }

private:
    static constexpr int locked = 60;
    EditorControl* editor_;
    intptr_t lexer_;
};
} // namespace TestEditor
