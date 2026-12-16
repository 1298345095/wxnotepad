// Original Notepad4 89b8b36 Notepad4.cpp SCN_AUTOCSELECTION and
// ScintillaWin.cpp HandleLaTeXTabCompletion; licenses/Notepad4.txt.
#include "editor/character_boundary.h"
#include "editor/editor_core.h"
#include "editor/latex_input.h"
#include "editor/target_edit.h"
#include <LaTeXInput.h>
#include <algorithm>
#include <array>
#include <string_view>
#include <utility>
using Scintilla::Message;

namespace {
// Resolve the prospective command before editing. A popup replaces only
// the word, but conversion also consumes the preceding backslash and any
// sequence characters outside that word (such as the emoji colon).
bool ReplaceLatex(EditorControl& editor, intptr_t start, intptr_t caret, std::string_view candidate) {
    using enum Scintilla::Message;
    std::array<char, MaxLaTeXInputBufferLength> buffer{};
    if (candidate.size() >= buffer.size() || !std::ranges::all_of(candidate, IsLaTeXInputSequenceChar)) return false;
    const auto end = buffer.data() + buffer.size() - 1;
    auto ptr = std::copy_backward(candidate.begin(), candidate.end(), end);
    auto position = start;
    while (true) {
        if (!position || ptr == buffer.data()) return false;
        const auto ch = static_cast<char>(editor.Send(GetCharAt, --position));
        if (ch == '\\') break;
        if (!IsLaTeXInputSequenceChar(ch)) return false;
        *--ptr = ch;
    }
    if (editor.IsNativeTrailByte(position)) return false;
    const auto length = end - ptr;
    if (length < MinLaTeXInputSequenceLength) return false;
    const uint32_t character = GetLaTeXInputUnicodeCharacter(ptr, length);
    if (!character) return false;
    // Consume a recognized command's Tab even when replacement is blocked.
    if (IsProtectedEdit(editor, position, caret)) return true;
    // The lookup can return a surrogate pair or two separate BMP characters.
    const std::array<wchar_t, 2> utf16{static_cast<wchar_t>(character & 0xffff), static_cast<wchar_t>(character >> 16)};
    const std::wstring_view characters(utf16.data(), utf16[1] != 0 ? 2 : 1);
    std::string text(Scintilla::Internal::UTF8Length(characters), '\0');
    Scintilla::Internal::UTF8FromUTF16(characters, text.data(), text.size());
    editor.Send(SetTargetStart, position);
    editor.Send(SetTargetEnd, caret);
    const auto inserted = editor.Send(ReplaceTarget, text.size(), reinterpret_cast<intptr_t>(text.c_str()));
    // Consume Tab even when the edit failed, leaving the input sequence in place.
    if (inserted == static_cast<intptr_t>(text.size())) editor.Send(SetSel, position + inserted, position + inserted);
    return true;
}
} // namespace

bool CompleteLatex(EditorControl& editor) {
    using enum Scintilla::Message;
    if (editor.Send(AutoCActive) || editor.Send(GetSelections) > 1 || !editor.Send(GetSelectionEmpty) ||
        editor.Send(GetReadOnly) || editor.Send(GetSelectionNCaretVirtualSpace, 0))
        return false;
    const auto caret = editor.Send(GetCurrentPos);
    return ReplaceLatex(editor, caret, caret, {});
}

namespace {
struct CompletionText {
    std::string text;
    intptr_t offset;
    bool closeBrace = false;

    bool EndsWithPair() const { return closeBrace && offset + 1 == static_cast<intptr_t>(text.size()); }
};
CompletionText PrepareCompletionText(EditorControl& editor, std::string_view text, intptr_t caret) {
    CompletionText result{std::string(text), 0};
    const auto braces = result.text.find_first_of("([{<");
    if (braces == std::string::npos) {
        result.offset = result.text.size();
        return result;
    }
    auto position = caret;
    auto ch = editor.Send(Message::GetCharAt, position);
    while (ch == ' ' || ch == '\t')
        ch = editor.Send(Message::GetCharAt, ++position);
    const char brace = result.text[braces];
    if (brace == ch) {
        result.text.resize(braces);
        // Keep the document's spacing when reusing a keyword's opening brace.
        if (position > caret) {
            while (result.text.ends_with(' ') || result.text.ends_with('\t'))
                result.text.pop_back();
        }
        result.offset = static_cast<intptr_t>(result.text.size()) + (position - caret) + 1;
        return result;
    }
    result.offset = braces + 1;
    const int closing = brace == '(' ? ')' : brace + 2;
    if (ch == closing) {
        // A pending paint can leave an opening brace in a comment or string
        // indistinguishable from code during the backward match.
        const auto styled = editor.Send(Message::GetEndStyled);
        if (position >= styled) editor.Send(Message::Colourise, styled, position + 1);
        if (editor.Send(Message::BraceMatch, position, editor.Send(Message::PositionBefore, caret)) < 0)
            result.text.resize(braces + 1);
    } else {
        result.closeBrace = brace != '<' && result.text[braces + 1] == closing;
    }
    return result;
}
} // namespace

void EditorControl::Core::CompleteEachCall(size_t entered, std::string_view label) {
    // The list API broadcasts a single string. A word with delimiters can
    // require a different suffix at every validated, distinct range start.
    listType = 0;
    ct.CallTipCancel();
    const auto ranges = sel.SortedRanges();
    std::vector<CompletionText> choices;
    choices.reserve(ranges.size());
    size_t main = 0;
    for (const auto* range : ranges) {
        if (range == &sel.RangeMain()) main = choices.size();
        auto& choice = choices.emplace_back(PrepareCompletionText(window_, label, range->caret.Position()));
        if (choice.text.size() < entered) choice = {std::string(label), 0};
    }
    // Go backwards so a replacement cannot shift a prefix we still need.
    const auto remove = ac.ignoreCase ? static_cast<Sci::Position>(entered) : 0;
    for (size_t i = ranges.size(); i-- > 0;) {
        auto& range = *ranges[i];
        const auto end = RealizeVirtualSpace(range.caret).Position();
        const auto start = end - remove;
        const auto text = std::string_view(choices[i].text).substr(ac.ignoreCase ? 0 : entered);
        if (text.size() == static_cast<size_t>(remove) && RangeText(start, end) == text) continue;
        if (remove && !pdoc->DeleteChars(start, remove)) return;
        const auto inserted = pdoc->InsertString(start, text);
        if (inserted != static_cast<Sci::Position>(text.size())) return;
        range = Scintilla::Internal::SelectionRange(start + inserted);
    }
    // Match against the final context. Only the newly inserted close of a
    // pair can be removed, never the user's existing delimiter.
    for (size_t i = ranges.size(); i-- > 0;) {
        const auto end = ranges[i]->caret.Position();
        if (choices[i].EndsWithPair() && end < pdoc->Length() && window_.IsOpenBraceMatched(end - 2, end))
            pdoc->DeleteChars(end - 1, 1);
    }
    AutoCompleteNotifyCompleted('\0', Scintilla::CompletionMethods::SingleChoice,
                                sel.MainCaret() - static_cast<Sci::Position>(entered), choices[main].text.c_str());
    ac.Cancel();
}

bool InsertSingleCompletion(EditorControl& editor, const char* candidate, std::string_view prefix) {
    using enum Scintilla::Message;
    if (editor.Send(AutoCGetMulti) == std::to_underlying(Scintilla::MultiAutoComplete::Each) &&
        (editor.Send(GetSelections) > 1 || !editor.Send(GetSelectionEmpty)) &&
        std::string_view(candidate).find_first_of("([{<") != std::string_view::npos) {
        editor.core_->RunNativeOperation([&] {
            editor.core_->ShowCompletion(prefix.size(), reinterpret_cast<intptr_t>(candidate),
                                         EditorControl::Core::CompletionSource::Word);
        });
        return true;
    }
    const auto caret = editor.Send(GetCurrentPos);
    const auto prepared = PrepareCompletionText(editor, candidate, caret);
    if (prepared.text.size() >= prefix.size()) candidate = prepared.text.c_str();
    if (prefix == candidate) {
        editor.Send(AutoCCancel);
        return false;
    }
    // A sole choice skips the popup callback. Once the opening brace has
    // its actual style, look past the inserted pair for an existing close.
    const bool checkPair = prepared.EndsWithPair() && caret < editor.Send(GetLength);
    const TargetEditGroup group(editor, checkPair);
    const auto revision = editor.DocumentRevision();
    editor.Send(AutoCShow, prefix.size(), reinterpret_cast<intptr_t>(candidate));
    // Once can discard secondary ranges during insertion.
    if (checkPair && editor.DocumentRevision() != revision && !editor.Send(AutoCActive) &&
        editor.Send(GetSelections) == 1) {
        const auto end = caret - static_cast<intptr_t>(prefix.size()) + prepared.offset + 1;
        if (editor.Send(GetCurrentPos) == end && editor.Send(GetCharAt, end - 1) == prepared.text.back() &&
            editor.IsOpenBraceMatched(end - 2, end))
            DeleteTextRange(editor, end - 1, end);
    }
    return true;
}

void AcceptWordCompletion(EditorControl& editor, const WordCompletionSettings& settings,
                          const Scintilla::NotificationData& notification) {
    using Scintilla::CompletionMethods;
    const auto method = notification.listCompletionMethod;
    if ((method == CompletionMethods::Newline && !(settings.fillUpMask & CompletionFillUp::Enter)) ||
        (method == CompletionMethods::Tab && !(settings.fillUpMask & CompletionFillUp::Tab))) {
        editor.Send(Message::AutoCCancel);
        if (method == CompletionMethods::Newline)
            editor.Send(Message::NewLine);
        else if (!settings.latexInputMethod || !CompleteLatex(editor))
            editor.Send(Message::Tab);
        return;
    }
    const auto caret = editor.Send(Message::GetCurrentPos);
    // A popup keeps its original prefix start even if the caret moves.
    // A word cannot cross rows. ReplaceSel would otherwise delete everything
    // up to the new caret, reversing or widening invalid byte ranges as well.
    if (!notification.text || !*notification.text || notification.position < 0 || notification.position > caret ||
        (editor.Send(Message::AutoCActive) && caret != editor.CompletionState().prefixEnd) ||
        editor.Send(Message::LineFromPosition, notification.position) !=
            editor.Send(Message::LineFromPosition, caret) ||
        SnapToCharacterBoundary(editor, notification.position, BoundaryDirection::Backward) != notification.position ||
        SnapToCharacterBoundary(editor, caret, BoundaryDirection::Forward) != caret ||
        IsProtectedEdit(editor, notification.position, caret)) {
        editor.Send(Message::AutoCCancel);
        return;
    }
    const auto completion = PrepareCompletionText(editor, notification.text, caret);
    auto newPosition = notification.position + completion.offset;
    const bool convertLatex = method == CompletionMethods::Tab && settings.latexInputMethod;
    // Replacing identical bytes loses Redo and adds a spurious Undo before LaTeX conversion.
    const auto length = static_cast<intptr_t>(completion.text.size());
    if (caret - notification.position == length && editor.RangeUtf8(notification.position, caret) == completion.text) {
        // SetSel drops secondary ranges and columns even at the current
        // caret. Only move when reusing an existing delimiter requires it.
        if (newPosition != caret) editor.Send(Message::SetSel, newPosition, newPosition);
        editor.Send(Message::AutoCCancel);
        if (convertLatex) CompleteLatex(editor);
        return;
    }
    const auto anchor = editor.Send(Message::GetAnchor);
    const auto revision = editor.DocumentRevision();
    constexpr auto ok = std::to_underlying(Scintilla::Status::Ok);
    editor.Send(Message::SetStatus, ok);
    // One Tab can both finish a command and convert it to a symbol.
    // Keep the conversion in the same undo action as the prefix edit.
    const TargetEditGroup group(editor);
    if (editor.Send(Message::GetSelectionNCaretVirtualSpace, editor.Send(Message::GetMainSelection))) {
        if (notification.position != caret || !editor.core_->RealizeCompletionCaret()) {
            editor.Send(Message::AutoCCancel);
            return;
        }
        newPosition = editor.Send(Message::GetCurrentPos) + completion.offset;
    } else if (convertLatex && completion.offset == length &&
               ReplaceLatex(editor, notification.position, caret, completion.text)) {
        editor.Send(Message::AutoCCancel);
        return;
    } else {
        editor.Send(Message::SetSel, notification.position, caret);
    }
    if (editor.Send(Message::GetStatus) == ok)
        editor.Send(Message::ReplaceSel, 0, reinterpret_cast<intptr_t>(completion.text.c_str()));
    // ReplaceSel can delete the prefix before insertion fails. The proposed
    // caret then points into unrelated text, so skip brace removal and Tab.
    const bool unchanged = editor.DocumentRevision() == revision;
    const bool rejected = !editor.Send(Message::GetReadOnly) &&
                          (editor.Send(Message::GetStatus) != ok || (unchanged && !completion.text.empty()));
    if (rejected) {
        if (unchanged) editor.Send(Message::SetSel, anchor, caret);
    } else {
        editor.Send(Message::SetSel, newPosition, newPosition);
        if (completion.closeBrace && editor.IsOpenBraceMatched(newPosition - 1, newPosition + 1))
            editor.Send(Message::Clear);
    }
    editor.Send(Message::AutoCCancel);
    if (!rejected && convertLatex) CompleteLatex(editor);
}
