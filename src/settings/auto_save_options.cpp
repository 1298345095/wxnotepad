#include "settings/auto_save_options.h"
#include "settings/ini_preference_writer.h"

namespace {
constexpr char FlagsKey[] = "AutoSaveOption";
constexpr char PeriodKey[] = "AutoSavePeriod";
} // namespace

namespace AutoSaveOptionsIO {
AutoSaveOptions Read(const IniDocument& document) {
    return {document.ReadInt(FlagsKey, AutoSaveOption::Default),
            static_cast<uint32_t>(document.ReadInt(PeriodKey, AutoSaveOption::DefaultPeriodMilliseconds))};
}

void Write(IniDocument& document, const AutoSaveOptions& values, const AutoSaveOptions* previous) {
    const AutoSaveOptions defaults;
    const auto stored = previous ? Read(document) : defaults;
    auto merged = values;
    if (previous) merged.flags = MergePreferenceFlags(values.flags, previous->flags, stored.flags);
    const IniPreferenceWriter write{document, merged, defaults, previous, stored};
    write(FlagsKey, &AutoSaveOptions::flags);
    write(PeriodKey, &AutoSaveOptions::periodMilliseconds);
}
} // namespace AutoSaveOptionsIO
