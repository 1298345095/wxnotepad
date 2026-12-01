#pragma once
#include "document/encoding/encoding_detection.h"
#include "document/encoding/legacy_encoded.h"
#include "editor/native_byte_history.h"
#include <string_view>

bool IsIso2022KrCnEncoding(FileEncoding encoding);
LegacyEncoded EncodeIso2022KrCn(std::string_view utf8, FileEncoding encoding, const NativeByteRanges& raw = {});
