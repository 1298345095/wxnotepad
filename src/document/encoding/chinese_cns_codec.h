#pragma once

#include "document/encoding/legacy_encoded.h"
#include <optional>
#include <string>
#include <string_view>

std::optional<std::string> DecodeChineseCns(std::string_view bytes, bool strict);
LegacyEncoded EncodeChineseCns(std::string_view utf8);
