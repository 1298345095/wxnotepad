#pragma once

#include "editor/caret_appearance.h"
#include "editor/comment_commands.h"
#include "settings/original_settings_constants.h"

class IniDocument;

struct EditingPreferences {
    bool fixLineEndings = false;
    bool fixTrailingBlanks = false;
    CaretAppearance caret;
    int longLinesLimit = 80;
    bool markLongLines = false;
    int longLineMode = 1;
    int selectOption = SelectOption_Default;
    int autoInsertMask = AutoInsertMask_Default;
    AsmLineCommentChar asmLineCommentChar = AsmLineCommentChar::Semicolon;
    int markOccurrences = MarkOccurrenceOption_Default;
    int lineSelection = 1;
    int defaultEOLMode = 0;
    bool warnLineEndings = true;
    bool operator==(const EditingPreferences&) const = default;
};

namespace EditingPreferencesIO {
void Read(const IniDocument& document, EditingPreferences& values);
void Write(IniDocument& document, const EditingPreferences& values, const EditingPreferences* previous);
} // namespace EditingPreferencesIO
