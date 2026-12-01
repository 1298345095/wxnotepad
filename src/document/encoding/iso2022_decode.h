#pragma once
#include "editor/native_byte_history.h"
#include <optional>
#include <string>
#include <string_view>

// The original Windows ISO-2022 pages share designation and shift decoding.
std::optional<std::string> DecodeIso2022(std::string_view bytes, unsigned page, NativeByteRanges* raw = nullptr);
