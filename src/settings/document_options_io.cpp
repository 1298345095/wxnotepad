#include "settings/document_options_io.h"
#include "settings/ini_preference_reader.h"
#include "settings/ini_preference_writer.h"
#include <algorithm>

namespace {
void EncodingFields(const auto& field) {
    field("DefaultEncoding", &EncodingOptions::defaultEncoding);
    field("SkipUnicodeDetection", &EncodingOptions::skipUnicodeDetection);
    field("LoadANSIasUTF8", &EncodingOptions::loadANSIasUTF8);
    field("LoadASCIIasUTF8", &EncodingOptions::loadASCIIasUTF8);
    field("LoadNFOasOEM", &EncodingOptions::loadNFOasOEM);
    field("NoEncodingTags", &EncodingOptions::noEncodingTags);
}

void FileWatchingFields(const auto& field) {
    field("FileWatchingMode", &FileWatchingOptions::mode);
    field("FileCheckInterval", &FileWatchingOptions::checkInterval, "Settings2");
    field("AutoReloadTimeout", &FileWatchingOptions::autoReloadDelay, "Settings2");
    field("FileWatchingOption", &FileWatchingOptions::flags);
    field("ResetFileWatching", &FileWatchingOptions::resetOnNewFile);
}
} // namespace

namespace DocumentOptionsIO {
EncodingOptions ReadEncoding(const IniDocument& document) {
    EncodingOptions values;
    EncodingFields(IniPreferenceReader{document, values, EncodingOptions{}});
    values.defaultEncoding = NormalizeEncodingSetting(values.defaultEncoding);
    // NoFileVariables is load-only in the original INI.
    values.noFileVariables = document.ReadBool("NoFileVariables", values.noFileVariables, "Settings2");
    return values;
}

FileWatchingOptions ReadFileWatching(const IniDocument& document) {
    FileWatchingOptions values;
    FileWatchingFields(IniPreferenceReader{document, values, FileWatchingOptions{}});
    values.mode = std::clamp(values.mode, FileWatchingMode::None, FileWatchingMode::AutoReload);
    return values;
}

void WriteEncoding(IniDocument& document, const EncodingOptions& values, const EncodingOptions* previous) {
    const EncodingOptions defaults;
    if (previous) document.IndexValues();
    const auto stored = previous ? ReadEncoding(document) : defaults;
    EncodingFields(IniPreferenceWriter{document, values, defaults, previous, stored});
}

void WriteFileWatching(IniDocument& document, const FileWatchingOptions& values, const FileWatchingOptions* previous) {
    const FileWatchingOptions defaults;
    if (previous) document.IndexValues();
    const auto stored = previous ? ReadFileWatching(document) : defaults;
    auto merged = values;
    if (previous) merged.flags = MergePreferenceFlags(values.flags, previous->flags, stored.flags);
    FileWatchingFields(IniPreferenceWriter{document, merged, defaults, previous, stored});
}
} // namespace DocumentOptionsIO
