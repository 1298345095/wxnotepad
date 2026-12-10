#pragma once

#include "document/encoding/encoding_detection.h"
#include "settings/file_watching_options.h"

class IniDocument;

namespace DocumentOptionsIO {
EncodingOptions ReadEncoding(const IniDocument& document);
FileWatchingOptions ReadFileWatching(const IniDocument& document);
void WriteEncoding(IniDocument& document, const EncodingOptions& values, const EncodingOptions* previous);
void WriteFileWatching(IniDocument& document, const FileWatchingOptions& values, const FileWatchingOptions* previous);
} // namespace DocumentOptionsIO
