#pragma once

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

struct LineChange {
    enum class Kind { Body, Paragraph, LineEnding };
    size_t begin;
    size_t end;
    size_t outputBegin;
    size_t outputEnd;
    Kind kind = Kind::Body;
};

// Only split a replacement if the logical lines correspond one to one.
// Collect offsets before editing, since the input can point into the document.
inline std::optional<std::vector<LineChange>> LineBodyChanges(std::string_view before, std::string_view after,
                                                              bool includeIdentical, bool convertEndings = false) {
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
        if (eol != resultEol && (!convertEndings || eol.empty() || resultEol.empty())) return std::nullopt;
        if ((source != end || output != resultEnd) &&
            (includeIdentical || before.substr(source, end - source) != after.substr(output, resultEnd - output)))
            changes.push_back({source, end, output, resultEnd});
        if (eol.empty()) return changes;
        if (eol != resultEol)
            changes.push_back(
                {end, end + eol.size(), resultEnd, resultEnd + resultEol.size(), LineChange::Kind::LineEnding});
        source = end + eol.size();
        output = resultEnd + resultEol.size();
    }
}
