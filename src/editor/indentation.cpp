#include "editor/editor_control.h"
#include "editor/editor_ids.h"
#include "editor/ascii_character.h"
#include "editor/generated/completion_constants.h"
#include <cstring>
#include <utility>
#include <ScintillaTypes.h>
#include <SciLexer.h>
#include <algorithm>
#include <string>
#include <string_view>

using Scintilla::Message;

namespace {
std::string IndentPadding(EditorControl& editor) {
    using enum Scintilla::Message;
    auto padding = editor.Send(GetIndent);
    char character = ' ';
    if (editor.Send(GetTabIndents)) {
        if (!editor.Send(GetUseTabs))
            padding = editor.Send(GetTabWidth);
        else {
            padding = 1;
            character = '\t';
        }
    }
    return std::string(static_cast<size_t>(padding), character);
}

void AppendClosingLine(EditorControl& editor, intptr_t line, bool delimiter, std::string_view leadingWhitespace,
                       std::string_view keywordEnd, std::string& insertion) {
    using enum Scintilla::Message;
    const auto next = editor.Send(GetCharAt, editor.Send(PositionFromLine, line));
    if (!keywordEnd.empty() || (delimiter && (next == '}' || next == ']' || next == ')'))) {
        const auto eol = static_cast<Scintilla::EndOfLine>(editor.Send(GetEOLMode));
        insertion += eol == Scintilla::EndOfLine::Lf ? "\n" : eol == Scintilla::EndOfLine::Cr ? "\r" : "\r\n";
        insertion += leadingWhitespace;
        insertion += keywordEnd;
    }
}

// Original keyword indentation uses the selected dialect and its folding list.
enum AutoIndentType { AutoIndentType_None, AutoIndentType_IndentOnly, AutoIndentType_IndentAndClose };
bool ContainsAsciiIgnoringCase(std::string_view text, std::string_view needle) {
    return std::search(text.begin(), text.end(), needle.begin(), needle.end(),
                       [](unsigned char left, unsigned char right) {
                           return Ascii::Lower(left) == Ascii::Lower(right);
                       }) != text.end();
}
#include "editor/generated/keyword_indentation.h"

void AdjustKeywordIndent(EditorControl& editor, intptr_t line, bool& indent, std::string_view& keywordEnd) {
    if (!indent || (editor.Send(Message::GetFoldLevel, line) & std::to_underlying(Scintilla::FoldLevel::HeaderFlag)))
        return;
    const auto parent = editor.Send(Message::GetFoldParent, line);
    if (parent + 1 != line) {
        indent = false;
        keywordEnd = {};
        return;
    }
    const auto child = editor.Send(Message::GetLastChild, parent, -1);
    if (editor.Send(Message::LineLength, child)) keywordEnd = {};
}
} // namespace

void EditorControl::IndentLines(bool forwards) {
    if (!Send(Message::GetReadOnly) && Send(Message::GetSelectionEmpty) && Send(Message::GetSelections) == 1 &&
        Send(Message::GetSelectionMode) ==
            static_cast<intptr_t>(std::to_underlying(Scintilla::SelectionMode::Stream))) {
        // The core excludes an endpoint at a line start. Move an empty
        // selection to its line end so the explicit line command includes it.
        const auto line = Send(Message::LineFromPosition, Send(Message::GetCurrentPos));
        Send(Message::GotoPos, Send(Message::GetLineEndPosition, line));
    }
    Send(forwards ? Message::LineIndent : Message::LineDedent);
}

// Adapted from Notepad4 EditAutoC.cpp::EditAutoIndent, pinned 89b8b36.
// Copyright and license: licenses/Notepad4.txt. Delimiter/colon/comment rules
// are scheme independent; keyword/fold rules use the selected original scheme.
void TypingAssistance::IndentNewLine() {
    using Scintilla::Message;
    const auto position = editor_.Send(Message::GetCurrentPos);
    const auto line = editor_.Send(Message::LineFromPosition, position);
    if (line <= 0) return;
    const auto previousStart = editor_.Send(Message::PositionFromLine, line - 1);
    const auto previousEnd = editor_.Send(Message::GetLineEndPosition, line - 1);
    if (previousEnd == previousStart && (editor_.Send(Message::MarkerGet, line - 1) & EditorMarker::BookmarkMask)) {
        editor_.Send(Message::MarkerDelete, line - 1, EditorMarker::Bookmark);
        editor_.Send(Message::MarkerAdd, line, EditorMarker::Bookmark);
    }
    const auto length = editor_.Send(Message::LineLength, line - 1);
    if (length < 2) return;
    std::string previous(static_cast<size_t>(length) + 1, '\0');
    editor_.Send(Message::GetLine, line - 1, reinterpret_cast<intptr_t>(previous.data()));
    const auto contentLength = static_cast<size_t>(previousEnd - previousStart);
    const char last = contentLength ? previous[contentLength - 1] : '\0';
    const bool delimiter = last == '{' || last == '[' || last == '(';
    const bool comment = (last == '*' || last == '!') && contentLength >= 3 && previous[contentLength - 3] == '/' &&
                         previous[contentLength - 2] == '*';
    bool indent = delimiter || last == ':' || comment;
    const auto first = previous.find_first_not_of(" \t");
    std::string insertion = previous.substr(0, first);
    const auto leading = static_cast<intptr_t>(insertion.size());
    std::string_view keywordEnd;
    if (!indent && styles_.autoIndentWordStyle != 0 && first < contentLength &&
        editor_.Send(Message::GetStyleIndexAt, previousStart + leading) == styles_.autoIndentWordStyle) {
        AutoIndentType type;
        const char* end = EditKeywordIndent(SyntaxFor(styles_.language), previous.c_str() + first, &type);
        if (end) keywordEnd = end;
        indent = type != AutoIndentType_None;
        if (type == AutoIndentType_IndentAndClose && end) AdjustKeywordIndent(editor_, line, indent, keywordEnd);
    }
    auto caret = position + leading;
    if (indent) {
        if (comment) {
            insertion += " *";
            caret += 2;
        } else {
            const auto padding = IndentPadding(editor_);
            insertion += padding;
            caret += static_cast<intptr_t>(padding.size());
        }
        AppendClosingLine(editor_, line, delimiter, std::string_view(previous.data(), static_cast<size_t>(leading)),
                          keywordEnd, insertion);
    }
    if (!insertion.empty()) {
        const auto revision = editor_.DocumentRevision();
        editor_.Send(Message::AddText, insertion.size(), reinterpret_cast<intptr_t>(insertion.data()));
        if (indent && editor_.DocumentRevision() != revision) editor_.Send(Message::SetSel, caret, caret);
    }
}
