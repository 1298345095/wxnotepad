#pragma once

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

struct LineChange {
    size_t begin;
    size_t end;
    size_t outputBegin;
    size_t outputEnd;
    bool paragraph = false;
};

// Only split a replacement if all logical line endings correspond exactly.
// Collect offsets before editing, since the input can point into the document.
inline std::optional<std::vector<LineChange>> LineBodyChanges(std::string_view before, std::string_view after,
                                                              bool includeIdentical) {
    std::vector<LineChange> changes;
    size_t source = 0;
    size_t output = 0;
    const auto split = [](std::string_view text, size_t start) {
        const auto end = std::min(text.find_first_of("\r\n", start), text.size());
        const auto eol = text.substr(end, text.substr(end).starts_with("\r\n") ? 2 : 1);
        return std::pair{end, eol};
    };
    for (;;) {
        const auto [end, eol] = split(before, source);
        const auto [resultEnd, resultEol] = split(after, output);
        if (eol != resultEol) return std::nullopt;
        if ((source != end || output != resultEnd) &&
            (includeIdentical || before.substr(source, end - source) != after.substr(output, resultEnd - output)))
            changes.push_back({source, end, output, resultEnd});
        if (eol.empty()) return changes;
        source = end + eol.size();
        output = resultEnd + eol.size();
    }
}
