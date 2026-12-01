#pragma once

#include "document/encoding/legacy_encoded.h"
#include <optional>
#include <string>
#include <string_view>

std::optional<std::string> DecodeUtf7(std::string_view bytes);
// As with the other file codecs, callers validate UTF-8 before encoding.
LegacyEncoded EncodeUtf7(std::string_view utf8);
std::optional<std::string> DecodeHz(std::string_view bytes);
LegacyEncoded EncodeHz(std::string_view utf8);
