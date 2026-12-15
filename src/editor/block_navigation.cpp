#include "editor/editor_control.h"
#include "editor/fold_levels.h"
#include "editor/selection_scope.h"
#include <utility>
#include <algorithm>
#include <ScintillaTypes.h>
#include <ScintillaStructures.h>

namespace {
using Scintilla::Message;
constexpr auto FoldHeader = static_cast<intptr_t>(std::to_underlying(Scintilla::FoldLevel::HeaderFlag));
constexpr auto FoldNumber = static_cast<intptr_t>(std::to_underlying(Scintilla::FoldLevel::NumberMask));

intptr_t PreviousBlock(EditorControl& editor, intptr_t current, intptr_t line, intptr_t level, bool sibling) {
    auto candidate = current - 1;
    intptr_t first = -1;
    level &= FoldNumber;
    while (candidate >= 0) {
        const auto candidateLevel = editor.Send(Message::GetFoldLevel, candidate);
        if (!(candidateLevel & FoldHeader) || candidate == line) {
            --candidate;
            continue;
        }
        if (!sibling || level >= (candidateLevel & FoldNumber)) return candidate;
        if (first < 0) first = candidate;
        candidate = editor.Send(Message::GetFoldParent, candidate);
    }
    return sibling && first >= 0 ? first : line;
}

intptr_t PrepareBlockCandidates(EditorControl& editor, intptr_t first, intptr_t count, bool indentation) {
    constexpr intptr_t batchLines = 256;
    const auto last = first + std::min(count - first, batchLines) - 1;
    auto through = EnsureFoldLevels(editor, last, false);
    if (!indentation || through >= count - 1) return through;
    // A trailing gap leaves the preceding header undecided. Search the
    // resolved prefix before looking beyond this batch for the next statement.
    while (through >= first && IndentationGap(editor, through + 1))
        --through;
    return through >= first ? through : EnsureFoldLevels(editor, first, true);
}

intptr_t NextBlock(EditorControl& editor, intptr_t current, intptr_t line, intptr_t level, bool sibling,
                   bool indentation) {
    using enum Scintilla::Message;
    const auto count = editor.Send(GetLineCount);
    auto candidate = current + 1;
    intptr_t first = -1;
    // GetLastChild can style the entire enclosing block. Only a sibling
    // search from its header needs to skip that block before scanning.
    intptr_t lastChild = -1;
    if (sibling && (level & FoldHeader)) {
        lastChild = LastFoldChild(editor, current, indentation);
        if (lastChild > 0) candidate = lastChild + 1;
    }
    level &= FoldNumber;
    // Scan beyond the viewport without forcing the lexer to process the entire file.
    auto styledThrough = current;
    while (candidate < count) {
        if (candidate > styledThrough) styledThrough = PrepareBlockCandidates(editor, candidate, count, indentation);
        const auto candidateLevel = editor.Send(GetFoldLevel, candidate);
        if (!(candidateLevel & FoldHeader)) {
            ++candidate;
            continue;
        }
        if (!sibling || level >= (candidateLevel & FoldNumber)) return candidate;
        if (first < 0) first = candidate;
        candidate = LastFoldChild(editor, candidate, indentation, candidateLevel) + 1;
    }
    if (sibling && first >= 0) return first;
    if (line >= 0 && lastChild < 0) lastChild = LastFoldChild(editor, line, indentation);
    return lastChild;
}
} // namespace

void EditorControl::FocusSelectionBoundary(bool start) {
    using enum Scintilla::Message;
    if (IsRectangularSelection(*this)) return;
    const auto main = Send(GetMainSelection);
    const std::pair anchor{Send(GetAnchor), Send(GetSelectionNAnchorVirtualSpace, main)};
    const std::pair caret{Send(GetCurrentPos), Send(GetSelectionNCaretVirtualSpace, main)};
    if (anchor == caret) return;
    // Swapping the existing range keeps secondary selections, line mode
    // and both virtual columns intact.
    if (start ? caret > anchor : caret < anchor) Send(SwapMainAnchorCaret);
    Send(EnsureVisible, Send(LineFromPosition, Send(GetCurrentPos)));
    Send(ScrollCaret);
    Send(ChooseCaretX);
}

// Adapted from Notepad4 Edit.cpp::EditGotoBlock at 89b8b36; see licenses/Notepad4.txt.
void EditorControl::GoToBlock(BlockNavigation command) {
    using Scintilla::Message;
    const auto position = Send(Message::GetCurrentPos);
    const auto current = Send(Message::LineFromPosition, position);
    const bool indentation = NeedsFoldIndentation(*this, styleLanguage_);
    EnsureFoldLevels(*this, current, indentation);
    auto line = current;
    const auto level = Send(Message::GetFoldLevel, line);
    if (!(level & FoldHeader)) line = Send(Message::GetFoldParent, line);
    switch (command) {
        using enum BlockNavigation;
    case Start:
        break;
    case End:
        if (line >= 0) line = LastFoldChild(*this, line, indentation);
        break;
    case Previous:
    case PreviousSibling: {
        line = PreviousBlock(*this, current, line, level, command == PreviousSibling);
        break;
    }
    case Next:
    case NextSibling: {
        line = NextBlock(*this, current, line, level, command == NextSibling, indentation);
        break;
    }
    }
    if (line >= 0 && line != current) {
        const Scintilla::CharacterRangeFull range{line, Send(Message::GetColumn, position, current)};
        JumpToPosition(Send(Message::FindColumnEx,
                            static_cast<uintptr_t>(std::to_underlying(Scintilla::ColumnType::Default)),
                            reinterpret_cast<intptr_t>(&range)));
    }
}
