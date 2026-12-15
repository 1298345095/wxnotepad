#pragma once

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

struct LineChange {
    enum class Kind { Body, Paragraph, LineEnding, FollowingRows };
    size_t begin;
    size_t end;
    size_t outputBegin;
    size_t outputEnd;
    Kind kind = Kind::Body;
};

struct LineChangeOptions {
    bool includeIdentical = false;
    bool convertEndings = false;
    bool atLineStart = false;
    bool atDocumentEnd = false;
};

// Only skip complete rows. A suffix beginning inside CRLF does not
// represent a retained line start.
inline size_t RetainedRowSuffix(std::string_view before, std::string_view after) {
    if (before.size() > after.size()) std::swap(before, after);
    if (before.empty() || before.size() == after.size() || !after.ends_with(before)) return 0;
    const auto prefix = after.substr(0, after.size() - before.size());
    if (prefix.ends_with('\n') || (prefix.ends_with('\r') && !before.starts_with('\n'))) return before.size();
    return 0;
}

// Pair corresponding line bodies before editing any unmatched tail.
// Collect offsets before editing, since the input can point into the document.
inline std::optional<std::vector<LineChange>> LineBodyChanges(std::string_view before, std::string_view after,
                                                              LineChangeOptions options = {}) {
    std::vector<LineChange> changes;
    size_t source = 0;
    size_t output = 0;
    bool checkSuffix = options.atDocumentEnd && options.convertEndings;
    const auto split = [](std::string_view text, size_t start) {
        const auto end = std::min(text.find_first_of("\r\n", start), text.size());
        const auto eol = text.substr(end, text.substr(end).starts_with("\r\n") ? 2 : 1);
        return std::pair{end, eol};
    };
    for (;;) {
        const auto [end, eol] = split(before, source);
        const auto [resultEnd, resultEol] = split(after, output);
        if (eol != resultEol && !options.convertEndings) return std::nullopt;
        if (options.atDocumentEnd && (source == before.size() || output == after.size())) {
            if (source != before.size() || output != after.size())
                changes.push_back({source, before.size(), output, after.size()});
            return changes;
        }
        const bool different = before.substr(source, end - source) != after.substr(output, resultEnd - output);
        // Check once at the first differing body. Inserting or removing
        // whole lines here lets the suffix keep its original markers.
        if (different && checkSuffix && (source || options.atLineStart)) {
            checkSuffix = false;
            if (const auto kept = RetainedRowSuffix(before.substr(source), after.substr(output))) {
                changes.push_back({source, before.size() - kept, output, after.size() - kept});
                source = before.size() - kept;
                output = after.size() - kept;
                continue;
            }
        }
        if ((source != end || output != resultEnd) && (options.includeIdentical || different))
            changes.push_back({source, end, output, resultEnd});
        if (eol.empty() || resultEol.empty()) {
            if (eol == resultEol) return changes;
            // Empty tails may represent whole rows inserted or removed
            // before unselected text. Only pair two nonempty final bodies.
            if (source == end || output == resultEnd) return std::nullopt;
            if (!options.atDocumentEnd &&
                (end + eol.size() != before.size() || resultEnd + resultEol.size() != after.size()))
                return std::nullopt;
            // At EOF the remaining rows can be added or removed together
            // with the terminator. Keep the last paired body in the document
            // throughout the edit and Undo so it retains its line markers.
            changes.push_back({end, before.size(), resultEnd, after.size()});
            return changes;
        }
        if (eol != resultEol)
            changes.push_back(
                {end, end + eol.size(), resultEnd, resultEnd + resultEol.size(), LineChange::Kind::LineEnding});
        source = end + eol.size();
        output = resultEnd + resultEol.size();
    }
}
