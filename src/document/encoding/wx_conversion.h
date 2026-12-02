#pragma once

#include <wx/defs.h>
#include <optional>
#include <string>
#include <string_view>

class wxMBConv;

namespace EncodingConversion {
// Explicit lengths retain embedded NULs; a failed conversion has no value.
std::optional<std::wstring> ToWide(const wxMBConv& converter, std::string_view bytes);
std::optional<std::string> FromWide(const wxMBConv& converter, std::wstring_view text);
#ifdef __WXMSW__
// Original EditSaveFile zero-flags pages substitute without a loss prompt.
std::string EncodeWindowsZeroFlags(std::string_view utf8, unsigned codePage);
#endif
} // namespace EncodingConversion
