#include "editor/editor_core.h"

namespace core = Scintilla::Internal;
using Scintilla::CharacterClass;

namespace {
// Document::NextWordStart and NextWordEnd at Notepad4 89b8b36, with the pinned DBCS
// classifier for retained native characters inside the UTF-8 document.
intptr_t WordBoundary(const core::Document& doc, const NativeByteRanges& raw, const core::DBCSCharClassify& dbcs,
                      intptr_t position, Scintilla::Message message) {
    const bool left = message == Scintilla::Message::DelWordLeft;
    const bool trailingSpaces = message == Scintilla::Message::DelWordRight;
    const auto pair = [&](intptr_t start) {
        return dbcs.IsLeadByte(doc.UCharAt(start)) && dbcs.IsTrailByte(doc.UCharAt(start + 1));
    };
    auto chainStart = position;
    std::optional<CharacterClass> group;
    while (left ? position > 0 : position < doc.LengthNoExcept()) {
        const auto byte = left ? position - 1 : position;
        const auto range = std::ranges::upper_bound(raw, byte, {}, &NativeByteRange::end);
        CharacterClass current;
        intptr_t width;
        if (range == raw.end() || byte < range->start) {
            const auto ch = left ? doc.CharacterBefore(position) : doc.CharacterAfter(position);
            current = doc.WordCharacterClass(ch.character);
            width = ch.widthBytes;
        } else {
            if (left) {
                // Every adjacent pair in this chain is valid. Pair from its
                // start, reusing that boundary on subsequent backward steps.
                if (byte < chainStart) {
                    chainStart = byte;
                    while (chainStart > range->start && pair(chainStart - 1))
                        --chainStart;
                }
                width = (position - chainStart) % 2 ? 1 : 2;
            } else {
                width = position + 1 < range->end && pair(position) ? 2 : 1;
            }
            const auto start = left ? position - width : position;
            const auto lead = doc.UCharAt(start);
            if (width == 2)
                current =
                    dbcs.ClassifyCharacter(core::CharacterExtracted::DBCS(lead, doc.UCharAt(start + 1)).character);
            else
                current = lead < 0x80 ? doc.WordCharacterClass(lead) : dbcs.ClassifyCharacter(lead);
        }
        // Only NextWordStart moving right consumes spaces after the run.
        // Both other directions skip spaces before the run.
        if (group && current != *group && (!trailingSpaces || current != CharacterClass::space)) break;
        if (trailingSpaces || current != CharacterClass::space) group = current;
        position += left ? -width : width;
    }
    return position;
}
} // namespace

bool EditorControl::Core::DeleteNativeWordOrLine(Scintilla::Message message) {
    using enum Scintilla::Message;
    const bool left = message == DelWordLeft || message == DelLineLeft;
    if (!left && message != DelWordRight && message != DelWordRightEnd && message != DelLineRight) return false;
    const auto page = static_cast<int>(window_.nativeBufferCodePage_.value_or(0));
    if (!core::IsDBCSCodePage(page) || RawNativeBytes()->empty()) return false;

    // ScintillaBase::KeyCommand and Editor::DelWordOrLine, preserving
    // virtual space, protected ranges, multi-caret order and undo grouping.
    if (ac.Active()) AutoCompleteCancel();
    if (ct.inCallTipMode) ct.CallTipCancel();
    if (!additionalSelectionTyping) {
        InvalidateWholeSelection();
        sel.DropAdditionalRanges();
    }
    const core::DBCSCharClassify dbcs(page);
    const core::UndoGroup undo(pdoc, sel.Count() > 1 || !left);
    for (size_t i = 0; i < sel.Count(); ++i) {
        if (left)
            sel.Range(i).ClearVirtualSpace();
        else
            sel.Range(i) = core::SelectionRange(RealizeVirtualSpace(sel.Range(i).caret));
        auto caret = sel.Range(i).caret.Position();
        if (window_.IsNativeTrailByte(caret)) caret += left ? 1 : -1;
        const auto boundary = message == DelLineLeft    ? pdoc->LineStartPosition(caret)
                              : message == DelLineRight ? pdoc->LineEndPosition(caret)
                                                        : WordBoundary(*pdoc, *RawNativeBytes(), dbcs, caret, message);
        const auto start = left ? boundary : caret;
        const auto end = left ? caret : boundary;
        if (!RangeContainsProtected(start, end)) pdoc->DeleteChars(start, end - start);
    }
    sel.RemoveDuplicates();
    MovedCaret(sel.RangeMain().caret, core::SelectionPosition{}, true, caretPolicies);
    InvalidateWholeSelection();
    SetLastXChosen();
    return true;
}
