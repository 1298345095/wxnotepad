#pragma once
#include "document/encoding/encoding_detection.h"
#include "document/encoding/legacy_encoded.h"
#include "document/file_variables.h"
#include "editor/native_byte_ranges.h"
#include <expected>

struct LoadedDocument {
    std::string text;
    NativeByteRanges raw;
    FileEncoding encoding;
    bool bom;
    bool systemDefault;
    bool systemOem;
    OriginalFileVariables variables;
};

wxString DecodeLoadedDocument(LoadedDocument& loaded, const EncodingOptions& options,
                              std::optional<unsigned> nativeAnsiCodePage, bool utf8Validated = false);
std::expected<LegacyEncoded, wxString> EncodeDocument(std::string bytes, EncodingChoice current,
                                                      const NativeByteRanges& raw);
