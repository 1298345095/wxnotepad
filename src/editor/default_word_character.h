#pragma once

#include <array>
#include <cstdint>

// Original EditAutoC.cpp::DefaultWordCharSet, including every byte >= 128.
// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
inline constexpr std::array<uint32_t, 8> DefaultWordCharacterMask = {
    0, 0x03ff0000U, 0x87fffffeU, 0x07fffffeU, 0xffffffffU, 0xffffffffU, 0xffffffffU, 0xffffffffU};

constexpr bool IsDefaultWordCharacter(unsigned ch) noexcept {
    return ch < 256 && (DefaultWordCharacterMask[ch >> 5] & (1U << (ch & 31)));
}
