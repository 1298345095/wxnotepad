#pragma once

#include "document/encoding/legacy_encoded.h"
#include <optional>
#include <string>
#include <string_view>

std::optional<std::string> DecodeEucJp(std::string_view bytes, bool strict = false);
LegacyEncoded EncodeEucJp(std::string_view utf8);
