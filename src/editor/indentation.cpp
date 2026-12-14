#include "editor/editor_core.h"
#include "editor/command_undo_group.h"
#include "editor/character_boundary.h"
#include "editor/bookmarks.h"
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
    Send(forwards ? Message::LineIndent : Message::LineDedent);
}

int EditorControl::Core::IndentCaretLines(Message message) {
    namespace core = Scintilla::Internal;
    const CommandUndoGroup group(*this);
    auto original = sel;
    const auto revision = window_.DocumentRevision();
    const bool rectangle = sel.IsRectangular();
    Sci::Line anchorLine = 0;
    Sci::Line caretLine = 0;
    InvalidateWholeSelection();
    if (rectangle) {
        // A rectangle includes both endpoint rows even at column zero.
        // Indent one block so the core cannot exclude an individual row
        // or derive the next column from a full-line selection's end.
        anchorLine = pdoc->SciLineFromPosition(sel.Rectangular().anchor.Position());
        caretLine = pdoc->SciLineFromPosition(sel.Rectangular().caret.Position());
        sel.selType = core::Selection::SelTypes::stream;
        sel.SetSelection(core::SelectionRange(pdoc->LineEnd(std::max(anchorLine, caretLine)),
                                              pdoc->LineStart(std::min(anchorLine, caretLine))));
    } else {
        // Editor::Indent excludes a line-start endpoint and processes every
        // range separately. Include each caret line exactly once.
        for (size_t i = 0; i < sel.Count(); ++i) {
            auto& range = sel.Range(i);
            range = core::SelectionRange(pdoc->LineEnd(pdoc->SciLineFromPosition(range.caret.Position())));
        }
        const auto mainEnd = sel.MainCaret();
        sel.RemoveDuplicates();
        // Removing a duplicate main range promotes the preceding index,
        // which may belong to an unrelated line.
        if (sel.MainCaret() != mainEnd) {
            for (size_t i = 0; i < sel.Count(); ++i)
                if (sel.Range(i).caret.Position() == mainEnd) sel.SetMain(i);
        }
    }
    const auto result = ApplyIndent(message);
    if (revision == window_.DocumentRevision() || rectangle) {
        InvalidateWholeSelection();
        if (revision == window_.DocumentRevision()) {
            sel = std::move(original);
        } else {
            sel.selType = core::Selection::SelTypes::thin;
            sel.Rectangular() = core::SelectionRange(pdoc->LineStart(caretLine), pdoc->LineStart(anchorLine));
            SetRectangularRange();
        }
        InvalidateWholeSelection();
        SetLastXChosen();
        EnsureCaretVisible();
    }
    return result;
}

int EditorControl::Core::ApplyIndent(Message message) {
    if (message == Message::LineIndent) return ScintillaBase::KeyCommand(message);
    const Scintilla::Internal::UndoGroup group(pdoc);
    // Removing the last indentation between a lone CR and an LF would
    // collapse two logical lines. Complete the CR before dedenting the row.
    bool widened = false;
    for (size_t i = 0; !pdoc->IsReadOnly() && i < sel.Count(); ++i) {
        const auto range = sel.Range(i);
        const auto first = pdoc->SciLineFromPosition(range.Start().Position());
        auto last = pdoc->SciLineFromPosition(range.End().Position());
        if (first == last && message == Message::BackTab) {
            if (!pdoc->tabIndents) continue;
        } else if (range.End().Position() == pdoc->LineStart(last)) {
            --last;
        }
        for (auto line = last; line >= first; --line) {
            const auto start = pdoc->LineStart(line);
            if (!start || pdoc->CharAt(start - 1) != '\r') continue;
            const auto end = pdoc->LineEnd(line);
            if (start == end || pdoc->CharAt(end) != '\n' || pdoc->GetLineIndentPosition(line) != end ||
                pdoc->GetLineIndentation(line) > pdoc->IndentSize())
                continue;
            if (!pdoc->InsertString(start, "\n")) return 0;
            widened = true;
        }
    }
    if (widened) FixSelectionBoundaries(window_);
    if (message == Message::BackTab && NativeBackTab()) return 0;
    return ScintillaBase::KeyCommand(message);
}

// Adapted from Notepad4 EditAutoC.cpp::EditAutoIndent, pinned 89b8b36.
// Copyright and license: licenses/Notepad4.txt. Delimiter/colon/comment rules
// are scheme independent; keyword/fold rules use the selected original scheme.
void TypingAssistance::IndentNewLine() {
    using Scintilla::Message;
    // Editor::NewLine inserts every separator before sending one notification
    // per caret (two for CRLF, filtered in CharacterAdded). Even an unindented
    // line consumes its notification.
    const auto count = editor_.Send(Message::GetSelections);
    const auto index = count > 1 ? nextIndentSelection_++ : 0;
    if (index >= count) return;
    const auto position = editor_.Send(Message::GetSelectionNCaret, index);
    const auto line = editor_.Send(Message::LineFromPosition, position);
    if (line <= 0) return;
    const auto previousStart = editor_.Send(Message::PositionFromLine, line - 1);
    const auto previousEnd = editor_.Send(Message::GetLineEndPosition, line - 1);
    if (previousEnd == previousStart && EditorBookmarks::Remove(editor_, line - 1)) EditorBookmarks::Add(editor_, line);
    const auto length = editor_.Send(Message::LineLength, line - 1);
    if (length < 2) return;
    std::string previous(static_cast<size_t>(length) + 1, '\0');
    editor_.Send(Message::GetLine, line - 1, reinterpret_cast<intptr_t>(previous.data()));
    const auto contentLength = static_cast<size_t>(previousEnd - previousStart);
    // A native trail byte can look like an opening bracket or brace.
    const char last = contentLength && !editor_.IsNativeTrailByte(previousEnd - 1) ? previous[contentLength - 1] : '\0';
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
        if (count > 1) {
            // AddText collapses all selections to the main caret. A target
            // insertion lets the other carets move with the document.
            editor_.Send(Message::SetTargetRange, position, position);
            editor_.Send(Message::ReplaceTarget, insertion.size(), reinterpret_cast<intptr_t>(insertion.data()));
            if (editor_.DocumentRevision() != revision) {
                editor_.Send(Message::SetSelectionNAnchor, index, caret);
                editor_.Send(Message::SetSelectionNCaret, index, caret);
            }
            return;
        }
        editor_.Send(Message::AddText, insertion.size(), reinterpret_cast<intptr_t>(insertion.data()));
        if (indent && editor_.DocumentRevision() != revision) editor_.Send(Message::SetSel, caret, caret);
    }
}
