#pragma once

#include "diagnostics/print.h"
#include "editor_test_helpers.h"
#include "file_helpers.h"
#include "native_search_helpers.h"
#include <array>
#include <string_view>
#include <vector>

namespace TestTransliteration {
inline constexpr std::array StateMessages{
    Scintilla::Message::GetAnchor,        Scintilla::Message::GetCurrentPos,    Scintilla::Message::GetModify,
    Scintilla::Message::CanUndo,          Scintilla::Message::CanRedo,          Scintilla::Message::GetSelections,
    Scintilla::Message::GetMainSelection, Scintilla::Message::GetSelectionMode, Scintilla::Message::GetCodePage,
    Scintilla::Message::GetEOLMode,       Scintilla::Message::GetReadOnly};
using StateValues = std::array<intptr_t, StateMessages.size()>;

inline void RequireState(EditorControl* editor, std::string_view text, const StateValues& values,
                         std::string_view context) {
    if (TestEditor::Text(editor) != text) {
        DiagnosticPrint::Print(stderr, "{}: document bytes differ\n", context);
        throw TestEditor::Failure("selection conversion matches frozen original bytes");
    }
    for (size_t index = 0; index < StateMessages.size(); ++index) {
        const auto actual = editor->Send(StateMessages[index]);
        if (actual != values[index]) {
            DiagnosticPrint::Print(stderr, "{}: state field {} actual={} expected={}\n", context, index, actual,
                                   values[index]);
            throw TestEditor::Failure("selection conversion matches original endpoints, history and format state");
        }
    }
}

inline void CompareFrozenState(EditorControl* editor, const std::vector<std::string>& fields, size_t offset,
                               std::string_view description) {
    StateValues values;
    for (size_t index = 0; index < values.size(); ++index)
        values[index] = std::stoll(fields.at(offset + 1 + index));
    RequireState(editor, TestFiles::Unhex(fields.at(offset)), values, description);
}

inline void RequireSelectionRanges(EditorControl* editor, const std::vector<std::string>& fields,
                                   size_t firstAnchorColumn, const char* message) {
    using enum Scintilla::Message;
    constexpr size_t SelectionStride = 2;
    for (intptr_t index = 0; index < editor->Send(GetSelections); ++index) {
        const auto anchorColumn = firstAnchorColumn + index * SelectionStride;
        if (editor->Send(GetSelectionNAnchor, index) != std::stoll(fields.at(anchorColumn)) ||
            editor->Send(GetSelectionNCaret, index) != std::stoll(fields.at(anchorColumn + 1)))
            throw TestEditor::Failure(message);
    }
}

inline void PrepareReferenceFont(EditorControl* editor) {
#ifdef __WXGTK__
    // Keep the frozen rectangle's Latin/CJK column grid independent of GTK's
    // proportional default font and separately selected CJK fallback face.
    auto fonts = editor->Fonts();
    fonts.codeStyle = fonts.textStyle = "font:Noto Sans Mono CJK SC; size:12";
    editor->SetFontSettings(fonts);
    ApplyFontSettings(*editor, SyntaxLanguage::PlainText);
    editor->Send(Scintilla::Message::StyleClearAll);
#else
    (void)editor;
#endif
}

inline void ResetSelection(EditorControl* editor, std::string_view text, std::string_view shape) {
    using enum Scintilla::Message;
    TestEditor::ResetStream(editor, "", 0, 0, Scintilla::EndOfLine::CrLf);
    editor->Send(AddText, text.size(), reinterpret_cast<intptr_t>(text.data()));
    editor->Send(SetSel, shape == "reverse" ? text.size() : 0,
                 shape == "reverse" || shape == "empty" ? 0 : static_cast<intptr_t>(text.size()));
    editor->Send(EmptyUndoBuffer);
    editor->Send(SetSavePoint);
}

inline void PrepareSelection(EditorFrame* frame, std::string_view text, std::string_view shape) {
    using enum Scintilla::Message;
    auto* editor = frame->Editor();
    if (shape == "multiple") {
        // The original capture chooses Unicode scalars, including LF inside
        // CRLF. SCI_POSITIONBEFORE treats CRLF as one unit.
        const auto decoded = wxString::FromUTF8(text.data(), text.size());
        const auto first = wxString(decoded[0]).utf8_string().size();
        const auto last = text.size() - wxString(decoded.Last()).utf8_string().size();
        editor->Send(SetMultipleSelection, 1);
        editor->Send(SetSelection, first, 0);
        editor->Send(AddSelection, last, text.size());
    } else if (shape == "rectangle") {
        editor->Send(SetSelectionMode, std::to_underlying(Scintilla::SelectionMode::Rectangle));
        editor->Send(SetRectangularSelectionAnchor, 0);
        editor->Send(SetRectangularSelectionCaret, text.size());
    }
    editor->Send(AppendText, 1, reinterpret_cast<intptr_t>("!"));
    NativeSearch::DispatchEvents(frame);
    editor->Send(Undo);
    NativeSearch::DispatchEvents(frame);
    if (shape == "readonly") editor->Send(SetReadOnly, 1);
}
} // namespace TestTransliteration
