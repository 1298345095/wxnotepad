#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/native_byte_runs.h"
#include <SciLexer.h>
#include <algorithm>
#include <string_view>

using Scintilla::Message;

namespace {
constexpr std::string_view BracePairs = "()[]{}<>";
constexpr intptr_t BraceStyleChunkBytes = 4096;

intptr_t AdjacentBrace(EditorControl& editor, intptr_t caret) {
    const auto isBrace = [&](intptr_t position) {
        return BracePairs.contains(static_cast<char>(editor.Send(Message::GetCharAt, position))) &&
               !editor.IsNativeTrailByte(position);
    };
    if (isBrace(caret)) return caret;
    const auto before = editor.Send(Message::PositionBefore, caret);
    return isBrace(before) ? before : -1;
}

// A missing closer byte rules out a match, even if pending styles hide
// nested openers. Read each side separately to avoid moving the edit gap.
intptr_t NextClosingByte(EditorControl& editor, intptr_t start, intptr_t length, char closer) {
    const auto gap = editor.Send(Message::GetGapPosition);
    while (start < length) {
        const auto end = gap > start ? std::min(gap, length) : length;
        const auto* bytes = reinterpret_cast<const char*>(editor.Send(Message::GetRangePointer, start, end - start));
        const std::string_view text(bytes, static_cast<size_t>(end - start));
        if (const auto pos = text.find(closer); pos != text.npos) return start + static_cast<intptr_t>(pos);
        start = end;
    }
    return -1;
}
} // namespace

// Document::BraceMatch (Notepad4 89b8b36) sees only UTF-8 boundaries.
// Honor its scan start, nesting and lexer rules across retained native bytes.
intptr_t EditorControl::Core::MatchNativeBrace(intptr_t position, intptr_t start) {
    const auto brace = pdoc->CharAt(position);
    const auto index = BracePairs.find(brace);
    if (index == BracePairs.npos || window_.IsNativeTrailByte(position)) return -1;
    const auto opposite = BracePairs[index ^ 1];
    const auto direction = brace < opposite ? 1 : -1;
    // Keep the optimized core scan when no marked bytes occur on its path.
    const auto length = pdoc->LengthNoExcept();
    const auto first = start >= 0 ? start : position + direction;
    if (first < 0 || first >= length) return -1;
    const auto match = pdoc->BraceMatch(position, start);
    const auto last = match >= 0 ? match : (direction > 0 ? length - 1 : 0);
    if (!NativeByteRuns::Intersects(*RawNativeBytes(), std::min(first, last), std::max(first, last) + 1)) return match;
    const auto style = pdoc->StyleIndexAt(position);
    const auto styled = pdoc->GetEndStyled();
    intptr_t depth = 1;
    for (auto i = first; i >= 0 && i < length; i += direction) {
        const auto ch = pdoc->CharAt(i);
        if (ch != brace && ch != opposite) continue;
        if (i <= styled && pdoc->StyleIndexAt(i) != style) continue;
        if (window_.IsNativeTrailByte(i)) continue;
        depth += ch == brace ? 1 : -1;
        if (!depth) return i;
    }
    return -1;
}

void EditorControl::SetVisualBraceMatching(bool enabled) {
    matchBraces_ = enabled;
    if (enabled)
        core_->UpdateVisualBraceMatching();
    else
        // Original toggle clears the decoration while retaining the guide.
        Send(Message::BraceHighlight, static_cast<uintptr_t>(-1), -1);
}

void EditorControl::Core::UpdateVisualBraceMatching() {
    if (!window_.matchBraces_) return;
    // Original Notepad4.cpp::SCN_UPDATEUI at 89b8b36.
    const auto position = AdjacentBrace(window_, WndProc(Message::GetCurrentPos, 0, 0));
    const auto clear = [&] {
        WndProc(Message::BraceHighlight, static_cast<uintptr_t>(-1), -1);
        WndProc(Message::SetHighlightGuide, 0, 0);
    };
    if (position < 0) return clear();
    auto match = WndProc(Message::BraceMatch, position, -1);
    const auto styled = pdoc->GetEndStyled();
    const auto length = pdoc->LengthNoExcept();
    if (position < styled && styled < length && (match < 0 || match >= styled)) {
        // A provisional match outside the viewport can be inside a comment
        // or string. Limit automatic work to complete lines near the caret,
        // leaving longer ranges to idle styling or explicit navigation.
        const auto index = BracePairs.find(pdoc->CharAt(position));
        if (index != BracePairs.npos && index % 2 == 0) {
            auto limit = position + std::min(BraceStyleChunkBytes, length - position);
            if (limit < length) limit = pdoc->LineStartPosition(limit);
            if (limit > styled && NextClosingByte(window_, styled, limit, BracePairs[index + 1]) >= 0) {
                WndProc(Message::Colourise, 0, limit);
                match = WndProc(Message::BraceMatch, position, -1);
            }
            // An unstyled comment can supply a false closer, or a quoted
            // opener can hide the real one. Defer both green and red
            // feedback until idle styling confirms the result.
            const auto ready = pdoc->GetEndStyled();
            if (ready < length && (match < 0 || match >= ready)) {
                const auto lexer = WndProc(Message::GetLexer, 0, 0);
                if (lexer != SCLEX_NULL && lexer != SCLEX_CONTAINER &&
                    (match >= ready || NextClosingByte(window_, ready, length, BracePairs[index + 1]) >= 0))
                    return clear();
            }
        }
    }
    if (match >= 0) {
        WndProc(Message::BraceHighlight, position, match);
        const auto column = std::min(WndProc(Message::GetColumn, position, -1), WndProc(Message::GetColumn, match, -1));
        WndProc(Message::SetHighlightGuide, column, 0);
    } else {
        WndProc(Message::BraceBadLight, position, 0);
        WndProc(Message::SetHighlightGuide, 0, 0);
    }
}

void EditorControl::MatchBrace(bool select) {
    // Notepad4.cpp::IDM_EDIT_FINDMATCHINGBRACE/IDM_EDIT_SELTOMATCHINGBRACE
    // at 89b8b36; see licenses/Notepad4.txt.
    auto caret = Send(Message::GetCurrentPos);
    const auto position = AdjacentBrace(*this, caret);
    if (position < 0) return;
    // The core treats unstyled delimiters as candidates regardless of lexer style.
    // Style the source line first. Only a forward scan past the styled prefix
    // can still mistake delimiters inside strings or comments for code.
    if (position >= Send(Message::GetEndStyled)) Send(Message::Colourise, 0, position + 1);
    auto match = Send(Message::BraceMatch, position, -1);
    const auto index = BracePairs.find(static_cast<char>(Send(Message::GetCharAt, position)));
    if (index != BracePairs.npos && index % 2 == 0) {
        // A quoted opener can hide a real match just as a quoted closer
        // can create a false one. Grow the styled prefix geometrically
        // until the core finds a match inside it or reaches the end.
        const auto length = Send(Message::GetLength);
        auto styled = Send(Message::GetEndStyled);
        while (styled < length && (match < 0 || match >= styled)) {
            const auto chunk = std::max(BraceStyleChunkBytes, styled - position);
            auto through = styled + std::min(chunk, length - styled);
            if (match < 0) {
                const auto closer = NextClosingByte(*this, styled, length, BracePairs[index + 1]);
                if (closer < 0) return;
                through = std::max(through, closer + 1);
            }
            Send(Message::Colourise, 0, through);
            const auto next = Send(Message::GetEndStyled);
            if (next <= styled) break;
            styled = next;
            match = Send(Message::BraceMatch, position, -1);
        }
    }
    if (match < 0) return;
    if (!select) {
        Send(Message::GotoPos, match);
        return;
    }
    auto anchor = Send(Message::GetAnchor);
    const auto start = std::min(anchor, caret);
    const auto end = std::max(anchor, caret);
    if (match > position) {
        anchor = std::min(position, start);
        caret = std::max(match + 1, end);
    } else {
        anchor = std::max(position + 1, end);
        caret = std::min(match, start);
    }
    Send(Message::SetSel, anchor, caret);
}
