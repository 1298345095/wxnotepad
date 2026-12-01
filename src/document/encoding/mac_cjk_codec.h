#pragma once

#include "document/encoding/encoding_detection.h"
#include "document/encoding/legacy_encoded.h"
#include <string>

bool IsMacCjkEncoding(FileEncoding encoding);
std::optional<std::string> DecodeMacCjk(std::string_view bytes, FileEncoding encoding, bool strict = false);
LegacyEncoded EncodeMacCjk(std::string_view utf8, FileEncoding encoding);
