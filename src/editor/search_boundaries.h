#pragma once

#include "editor/editor_control.h"
#include <utility>

// The UTF-8 matcher cannot classify words in marked double-byte text.
// Match candidate bytes first, then use the same edges as Select Word.
class SearchBoundaries {
public:
    SearchBoundaries(EditorControl& editor, unsigned flags)
        : editor_(editor), native_(editor.UsesNativeWordBoundaries()),
          wordFlags_(native_ && !(flags & std::to_underlying(Scintilla::FindOption::RegExp))
                         ? flags &
                               std::to_underlying(Scintilla::FindOption::WholeWord | Scintilla::FindOption::WordStart)
                         : 0) {}

    unsigned CandidateFlags(unsigned flags) const { return flags & ~wordFlags_; }

    bool Accepts(intptr_t start, intptr_t end) const {
        using enum Scintilla::Message;
        if (!native_) return true;
        if (wordFlags_ & std::to_underlying(Scintilla::FindOption::WholeWord))
            return editor_.Send(IsRangeWord, start, end) != 0;
        if (editor_.IsNativeTrailByte(start) || editor_.IsNativeTrailByte(end)) return false;
        // Word Start accepts a prefix. Test the edge of the entire first
        // character class run, including punctuation, instead of the prefix.
        return !wordFlags_ || editor_.Send(IsRangeWord, start, editor_.Send(WordEndPosition, start, false));
    }

private:
    EditorControl& editor_;
    bool native_;
    unsigned wordFlags_;
};
