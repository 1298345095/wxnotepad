#include "editor/editor_core.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/win_edit_line_endings.h"
#include <ScintillaTypes.h>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
struct ModifyLinesText {
    std::string prefix;
    std::string suffix;
    intptr_t lineCount = 0;
    intptr_t number = 0;
    size_t width = 1;
    char substitution = '\0';
    bool padZero = false;

    ModifyLinesText(const wxString& text, intptr_t firstLine, intptr_t lastLine, Scintilla::EndOfLine mode) {
        prefix = text.ToStdString(wxConvUTF8);
        if (const auto nul = prefix.find('\0'); nul != prefix.npos) prefix.resize(nul);
        lineCount = ConvertWinEditLineEndings(prefix, mode);
        ParseSubstitution(firstLine, lastLine);
    }

    bool Empty() const noexcept { return prefix.empty() && !substitution; }

    void ParseSubstitution(intptr_t firstLine, intptr_t lastLine) {
        size_t position = 0;
        while ((position = prefix.find("$(", position)) != std::string::npos) {
            auto token = position + 2;
            const bool zero = token < prefix.size() && prefix[token] == '0';
            if (zero) ++token;
            if (token + 1 < prefix.size() && (prefix[token] == 'L' || prefix[token] == 'N' || prefix[token] == 'I') &&
                prefix[token + 1] == ')') {
                substitution = prefix[token];
                padZero = zero;
                number = substitution == 'N';
                auto count = substitution == 'L' ? lastLine + 1 : lastLine - firstLine + number;
                while (count >= 10) {
                    ++width;
                    count /= 10;
                }
                suffix = prefix.substr(token + 2);
                prefix.resize(position);
                break;
            }
            position = token;
        }
    }

    std::string InsertText(intptr_t line) {
        if (!substitution) return prefix;
        auto digits = std::to_string(substitution == 'L' ? line + 1 : number);
        if (digits.size() < width) digits.insert(0, width - digits.size(), padZero ? '0' : ' ');
        ++number;
        return prefix + digits + suffix;
    }
};
} // namespace

bool EditorControl::ModifyLines(const wxString& before, const wxString& after, bool skipEmpty) {
    using Scintilla::Message;
    // Adapted from Notepad4 89b8b36 Edit.cpp::EditModifyLines.
    if (IsRectangularSelection(*this)) return false;
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    const auto firstLine = Send(Message::LineFromPosition, start);
    auto lastLine = Send(Message::LineFromPosition, end);
    if (lastLine > firstLine && IsExclusiveLineStart(*this, end, lastLine)) --lastLine;
    // Use the same NUL-terminated fields for validation and insertion.
    // A substitution alone still supplies text even with no literal prefix.
    const auto mode = static_cast<Scintilla::EndOfLine>(Send(Message::GetEOLMode));
    ModifyLinesText prefix(before, firstLine, lastLine, mode);
    ModifyLinesText suffix(after, firstLine, lastLine, mode);
    if (prefix.Empty() && suffix.Empty()) return true;
    // Check all requested insertions before changing any row. Include
    // line breaks so a protected empty line is checked as well.
    if (RangeContainsProtected(Send(Message::PositionFromLine, firstLine),
                               Send(Message::PositionFromLine, lastLine + 1))) {
        for (auto line = firstLine; line <= lastLine; ++line) {
            const auto left = Send(Message::PositionFromLine, line);
            const auto right = Send(Message::GetLineEndPosition, line);
            if (skipEmpty && left == right) continue;
            if ((!prefix.Empty() && IsProtectedEdit(*this, left, left)) ||
                (!suffix.Empty() && IsProtectedEdit(*this, right, right)))
                return true;
        }
    }
    const TargetEditGroup group(*this);
    const auto revision = DocumentRevision();
    const bool multiline = prefix.lineCount || suffix.lineCount;
    for (auto line = firstLine, destination = firstLine; line <= lastLine; ++line, ++destination) {
        const auto lineStart = Send(Message::PositionFromLine, destination);
        auto lineEnd = Send(Message::GetLineEndPosition, destination);
        if (skipEmpty && lineStart == lineEnd) continue;
        // A field's leading LF or trailing CR can join a document separator.
        // Use the actual byte and line deltas, including rejected insertions.
        const auto lines = multiline ? Send(Message::GetLineCount) : 0;
        if (!prefix.Empty()) {
            if (!group.Insert(lineStart, prefix.InsertText(line))) return true;
            lineEnd += Send(Message::GetTargetEnd) - lineStart;
        }
        if (!suffix.Empty() && !group.Insert(lineEnd, suffix.InsertText(line))) return true;
        if (multiline) destination += Send(Message::GetLineCount) - lines;
    }
    if (start != end) {
        const auto anchor = Send(Message::PositionFromLine, firstLine);
        const auto caret = Send(Message::PositionFromLine, lastLine + 1);
        if (Send(Message::GetCurrentPos) < Send(Message::GetAnchor))
            Send(Message::SetSel, caret, anchor);
        else
            Send(Message::SetSel, anchor, caret);
    } else {
        core_->RepairLineEditSelections(revision, multiline);
    }
    return true;
}
