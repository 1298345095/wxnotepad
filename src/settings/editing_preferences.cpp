#include "settings/editing_preferences.h"
#include "settings/ini_preference_reader.h"
#include "settings/ini_preference_writer.h"
#include <algorithm>
#include <utility>

namespace {
void EditingFields(const auto& visit) {
    visit("FixLineEndings", &EditingPreferences::fixLineEndings);
    visit("FixTrailingBlanks", &EditingPreferences::fixTrailingBlanks);
    visit("MarkLongLines", &EditingPreferences::markLongLines);
    visit("SelectOption", &EditingPreferences::selectOption);
    visit("AutoInsertMask", &EditingPreferences::autoInsertMask);
    visit("MarkOccurrences", &EditingPreferences::markOccurrences);
    visit("LineSelection", &EditingPreferences::lineSelection);
    visit("WarnLineEndings", &EditingPreferences::warnLineEndings);
}

void MergeChanges(EditingPreferences& values, const EditingPreferences& previous, const EditingPreferences& stored) {
    // Independent commands share these masks. Only locally changed bits win.
    for (const auto field : {&EditingPreferences::selectOption, &EditingPreferences::autoInsertMask,
                             &EditingPreferences::markOccurrences}) {
        const int changed = values.*field ^ previous.*field;
        values.*field = (values.*field & changed) | (stored.*field & ~changed);
    }
    const auto mergeCaret = [&](auto field) {
        if (values.caret.*field == previous.caret.*field) values.caret.*field = stored.caret.*field;
    };
    mergeCaret(&CaretAppearance::lineWidth);
    mergeCaret(&CaretAppearance::overstrikeBlock);
    mergeCaret(&CaretAppearance::blockAfterSelection);
    mergeCaret(&CaretAppearance::blinkPeriod);
}
} // namespace

namespace EditingPreferencesIO {
void Read(const IniDocument& document, EditingPreferences& values) {
    const EditingPreferences defaults;
    EditingFields(IniPreferenceReader{document, values, defaults});
    int caretStyle = document.ReadInt("CaretStyle", defaults.caret.lineWidth);
    values.caret.blockAfterSelection = caretStyle >= 100;
    caretStyle %= 100;
    values.caret.overstrikeBlock = caretStyle >= 10;
    values.caret.lineWidth = std::clamp(caretStyle % 10, 0, 3);
    values.caret.blinkPeriod = document.ReadInt("CaretBlinkPeriod", defaults.caret.blinkPeriod);
    values.longLinesLimit = std::clamp(document.ReadInt("LongLinesLimit", defaults.longLinesLimit), 0,
                                       OriginalSettingLimits::MaxLongLineColumn);
    values.longLineMode = std::clamp(document.ReadInt("LongLineMode", defaults.longLineMode), 1, 2);
    values.asmLineCommentChar = static_cast<AsmLineCommentChar>(
        std::clamp(document.ReadInt("AsmLineCommentChar", std::to_underlying(defaults.asmLineCommentChar)),
                   std::to_underlying(AsmLineCommentChar::Semicolon), std::to_underlying(AsmLineCommentChar::At)));
    values.defaultEOLMode = std::clamp(document.ReadInt("DefaultEOLMode", defaults.defaultEOLMode), 0, 2);
}

void Write(IniDocument& document, const EditingPreferences& current, const EditingPreferences* previous) {
    const EditingPreferences defaults;
    EditingPreferences stored;
    auto values = current;
    if (previous) {
        document.IndexValues();
        Read(document, stored);
        MergeChanges(values, *previous, stored);
    }
    const IniPreferenceWriter write{document, values, defaults, previous, stored};
    EditingFields(write);
    write("LongLinesLimit", &EditingPreferences::longLinesLimit);
    write("LongLineMode", &EditingPreferences::longLineMode);
    write("AsmLineCommentChar", &EditingPreferences::asmLineCommentChar);
    write("DefaultEOLMode", &EditingPreferences::defaultEOLMode);
    document.WriteInt("CaretStyle",
                      values.caret.lineWidth + (values.caret.overstrikeBlock ? 10 : 0) +
                          (values.caret.blockAfterSelection ? 100 : 0),
                      defaults.caret.lineWidth);
    document.WriteInt("CaretBlinkPeriod", values.caret.blinkPeriod, defaults.caret.blinkPeriod);
}
} // namespace EditingPreferencesIO
