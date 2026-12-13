#pragma once

#include <wx/defs.h>
#ifdef __WXMSW__
#include "document/encoding/legacy_encoded.h"
#endif
#include <exception>
#include <optional>
#include <string>
#include <string_view>

class wxMBConv;

namespace EncodingConversion {
// Propagate a failed native conversion through all text runs to EncodeDocument.
struct ConversionFailure : std::exception {};
// Explicit lengths retain embedded NULs; a failed conversion has no value.
std::optional<std::wstring> ToWide(const wxMBConv& converter, std::string_view bytes);
std::optional<std::string> FromWide(const wxMBConv& converter, std::wstring_view text);
#ifdef __WXMSW__
std::optional<std::string> DecodeWindowsCodePage(std::string_view bytes, unsigned codePage, bool strict);
LegacyEncoded EncodeWindowsNoBestFit(std::string_view utf8, unsigned codePage);
// Original EditSaveFile zero-flags pages substitute without a loss prompt.
std::string EncodeWindowsZeroFlags(std::string_view utf8, unsigned codePage);
#endif
} // namespace EncodingConversion
