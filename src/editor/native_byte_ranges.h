#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct NativeByteRange {
    intptr_t start;
    intptr_t end;
    bool operator==(const NativeByteRange&) const = default;
};
using NativeByteRanges = std::vector<NativeByteRange>;
using NativeByteSnapshot = std::shared_ptr<const NativeByteRanges>;

struct NativeTextCopy {
    std::string bytes;
    NativeByteRanges raw;
};
