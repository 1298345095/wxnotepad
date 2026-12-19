#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>
#include <SciLexer.h>
#include <wx/scopeguard.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace {
bool EncloseBlockComment(EditorControl& editor, std::string_view open, std::string_view close, bool newLine,
                         bool alternative) {
    using Scintilla::Message;
    const auto selectionMode = static_cast<Scintilla::SelectionMode>(editor.Send(Message::GetSelectionMode));
    // The original line-comment fallback accepts a single rectangular row.
    // Multiple rows and thin carets cannot be represented by one enclosure.
    if (IsRectangularSelection(selectionMode) &&
        (!alternative || newLine || selectionMode == Scintilla::SelectionMode::Thin ||
         editor.Send(Message::GetSelections) != 1))
        return false;
    if (newLine) {
        // EditAutoC.cpp::EditEncloseSelectionNewLine: the delimiter lines
        // always end with the document EOL; a partial source line also
        // needs an EOL before its delimiter.
        const auto mode = static_cast<Scintilla::EndOfLine>(editor.Send(Message::GetEOLMode));
        const char* eol = mode == Scintilla::EndOfLine::CrLf ? "\r\n" : mode == Scintilla::EndOfLine::Cr ? "\r" : "\n";
        auto [start, end] = AlignedSelectionRange(editor);
        const bool wholeLines = IsWholeLineSelection(editor) && end < editor.Send(Message::GetLength);
        if (wholeLines) {
            // Move the closing marker past the selected line's own separator.
            const auto last = editor.Send(Message::LineFromPosition, end);
            end = editor.Send(Message::PositionFromLine, last + 1);
        }
        const auto marker = [&](std::string_view text, intptr_t position, bool followedBySource) {
            std::string result;
            if (!wholeLines &&
                position != editor.Send(Message::PositionFromLine, editor.Send(Message::LineFromPosition, position)))
                result += eol;
            result += text;
            // A generated CR must not consume a neighbouring empty LF line.
            const bool widen = followedBySource && mode == Scintilla::EndOfLine::Cr &&
                               editor.Send(Message::GetCharAt, position) == '\n';
            result += widen ? "\r\n" : eol;
            return result;
        };
        EncloseTextRange(editor, start, end, marker(open, start, start != end), marker(close, end, true));
        return true;
    }
    if (alternative) {
        // Match Toggle Line Comment's scope without changing the selection
        // that Undo records or expanding it if either delimiter is blocked.
        const auto end = editor.Send(Message::GetSelectionEnd);
        const auto first = editor.Send(Message::LineFromPosition, editor.Send(Message::GetSelectionStart));
        auto last = editor.Send(Message::LineFromPosition, end);
        if (last > first && IsExclusiveLineStart(editor, end, last)) --last;
        EncloseTextRange(editor, editor.Send(Message::PositionFromLine, first),
                         editor.Send(Message::GetLineEndPosition, last), open, close);
        return true;
    }
    return editor.EncloseSelection(wxString::FromUTF8(open.data(), open.size()),
                                   wxString::FromUTF8(close.data(), close.size()));
}

intptr_t FindDelimiter(EditorControl& editor, Scintilla::TextToFindFull& search, bool newLine) {
    using enum Scintilla::Message;
    auto& range = search.chrg;
    const bool forward = range.cpMin < range.cpMax;
    while (forward ? range.cpMin < range.cpMax : range.cpMin > range.cpMax) {
        const auto position = editor.Send(FindTextFull, 0, reinterpret_cast<intptr_t>(&search));
        if (position < 0 || !newLine) return position;

        // Whole-line removal requires a standalone marker. An inline example
        // or a longer word such as AutoIt's "#ceiling" is still comment text.
        const auto line = editor.Send(LineFromPosition, position);
        const auto lineEnd = editor.Send(GetLineEndPosition, line);
        if (editor.Send(GetLineIndentPosition, line) == position) {
            auto after = search.chrgText.cpMax;
            while (after < lineEnd) {
                const auto ch = editor.Send(GetCharAt, after);
                if (ch != ' ' && ch != '\t') break;
                ++after;
            }
            if (after == lineEnd) {
                // A standalone marker owns its indentation and line ending.
                search.chrgText = {editor.Send(PositionFromLine, line), editor.Send(PositionFromLine, line + 1)};
                return search.chrgText.cpMin;
            }
        }
        range.cpMin = forward ? lineEnd : editor.Send(PositionFromLine, line);
    }
    return -1;
}

// Group the line-comment styles and nesting rules of each block-comment
// command. D and AviSynth nest different markers from their command defaults.
struct CommentRules {
    int lexer;
    int lineStyle = 0;
    int secondLineStyle = 0;
    bool nested = false;

    bool IsLineStyle(int style) const {
        if (lexer == SCLEX_HTML || lexer == SCLEX_PHPSCRIPT) {
            if (style == js_style(SCE_JS_COMMENTLINE) || style == SCE_HB_COMMENTLINE) return true;
        }
        return style != 0 && (style == lineStyle || style == secondLineStyle);
    }
};

CommentRules RulesFor(intptr_t lexer) {
    static constexpr CommentRules rules[] = {
        {SCLEX_ASM, SCE_ASM_COMMENTLINE},
        {SCLEX_ASYMPTOTE, SCE_ASY_COMMENTLINE},
        {SCLEX_AUTOHOTKEY, SCE_AHK_COMMENTLINE},
        {SCLEX_AUTOIT3, SCE_AU3_COMMENT},
        {SCLEX_AVISYNTH, SCE_AVS_COMMENTLINE},
        {SCLEX_CANGJIE, SCE_CANGJIE_COMMENTLINE, SCE_CANGJIE_COMMENTLINEDOC, true},
        {SCLEX_CIL, SCE_CIL_COMMENTLINE},
        {SCLEX_CMAKE, SCE_CMAKE_COMMENT},
        {SCLEX_COFFEESCRIPT, SCE_COFFEESCRIPT_COMMENTLINE},
        {SCLEX_CPP, SCE_C_COMMENTLINE, SCE_C_COMMENTLINEDOC},
        {SCLEX_CSHARP, SCE_CSHARP_COMMENTLINE, SCE_CSHARP_COMMENTLINEDOC},
        {SCLEX_CSS, SCE_CSS_COMMENTLINE, SCE_CSS_COMMENTLINEDOC},
        {SCLEX_DART, SCE_DART_COMMENTLINE, SCE_DART_COMMENTLINEDOC, true},
        {SCLEX_DLANG, SCE_D_COMMENTLINE, SCE_D_COMMENTLINEDOC},
        {SCLEX_FSHARP, SCE_FSHARP_COMMENTLINE, SCE_FSHARP_COMMENTLINEDOC, true},
        {SCLEX_GO, SCE_GO_COMMENTLINE, SCE_GO_TASKMARKERLINE},
        {SCLEX_GRAPHVIZ, SCE_GRAPHVIZ_COMMENTLINE},
        {SCLEX_GROOVY, SCE_GROOVY_COMMENTLINE, SCE_GROOVY_COMMENTLINEDOC},
        {SCLEX_HASKELL, SCE_HA_COMMENTLINE, 0, true},
        {SCLEX_HAXE, SCE_HAXE_COMMENTLINE, SCE_HAXE_COMMENTLINEDOC},
        {SCLEX_INNOSETUP, SCE_INNO_COMMENT},
        {SCLEX_JAMFILE, SCE_JAM_COMMENTLINE},
        {SCLEX_JAVA, SCE_JAVA_COMMENTLINE, SCE_JAVA_COMMENTLINEDOC},
        {SCLEX_JAVASCRIPT, SCE_JS_COMMENTLINE, SCE_JS_COMMENTLINEDOC},
        {SCLEX_JSON, SCE_JSON_LINECOMMENT},
        {SCLEX_JULIA, SCE_JULIA_COMMENTLINE, 0, true},
        {SCLEX_KOTLIN, SCE_KOTLIN_COMMENTLINE, SCE_KOTLIN_COMMENTLINEDOC, true},
        {SCLEX_LATEX, SCE_L_COMMENT},
        {SCLEX_LISP, SCE_LISP_COMMENTLINE},
        {SCLEX_LUA, SCE_LUA_COMMENTLINE},
        {SCLEX_MATHEMATICA, SCE_MATHEMATICA_COMMENTLINE, 0, true},
        {SCLEX_MATLAB, SCE_MAT_COMMENT, 0, true},
        {SCLEX_NIM, SCE_NIM_COMMENTLINE, SCE_NIM_COMMENTLINEDOC, true},
        {SCLEX_NSIS, SCE_NSIS_COMMENTLINE},
        {SCLEX_OCAML, 0, 0, true},
        {SCLEX_PASCAL, SCE_PAS_COMMENTLINE},
        {SCLEX_PHPSCRIPT, SCE_PHP_COMMENTLINE},
        {SCLEX_POWERBUILDER, SCE_POWERBUILDER_COMMENTLINE, 0, true},
        {SCLEX_POWERSHELL, SCE_POWERSHELL_COMMENTLINE},
        {SCLEX_REBOL, SCE_REBOL_COMMENTLINE},
        {SCLEX_RUST, SCE_RUST_COMMENTLINE, SCE_RUST_COMMENTLINEDOC, true},
        {SCLEX_SCALA, SCE_SCALA_COMMENTLINE, 0, true},
        {SCLEX_SQL, SCE_SQL_COMMENTLINE, SCE_SQL_COMMENTLINEDOC},
        {SCLEX_SWIFT, SCE_SWIFT_COMMENTLINE, SCE_SWIFT_COMMENTLINEDOC, true},
        {SCLEX_TEXINFO, SCE_TEXINFO_COMMENT},
        {SCLEX_TYPST, SCE_TYPST_COMMENT_LINE, 0, true},
        {SCLEX_VERILOG, SCE_V_COMMENTLINE, SCE_V_COMMENTLINEDOC},
        {SCLEX_VHDL, SCE_VHDL_COMMENTLINE, SCE_VHDL_COMMENTLINEDOC},
        {SCLEX_WASM, SCE_WASM_COMMENTLINE, 0, true},
    };
    for (const auto& rule : rules)
        if (rule.lexer == lexer) return rule;
    return {static_cast<int>(lexer)};
}

bool FindNestedPair(EditorControl& editor, Scintilla::TextToFindFull& opening, Scintilla::TextToFindFull& closing,
                    Scintilla::CharacterRangeFull selection, bool newLine) {
    // Merge the two forward searches. Keep the next unused match so a long
    // sequence of openers never scans the same suffix for each closing marker.
    std::vector<Scintilla::CharacterRangeFull> stack;
    auto nextOpen = FindDelimiter(editor, opening, newLine);
    auto nextClose = FindDelimiter(editor, closing, newLine);
    while (nextClose >= 0) {
        const bool isOpen = nextOpen >= 0 && nextOpen < nextClose;
        const auto cursor = isOpen ? opening.chrgText.cpMax : closing.chrgText.cpMax;
        if (isOpen) {
            stack.push_back(opening.chrgText);
        } else if (!stack.empty()) {
            const auto candidate = stack.back();
            stack.pop_back();
            if (candidate.cpMin <= selection.cpMin && selection.cpMin < cursor && selection.cpMax <= cursor) {
                opening.chrgText = candidate;
                return true;
            }
        }
        if (nextOpen >= 0 && nextOpen < cursor) {
            opening.chrg.cpMin = cursor;
            nextOpen = FindDelimiter(editor, opening, newLine);
        }
        if (nextClose < cursor) {
            closing.chrg.cpMin = cursor;
            nextClose = FindDelimiter(editor, closing, newLine);
        }
    }
    return false;
}

bool FindBlockPair(EditorControl& editor, Scintilla::TextToFindFull& opening, Scintilla::TextToFindFull& closing,
                   Scintilla::CharacterRangeFull selection, bool newLine) {
    if (!opening.textLength || !closing.textLength) return false;
    const bool identical = std::string_view(opening.lpstrText, static_cast<size_t>(opening.textLength)) ==
                           std::string_view(closing.lpstrText, static_cast<size_t>(closing.textLength));
    const auto rules = RulesFor(editor.Send(Scintilla::Message::GetLexer));
    // MATLAB and Octave nest standalone markers. Scilab shares their lexer.
    if (!identical && rules.nested && (rules.lexer != SCLEX_MATLAB || newLine))
        return FindNestedPair(editor, opening, closing, selection, newLine);

    // Consume each marker once. A slash at either edge of the body
    // can otherwise form a false delimiter with the adjacent marker.
    for (;;) {
        if (FindDelimiter(editor, opening, newLine) < 0 || opening.chrgText.cpMin > selection.cpMin) return false;
        closing.chrg.cpMin = opening.chrgText.cpMax;
        if (FindDelimiter(editor, closing, newLine) < 0) return false;
        if (selection.cpMin < closing.chrgText.cpMax) break;
        opening.chrg.cpMin = closing.chrgText.cpMax;
    }
    if (selection.cpMax > closing.chrgText.cpMax) return false;
    if (identical) return true;
    // Prefer an inner opener touched by the selection, but never
    // borrow bytes from the closing marker or the previous block.
    const auto lastSelected = selection.cpMax > selection.cpMin ? selection.cpMax - 1 : selection.cpMin;
    if (lastSelected < opening.chrgText.cpMax) return true;
    opening.chrg = {std::min(closing.chrgText.cpMin, lastSelected + opening.textLength), opening.chrgText.cpMin};
    return FindDelimiter(editor, opening, newLine) >= 0;
}

bool IsBlockCommentStyle(intptr_t style, intptr_t lexer, int commentStyleLast) {
    const bool javaScriptComment = style == js_style(SCE_JS_COMMENTLINE) || style == js_style(SCE_JS_COMMENTBLOCK) ||
                                   style == js_style(SCE_JS_COMMENTBLOCKDOC) ||
                                   style == js_style(SCE_JS_COMMENTTAGAT) || style == js_style(SCE_JS_TASKMARKER);
    // Original EditAutoC.cpp::InitAutoCompletionCache adds these
    // noncontiguous embedded comment styles to commentStyleMarker.
    if (lexer == SCLEX_HTML)
        return style == SCE_H_COMMENT || style == SCE_H_XCCOMMENT || style == SCE_H_SGML_COMMENT ||
               style == SCE_H_SGML_1ST_PARAM_COMMENT || style == SCE_HB_COMMENTLINE || javaScriptComment ||
               style == css_style(SCE_CSS_COMMENTBLOCK) || style == css_style(SCE_CSS_CDO_CDC);
    if (lexer == SCLEX_PHPSCRIPT &&
        (style == SCE_H_COMMENT || style == SCE_H_SGML_COMMENT ||
         (style >= SCE_PHP_COMMENTLINE && style <= SCE_PHP_TASKMARKER) || javaScriptComment ||
         style == css_style(SCE_CSS_COMMENTBLOCK) || style == css_style(SCE_CSS_CDO_CDC)))
        return true;
    if (lexer == SCLEX_MARKDOWN &&
        (style == SCE_H_COMMENT || style == SCE_H_SGML_COMMENT || style == STYLE_COMMENT_LINK))
        return true;
    return style > 0 && style <= commentStyleLast;
}
} // namespace

std::pair<intptr_t, intptr_t> EditorControl::Core::BlockCommentRange(intptr_t position, int commentStyleLast) {
    using Scintilla::Message;
    const auto lexer = window_.Send(Message::GetLexer);
    const auto rules = RulesFor(lexer);
    const auto length = pdoc->LengthNoExcept();
    const bool canStyle =
        lexer != SCLEX_CONTAINER && !Scintilla::FlagSet(pdoc->Options(), Scintilla::DocumentOption::StylesNone);
    auto styled = canStyle ? pdoc->GetEndStyled() : length;
    const auto commentAt = [&](intptr_t offset) {
        // Finish the caret line first. In long comments, avoid dispatching
        // a separate colourisation request for every subsequent line.
        if (offset >= styled) {
            constexpr intptr_t styleChunkBytes = 4096;
            const auto count = offset == position ? 1 : std::min(styleChunkBytes, length - offset);
            window_.Send(Message::Colourise, styled, offset + count);
            styled = pdoc->GetEndStyled();
            if (styled <= offset) styled = length;
        }
        const auto style = pdoc->StyleIndexAt(offset);
        if (!IsBlockCommentStyle(style, lexer, commentStyleLast)) return false;
        // Keep same-line examples editable, but never pair one of their
        // delimiters with a marker in an independent comment on the next row.
        const auto ch = pdoc->CharAt(offset);
        return (ch != '\r' && ch != '\n') || !rules.IsLineStyle(style);
    };
    auto end = position;
    while (end < length && commentAt(end))
        ++end;
    auto start = position;
    if (end != position) {
        while (start > 0 && commentAt(start - 1))
            --start;
    }
    return {start, end};
}

bool TargetEditGroup::RemoveEnclosure(const Scintilla::CharacterRangeFull& opening,
                                      const Scintilla::CharacterRangeFull& closing) const {
    if (opening.cpMin == opening.cpMax) return DeleteTextRange(editor_, closing.cpMin, closing.cpMax);
    auto& core = *editor_.core_;
    wxON_BLOCK_EXIT_OBJ0(core.nativeBytes_, NativeByteHistory::FinishInsertion);
    // The later deletion cannot move the earlier bytes. Prepare their
    // provenance and Undo entry before either delimiter disappears.
    if (!editor_.Send(Scintilla::Message::GetReadOnly) && !core.RunNativeOperation([&] {
            core.nativeBytes_.ReserveDeferredDeletion(opening.cpMin, opening.cpMax, 0, core.pdoc->IsCollectingUndo());
        }))
        return false;
    return DeleteTextRange(editor_, closing.cpMin, closing.cpMax) &&
           DeleteTextRange(editor_, opening.cpMin, opening.cpMax);
}

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
bool EditorControl::ToggleBlockComments(std::string_view open, std::string_view close, int commentStyleLast,
                                        bool newLine, bool alternative) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 EditAutoC.cpp::EditUncommentBlock and
    // EditToggleCommentBlock. Include line and documentation comment styles.
    const auto enclose = [this, open, close, newLine, alternative] {
        return EncloseBlockComment(*this, open, close, newLine, alternative);
    };
    const auto selectionStart = Send(Message::GetSelectionStart);
    const auto selectionEnd = Send(Message::GetSelectionEnd);
    // Standalone markers own indentation and the trailing line break even
    // when the lexer only styles the marker. Test containment on the full
    // delimiter lines in FindBlockPair, not on the narrower style run.
    auto probe = selectionStart;
    if (newLine) {
        const auto indent = Send(Message::GetLineIndentPosition, Send(Message::LineFromPosition, selectionStart));
        if (selectionStart < indent && indent < selectionEnd) probe = indent;
    }
    auto [start, end] = core_->BlockCommentRange(probe, commentStyleLast);
    if (start == end || (!newLine && end < selectionEnd)) return enclose();
    // Adjacent comments can share one uninterrupted style run.
    const auto openLength = static_cast<Scintilla::Position>(open.size());
    const auto closeLength = static_cast<Scintilla::Position>(close.size());
    Scintilla::TextToFindFull opening{{start, end}, open.data(), openLength, {0, 0}};
    Scintilla::TextToFindFull closing{{start, end}, close.data(), closeLength, {0, 0}};
    if (!FindBlockPair(*this, opening, closing, {selectionStart, selectionEnd}, newLine)) return enclose();
    start = opening.chrgText.cpMin;
    end = closing.chrgText.cpMin;
    // Check both markers before removing either half of the pair.
    if (core_->RangeContainsProtected(start, opening.chrgText.cpMax) ||
        core_->RangeContainsProtected(end, closing.chrgText.cpMax))
        return true;
    const auto [alignedStart, alignedEnd] = AlignedSelectionRange(*this);
    const bool reversed = Send(Message::GetCurrentPos) < Send(Message::GetAnchor);
    const TargetEditGroup group(*this);
    const auto revision = DocumentRevision();
    const auto lines = Send(Message::GetLineCount);
    // Adjacent marker lines form one deletion. Removing the closing
    // line alone can turn the opening CR into CRLF and invalidate
    // the recorded end of the opening line.
    if (newLine) {
        if (opening.chrgText.cpMax == end) {
            closing.chrgText.cpMin = start;
            opening.chrgText.cpMax = start;
        } else {
            opening.chrgText.cpMax = LineDeletionEnd(*this, start, opening.chrgText.cpMax);
        }
        closing.chrgText.cpMax = LineDeletionEnd(*this, closing.chrgText.cpMin, closing.chrgText.cpMax);
    }
    if (!group.RemoveEnclosure(opening.chrgText, closing.chrgText)) return true;
    // Map pre-existing split character endpoints after both edits, so
    // Undo still records the original selection.
    if ((alignedStart != selectionStart || alignedEnd != selectionEnd) &&
        Send(Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream)) {
        const auto main = Send(Message::GetMainSelection);
        const auto mapped = [&](intptr_t position) {
            for (const auto& range : {closing.chrgText, opening.chrgText})
                position -= std::clamp<intptr_t>(position - range.cpMin, 0, range.cpMax - range.cpMin);
            return position;
        };
        if (alignedStart != selectionStart)
            Send(reversed ? Message::SetSelectionNCaret : Message::SetSelectionNAnchor, main, mapped(alignedStart));
        if (alignedEnd != selectionEnd)
            Send(reversed ? Message::SetSelectionNAnchor : Message::SetSelectionNCaret, main, mapped(alignedEnd));
    }
    core_->RepairLineEditSelections(revision, Send(Message::GetLineCount) < lines);
    return true;
}
