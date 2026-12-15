#include "search/search_session.h"
#include "search/search_limits.h"
#include "search/find_text.h"
#include "editor/editor_control.h"
#include "editor/native_byte_runs.h"
#include "editor/search_boundaries.h"
#include "editor/selection_scope.h"
#include "editor/target_edit.h"
#include "editor/ascii_character.h"
#include "editor/platform/utf8_scalar.h"
#include <cstdint>
#include <expected>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <algorithm>

namespace {
// Adapted from Notepad4 89b8b36, src/EditEncoding.cpp TransformBackslashes
// (BSD-3-Clause; see licenses/Notepad4.txt). The editor uses UTF-8 on every host.
int ReadHexEscape(std::string_view input, size_t start, size_t count) {
    if (start + count > input.size()) return -1;
    int value = 0;
    for (size_t index = start; index < start + count; ++index) {
        const auto digit = Ascii::HexDigit(input[index]);
        if (digit < 0) return -1;
        value = (value << 4) | digit;
    }
    return value;
}

void AppendUnicodeEscape(std::string_view input, size_t& index, int value, std::string& output) {
    if (value < 0xd800 || value > 0xdbff || index + 2 >= input.size() || input[index + 1] != '\\' ||
        input[index + 2] != 'u') {
        WindowsUtf8::AppendScalar(output, value);
        return;
    }
    const int second = ReadHexEscape(input, index + 3, 4);
    if (second < 0 || (second >= 0xd800 && second <= 0xdbff)) {
        WindowsUtf8::AppendScalar(output, value);
        return;
    }
    index += 6;
    if (second >= 0xdc00 && second <= 0xdfff) {
        WindowsUtf8::AppendScalar(output, 0x10000 + ((value - 0xd800) << 10) + second - 0xdc00);
    } else {
        WindowsUtf8::AppendScalar(output, value);
        WindowsUtf8::AppendScalar(output, second);
    }
}

bool TransformEscape(std::string_view input, size_t& index, std::string& output, NativeByteRanges* raw) {
    const char next = input[index + 1];
    constexpr std::string_view escapes = "\\abefnrtv";
    constexpr std::string_view values = "\\\a\b\x{1b}\f\n\r\t\v";
    const auto found = escapes.find(next);
    if (found != std::string_view::npos) {
        output.push_back(values[found]);
        ++index;
        return true;
    }
    if (next != 'x' && next != 'u') return false;
    const size_t digits = next == 'x' ? 2 : 4;
    const int value = ReadHexEscape(input, index + 2, digits);
    if (value < 0) return false;
    index += digits + 1;
    if (next == 'x') {
        if (raw) {
            const auto position = static_cast<intptr_t>(output.size());
            if (!raw->empty() && raw->back().end == position)
                ++raw->back().end;
            else
                raw->push_back({position, position + 1});
        }
        output.push_back(static_cast<char>(value));
    } else
        AppendUnicodeEscape(input, index, value, output);
    return true;
}

std::string TransformBackslashes(const wxString& text, bool transform, NativeByteRanges* raw = nullptr) {
    const auto utf8 = text.utf8_str();
    std::string input(utf8.data(), utf8.length());
    if (!transform) return input;
    std::string output;
    for (size_t index = 0; index < input.size() && input[index]; ++index) {
        const char ch = input[index];
        if (ch == '\\' && index + 1 < input.size() && TransformEscape(input, index, output, raw)) continue;
        output.push_back(ch);
    }
    return output;
}
// Adapted from Notepad4 89b8b36, src/Edit.cpp EscapeWildcards
// (BSD-3-Clause; see licenses/Notepad4.txt). Documents use UTF-8, without DBCS pairs.
std::string EscapeWildcards(std::string_view input) {
    std::string output;
    for (char ch : input) {
        // The built-in regex compiler treats a literal NUL as a backslash.
        if (ch == '\0') {
            output += "\\x00";
            continue;
        }
        if (ch == '*') {
            output.push_back('.');
        } else if (ch == '?') {
            ch = '.';
        } else if (ch == '.' || ch == '^' || ch == '$' || ch == '\\' || ch == '[' || ch == ']' || ch == '+') {
            output.push_back('\\');
        }
        output.push_back(ch);
    }
    return output;
}

struct ReplacementCursor {
    intptr_t position;
    intptr_t limit;
};
struct MatchRange {
    intptr_t start;
    intptr_t end;
};

size_t CharacterClassEnd(std::string_view query, size_t start) {
    auto i = start + 1;
    if (i < query.size() && query[i] == '^') ++i;
    if (i < query.size() && query[i] == ']') ++i; // Initial literal ].
    for (; i < query.size(); ++i) {
        if (query[i] == ']') return i;
        if (query[i] == '\\') {
            if (++i < query.size() && query[i] == 'c') ++i;
        } else if (query[i] == '[' && i + 1 < query.size() && std::string_view(":.=").contains(query[i + 1])) {
            // POSIX character classes, collating elements and equivalence classes.
            const char delimiter = query[i + 1];
            i = query.find(']', i + 2);
            if (i == std::string_view::npos || query[i - 1] != delimiter) return std::string_view::npos;
        }
    }
    return std::string_view::npos;
}

struct BoostPatternModes {
    bool multiline = true;
    bool extended = false;
};

// Zero stops the scan at unsupported groups.
size_t BoostGroupPrefix(std::string_view group, BoostPatternModes& active) {
    if (group.starts_with("(?:") || group.starts_with("(?=") || group.starts_with("(?!") || group.starts_with("(?>") ||
        group.starts_with("(?|"))
        return 3;
    if (group.starts_with("(?<=") || group.starts_with("(?<!")) return 4;
    // In a conditional, scan the assertion as a nested group. A group
    // number or name is metadata, even if the name contains a caret.
    if (group.starts_with("(?(?")) return 2;
    const auto digit = [&](size_t index) { return index < group.size() && group[index] >= '0' && group[index] <= '9'; };
    if (group.starts_with("(?(") || group.starts_with("(?&") || group.starts_with("(?P>") ||
        group.starts_with("(?R)") || digit(2) || ((group.starts_with("(?+") || group.starts_with("(?-")) && digit(3))) {
        const auto end = group.find(')', 3);
        return end == group.npos ? 0 : end + 1;
    }
    // Skip capture names and inline comments, including any literal |^.
    if (group.starts_with("(?<") || group.starts_with("(?'") || group.starts_with("(?#")) {
        const auto closing = group[2] == '<' ? '>' : group[2] == '\'' ? '\'' : ')';
        const auto end = group.find(closing, 3);
        return end == std::string_view::npos ? 0 : end + 1;
    }
    const auto end = group.find_first_not_of("imsx-", 2);
    if (end == std::string_view::npos || end == 2 || (group[end] != ':' && group[end] != ')')) return 0;
    const auto modes = group.substr(2, end - 2);
    const auto off = modes.find('-');
    const auto disabled = off == std::string_view::npos ? std::string_view{} : modes.substr(off);
    if (modes.contains('m')) active.multiline = !disabled.contains('m');
    if (modes.contains('x')) active.extended = !disabled.contains('x');
    return end + 1;
}

// Skip the entire escape, including any literal ^ in its argument.
size_t RegexEscapeEnd(std::string_view query, size_t start) {
    const auto rest = query.substr(start);
    if (rest.starts_with(R"(\Q)")) {
        const auto end = query.find(R"(\E)", start + 2);
        return end == query.npos ? end : end + 1;
    }
    if (rest.starts_with(R"(\c)")) return start + 2;
    if (rest.size() >= 3 && (rest[1] == 'g' || rest[1] == 'k')) {
        const auto delimiter = rest[2];
        if (delimiter == '{' || delimiter == '<' || delimiter == '\'')
            return query.find(delimiter == '{' ? '}' : delimiter == '<' ? '>' : '\'', start + 3);
    }
    return start + 1;
}

// Boost regex_traits_defaults.hpp::is_separator also recognizes form
// feed, NEL, line separator and paragraph separator in a Scintilla line.
bool EndsWithBoostSeparator(std::string_view bytes) {
    if (static_cast<unsigned char>(bytes.back()) < 0x80) return bytes.back() == '\f';
    return bytes.ends_with("\u0085") || bytes.ends_with("\u2028") || bytes.ends_with("\u2029");
}

size_t FirstRegexLineEnd(std::string_view text) {
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') return i + (text.substr(i).starts_with("\r\n") ? 2 : 1);
        if (text[i] == '\n' || EndsWithBoostSeparator(text.substr(0, i + 1))) return i + 1;
    }
    return text.size();
}

enum class LineStart { None, Editor, BoostOnly };

LineStart LineStartAt(EditorControl& editor, intptr_t position, bool boostAnchors) {
    using enum Scintilla::Message;
    if (!position || editor.Send(PositionFromLine, editor.Send(LineFromPosition, position)) == position)
        return LineStart::Editor;
    if (!boostAnchors) return LineStart::None;
    constexpr intptr_t maxSeparatorBytes = std::string_view("\u2029").size();
    const auto length = std::min(position, maxSeparatorBytes);
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(GetRangePointer, position - length, length));
    return EndsWithBoostSeparator({bytes, static_cast<size_t>(length)}) ? LineStart::BoostOnly : LineStart::None;
}

// Visit classes, escapes, comments and group prefixes as complete tokens.
// Mode changes apply to subsequent tokens within the same group.
bool VisitBoostPattern(std::string_view query, auto visit) {
    BoostPatternModes active;
    const bool trackModes = query.contains("(?") && query.find_first_of("xm") != std::string_view::npos;
    std::vector<BoostPatternModes> outerModes;
    for (size_t i = 0; i < query.size(); ++i) {
        const auto start = i;
        const auto outer = active;
        const char ch = query[i];
        const auto rest = query.substr(i);
        if (active.extended && ch == '#') {
            i += FirstRegexLineEnd(rest) - 1;
        } else if (ch == '[') {
            i = CharacterClassEnd(query, i);
            if (i == query.npos) return false;
        } else if (ch == '\\') {
            i = RegexEscapeEnd(query, i);
            if (i >= query.size()) {
                if (!rest.starts_with(R"(\Q)")) return false;
                i = query.size() - 1;
            }
        } else if (ch == '(') {
            if (rest.starts_with("(?")) {
                const auto prefix = BoostGroupPrefix(rest, active);
                if (!prefix) return false;
                i += prefix - 1;
            }
            // A condition closes before its branches. Calls, comments and
            // unscoped modifiers instead end at their closing parenthesis.
            if (trackModes && (query[i] != ')' || rest.starts_with("(?("))) outerModes.push_back(outer);
        } else if (ch == ')' && !outerModes.empty()) {
            active = outerModes.back();
            outerModes.pop_back();
        }
        visit(start, query.substr(start, i - start + 1), outer);
    }
    return true;
}

wxString SingleLineBoostPattern(const wxString& text) {
    std::string result;
    const auto append = [&](size_t, std::string_view token, BoostPatternModes modes) {
        if (token.find_first_of("\r\n") == token.npos) {
            result.append(token);
            return;
        }
        // Boost also ends a free-spacing comment at form feed. Preserve
        // the comment without letting it consume the rest of the pattern.
        const bool comment = modes.extended && token.front() == '#';
        const bool quoted = token.starts_with(R"(\Q)");
        const bool ignored = (modes.extended && token.size() == 1) || token.starts_with("(?#");
        const bool controlEscapes = token.front() == '[' || token.starts_with(R"(\c)");
        bool escaped = false;
        for (size_t i = 0; i < token.size(); ++i) {
            const char ch = token[i];
            if (controlEscapes && escaped && ch == 'c' && i + 1 < token.size()) {
                // Boost consumes one argument modulo 32, even inside a class.
                // Keep LF and CR as \cJ and \cM instead of escaping the argument.
                const char argument = token[++i];
                result += 'c';
                result += argument == '\n' ? 'J' : argument == '\r' ? 'M' : argument;
                escaped = false;
                continue;
            }
            if (ch != '\r' && ch != '\n') {
                result += ch;
            } else if (comment || ignored) {
                result += comment ? '\f' : ' ';
            } else {
                // In a \Q span the two characters \n would be literal.
                if (quoted) result += R"(\E)";
                if (!escaped || quoted) result += '\\';
                result += ch == '\r' ? 'r' : 'n';
                if (quoted) result += R"(\Q)";
            }
            escaped = ch == '\\' && !escaped;
        }
    };
    if (VisitBoostPattern(text.utf8_string(), append)) return wxString::FromUTF8(result);
    return EscapeFindText(text, {.preserveEscapes = true, .regexPattern = true}).text;
}

struct LineAnchorPatterns {
    std::string joined;
    std::string suppressed;
    bool hasCaret = false;
    bool needsEditedPrefix = false;
};

// A replacement may join the next original line to the current one.
// Boost's \G includes or excludes the target start without changing
// later line anchors or capture numbers.
LineAnchorPatterns PrepareLineAnchors(std::string_view query) {
    LineAnchorPatterns patterns;
    size_t copied = 0;
    const auto complete = VisitBoostPattern(query, [&](size_t i, std::string_view token, BoostPatternModes modes) {
        // Assertions about the prefix must see the text after the edit.
        // A negated class, a quoted literal or an escaped caret can contain
        // the same bytes without depending on earlier text.
        if (token == "^") patterns.hasCaret = true;
        if (token == "(?<=" || token == "(?<!" || token == R"(\b)" || token == R"(\B)" || token == R"(\<)" ||
            token == R"(\>)" || token == R"(\A)" || token == "\\`" || token == "[[:<:]]" || token == "[[:>:]]")
            patterns.needsEditedPrefix = true;
        // Even a non-leading anchor can match the target start when the
        // preceding expression matches zero characters (e.g. a?^).
        if (modes.multiline && token == "^") {
            const auto prefix = query.substr(copied, i - copied);
            patterns.joined.append(prefix).append(R"((?:^|\G))");
            // match_not_bol cannot override a separator seen through
            // match_prev_avail in the middle of an editor line.
            patterns.suppressed.append(prefix).append(R"((?!\G)^)");
            copied = i + 1;
        }
    });
    if (!complete && query.contains('^')) patterns.hasCaret = true;
    patterns.needsEditedPrefix |= !complete;
    if (copied) {
        patterns.joined.append(query.substr(copied));
        patterns.suppressed.append(query.substr(copied));
    }
    return patterns;
}

bool AdvanceReplacement(EditorControl& editor, ReplacementCursor& cursor, MatchRange match, bool advanceByLine,
                        bool boostAnchors) {
    using enum Scintilla::Message;
    if (cursor.position == cursor.limit) return false;
    if (advanceByLine) {
        const auto line = editor.Send(LineFromPosition, cursor.position);
        if (editor.Send(PositionFromLine, line) == cursor.position) {
            auto next = editor.Send(PositionFromLine, line + 1);
            if (boostAnchors && next > cursor.position) {
                const auto length = next - cursor.position;
                const auto* bytes =
                    reinterpret_cast<const char*>(editor.Send(GetRangePointer, cursor.position, length));
                next = cursor.position + FirstRegexLineEnd({bytes, static_cast<size_t>(length)});
            }
            cursor.position = next;
            // Reaching EOF by stepping over a separator still leaves one
            // empty line to visit. A match at EOF itself stops above.
            return cursor.position != cursor.limit ||
                   (match.start == match.end && LineStartAt(editor, next, boostAnchors) != LineStart::None);
        }
        // An inserted Boost separator can create a new ^ at this exact
        // target without creating a Scintilla line. Always make progress.
        if (!boostAnchors) return true;
    }
    if (match.start == match.end) {
        cursor.position = editor.Send(PositionAfter, cursor.position);
    }
    return true;
}

void RepairReplacementSelection(EditorControl& editor, intptr_t replacementEnd, bool reversed) {
    using enum Scintilla::Message;
    if (editor.Send(GetSelectionEnd) >= replacementEnd) return;
    const auto start = editor.Send(GetSelectionStart);
    SetSelectionAfterEdit(editor, reversed ? replacementEnd : start, reversed ? start : replacementEnd);
}

class DeferredUndoAction {
public:
    explicit DeferredUndoAction(EditorControl& editor) : editor_(editor), revision_(editor.DocumentRevision()) {}
    DeferredUndoAction(const DeferredUndoAction&) = delete;
    DeferredUndoAction& operator=(const DeferredUndoAction&) = delete;
    ~DeferredUndoAction() {
        if (started_) {
            editor_.RepairReplacementSelections(revision_);
            editor_.Send(Scintilla::Message::EndUndoAction);
        }
    }
    void Begin() {
        if (!started_) {
            editor_.Send(Scintilla::Message::BeginUndoAction);
            started_ = true;
        }
    }
    bool Started() const noexcept { return started_; }

private:
    EditorControl& editor_;
    const uint64_t revision_;
    bool started_ = false;
};

FindStatus UnmatchedSearchStatus(EditorControl& editor) {
    const auto status = static_cast<Scintilla::Status>(editor.Send(Scintilla::Message::GetStatus));
    if (status == Scintilla::Status::RegEx) return FindStatus::InvalidPattern;
    return status == Scintilla::Status::Ok ? FindStatus::NotFound : FindStatus::Failed;
}

bool SearchTarget(EditorControl& editor, std::string_view pattern, intptr_t from, intptr_t to,
                  Scintilla::FindOption options) {
    using enum Scintilla::Message;
    const bool forward = from <= to;
    const auto flags = static_cast<unsigned>(std::to_underlying(options));
    const SearchBoundaries boundaries(editor, flags, pattern);
    const auto candidates = boundaries.CandidateFlags(flags);
    for (;;) {
        intptr_t start;
        if (const auto match = boundaries.FindNative(from, to)) {
            start = match->cpMin;
            if (start >= 0) editor.Send(SetTargetRange, start, match->cpMax);
        } else {
            editor.Send(SetTargetStart, from);
            editor.Send(SetTargetEnd, to);
            if (candidates != flags) editor.Send(SetSearchFlags, candidates);
            start = editor.Send(SearchInTarget, pattern.size(), reinterpret_cast<intptr_t>(pattern.data()));
            if (candidates != flags) editor.Send(SetSearchFlags, flags);
        }
        if (start < 0) return false;
        const auto end = editor.Send(GetTargetEnd);
        if (boundaries.Accepts(start, end)) return true;
        // A trail byte can look like literal text. Skip the partial match
        // without consuming a possible overlapping match on either side.
        const auto next = forward ? editor.Send(PositionAfter, start) : editor.Send(PositionBefore, end);
        if (forward ? next <= from || next > to : next >= from || next <= to) return false;
        from = next;
    }
}

struct TargetReplacement {
    intptr_t length;
    bool changed;
    intptr_t additionalBytes = 0;
    size_t matches = 1;
};

struct AdjacentSearch {
    struct Match {
        intptr_t length;
        NativeTextCopy output;
    };
    std::string_view pattern;
    Scintilla::FindOption flags;
    intptr_t limit = 0;
    std::optional<Match> pending = std::nullopt;
};

struct AdjacentBatch {
    NativeTextCopy output;
    std::vector<EditorControl::TargetEdit> edits;

    void Append(intptr_t length, const NativeTextCopy& text) {
        edits.push_back({length, static_cast<intptr_t>(text.bytes.size())});
        NativeByteRuns::CopyRanges(output.raw, text.raw, 0, text.bytes.size(), output.bytes.size());
        output.bytes += text.bytes;
    }
};

// A batch must keep corresponding rows and complete line endings so the
// editor can convert them without temporarily joining two bookmarked rows.
bool CanBatchRows(EditorControl& editor, intptr_t start, intptr_t end, std::string_view text) {
    using enum Scintilla::Message;
    if (start >= end || !text.ends_with('\r') || editor.Send(GetCharAt, end - 1) != '\n') return false;
    if (start && editor.Send(GetCharAt, start - 1) == '\r' && editor.Send(GetCharAt, start) == '\n') return false;
    auto rows = editor.Send(LineFromPosition, end) - editor.Send(LineFromPosition, start);
    char previous = 0;
    for (const char ch : text) {
        if (ch == '\r' || (ch == '\n' && previous != '\r')) --rows;
        previous = ch;
    }
    return rows == 0;
}

// Writing CR before another LF would join the rows and cause the regex
// engine to skip the next search position inside the resulting CRLF.
// Validate each following LF while it is still a separate line ending.
// Use the original query here: ^ must see the original line boundary,
// and other alternatives may match even in the middle of a line.
std::expected<intptr_t, ReplaceAllStatus> PrepareAdjacentMatches(EditorControl& editor, AdjacentSearch& search,
                                                                 const NativeTextCopy& replacement,
                                                                 const NativeTextCopy& output, AdjacentBatch& batch) {
    using enum Scintilla::Message;
    const auto start = editor.Send(GetTargetStart);
    const auto firstEnd = editor.Send(GetTargetEnd);
    if (output.bytes.empty() && (!start || editor.Send(GetCharAt, start - 1) != '\r')) return 0;
    if (editor.Send(GetCharAt, firstEnd) != '\n') return 0;
    const bool convert = CanBatchRows(editor, start, firstEnd, output.bytes);
    auto end = firstEnd;
    const bool regex = Scintilla::FlagSet(search.flags, Scintilla::FindOption::RegExp);
    const bool literalLF = search.pattern == "\n" || (regex && search.pattern == R"(\n)");
    const auto append = [&](intptr_t nextEnd, const NativeTextCopy& text) {
        if (end == firstEnd) batch.Append(firstEnd - start, output);
        batch.Append(nextEnd - end, text);
        end = nextEnd;
    };
    while (end <= search.limit && editor.Send(GetCharAt, end) == '\n') {
        if (literalLF && convert) {
            if (end == search.limit || IsProtectedEdit(editor, end, end + 1)) break;
            append(end + 1, output);
        } else {
            // Keep the full suffix for lookahead, even for Replace in Selection.
            if (!SearchTarget(editor, search.pattern, end, editor.Send(GetLength), search.flags)) {
                const auto status = UnmatchedSearchStatus(editor);
                if (status == FindStatus::InvalidPattern) return std::unexpected(ReplaceAllStatus::InvalidPattern);
                if (status == FindStatus::Failed) return std::unexpected(ReplaceAllStatus::EditFailed);
                break;
            }
            const auto nextEnd = editor.Send(GetTargetEnd);
            // A zero-width match can insert at the selection end or before
            // a protected LF. The regular cursor step advances it once.
            if (editor.Send(GetTargetStart) != end || nextEnd < end || nextEnd > search.limit ||
                IsProtectedEdit(editor, end, nextEnd))
                break;
            auto next = regex ? editor.ExpandRegexReplacement(replacement) : std::optional{replacement};
            if (!next) return std::unexpected(ReplaceAllStatus::ExpansionFailed);
            // Keep other matches and their captures for the next iteration.
            if (!convert || next->bytes.starts_with('\n') || !CanBatchRows(editor, end, nextEnd, next->bytes)) {
                search.pending.emplace(nextEnd - end, std::move(*next));
                break;
            }
            append(nextEnd, *next);
        }
    }
    editor.Send(SetTargetRange, start, end);
    return end - firstEnd;
}

std::expected<TargetReplacement, ReplaceAllStatus> ReplaceTargetIfChanged(EditorControl& editor, intptr_t matchLength,
                                                                          const NativeTextCopy& replacement, bool regex,
                                                                          DeferredUndoAction* undo = nullptr,
                                                                          AdjacentSearch* adjacent = nullptr) try {
    using enum Scintilla::Message;
    std::optional<NativeTextCopy> expanded;
    if (adjacent && adjacent->pending) {
        expanded = std::move(adjacent->pending->output);
        adjacent->pending.reset();
    } else if (regex) {
        expanded = editor.ExpandRegexReplacement(replacement);
        if (!expanded) return std::unexpected(ReplaceAllStatus::ExpansionFailed);
    }
    const auto& output = expanded ? *expanded : replacement;
    const auto& bytes = output.bytes;
    if (bytes.size() == static_cast<size_t>(matchLength)) {
        std::string matched(bytes.size() + 1, '\0');
        editor.Send(GetTargetText, 0, reinterpret_cast<intptr_t>(matched.data()));
        matched.resize(bytes.size());
        if (matched == bytes) {
            // Literal replacement text carries no native ranges, even when
            // its UTF-8 bytes happen to match a marked sequence exactly.
            const auto raw = editor.RawNativeBytes();
            NativeByteRanges original;
            if (!raw->empty())
                NativeByteRuns::CopyRanges(original, *raw, editor.Send(GetTargetStart), editor.Send(GetTargetEnd), 0);
            if (original == output.raw) return TargetReplacement{matchLength, false};
        }
    }
    intptr_t additionalBytes = 0;
    AdjacentBatch batch;
    if (adjacent && matchLength && (bytes.empty() || bytes.back() == '\r')) {
        const auto following = PrepareAdjacentMatches(editor, *adjacent, replacement, output, batch);
        if (!following) return std::unexpected(following.error());
        additionalBytes = *following;
    }
    intptr_t inserted;
    if (undo) undo->Begin();
    if (additionalBytes) {
        inserted = editor.ReplaceTargetPreservingLines(batch.output.bytes, std::move(batch.output.raw), batch.edits);
    } else {
        inserted = editor.ReplaceTargetPreservingLines(bytes, expanded ? std::move(expanded->raw) : replacement.raw);
    }
    // Zero is also a successful deletion. Read the status before the next
    // search clears it and advances using a length that was never applied.
    if (editor.Send(GetStatus) != std::to_underlying(Scintilla::Status::Ok))
        return std::unexpected(ReplaceAllStatus::EditFailed);
    return TargetReplacement{inserted, true, additionalBytes, additionalBytes ? batch.edits.size() : 1};
} catch (const std::bad_alloc&) {
    editor.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::BadAlloc));
    return std::unexpected(ReplaceAllStatus::EditFailed);
}

// Prepare before searching or editing. An empty replacement is a valid
// deletion and must remain distinct from a failed conversion.
template <typename Prepare>
auto PrepareSearchText(EditorControl& editor, Prepare prepare) -> std::optional<decltype(prepare())> {
    try {
        return prepare();
    } catch (const std::bad_alloc&) {
        editor.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::BadAlloc));
    } catch (const std::length_error&) {
        editor.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::Failure));
    }
    return std::nullopt;
}
} // namespace

std::optional<std::string> SearchSession::QueryBytes() const {
    return PrepareSearchText(editor_, [this] {
        auto bytes = TransformBackslashes(request_.query, request_.options.transformBackslashes);
        if (request_.options.wildcardSearch) return EscapeWildcards(bytes);
        return bytes;
    });
}

std::optional<NativeTextCopy> SearchSession::ReplacementBytes() const {
    return PrepareSearchText(editor_, [this] {
        NativeTextCopy result;
        result.bytes = TransformBackslashes(request_.replacement, request_.options.transformBackslashes, &result.raw);
        editor_.PrepareHexReplacement(result);
        return result;
    });
}

bool SearchSession::UsesRegex() const {
    return request_.options.regularExpression || request_.options.wildcardSearch;
}

SearchSession::SearchSession(EditorControl& editor, std::function<void()> onSeedChanged)
    : editor_(editor), onSeedChanged_(std::move(onSeedChanged)) {
}

void SearchSession::Configure(SearchRequest request) {
    request_ = std::move(request);
}

void SearchSession::SeedFindText(wxString query, SearchOptions options) {
    // Selection shortcuts and forwarded searches commit outside the dialog.
    const bool changed = request_.query != query || request_.options != options;
    request_.query = std::move(query);
    request_.options = options;
    hasFindText_ = !request_.query.empty();
    replacementPrepared_ = true;
    if (changed) {
        if (MatchCount()) editor_.Occurrences().Clear();
        if (onSeedChanged_) onSeedChanged_();
    }
}

std::optional<wxString> SearchSession::SelectionAsFindText(size_t maxBytes, bool selectWord) {
    if (selectWord && !editor_.SelectionByteCount()) editor_.SelectWord();
    const auto bytes = editor_.SelectionUtf8(maxBytes);
    if (bytes.empty()) return std::nullopt;
    // EditSaveSelectionAsFindText checks the original byte count, then converts
    // with replacement for malformed UTF-8, including joined selections.
    return PrepareSearchText(editor_, [&] { return wxString::FromUTF8(WindowsUtf8::ReplaceInvalid(bytes)); });
}

bool SearchSession::SaveSelectionAsFindText(bool selectWord) {
    auto text = SelectionAsFindText(SearchLimits::SelectionBytes - 1, selectWord);
    if (!text) return false;
    auto options = request_.options;
    options.regularExpression = false;
    options.boostRegex = true;
    options.dotAll = false;
    options.transformBackslashes = false;
    SeedFindText(std::move(*text), options);
    return true;
}

std::optional<FindResult> SearchSession::FindSelection(SearchDirection direction) {
    if (!SaveSelectionAsFindText(true)) return std::nullopt;
    return Find(direction);
}

void SearchSession::RestoreHistory(std::vector<wxString> find, std::vector<wxString> replace, bool lastReplaceEmpty) {
    recentFind_ = std::move(find);
    recentReplace_ = std::move(replace);
    historyEdits_ = {};
    lastReplaceEmpty_ = lastReplaceEmpty;
}

void SearchSession::Remember(bool replacement, bool seeded) {
    if (request_.query.empty()) return;
    // History is optional. A failed allocation must not leave the submitted
    // replacement using the previous request's initialization or empty flag.
    hasFindText_ = true;
    replacementPrepared_ = replacementPrepared_ || seeded || request_.options != SearchOptions{};
    if (replacement) {
        lastReplaceEmpty_ = request_.replacement.empty();
        historyEdits_.emptyReplacement = lastReplaceEmpty_;
        replacementInitialized_ = true;
        replacementPrepared_ = replacementPrepared_ || !lastReplaceEmpty_;
    }

    // Original SaveFindReplaceText/MRUList::Add: submitted nonempty values,
    // fewer than 2048 UTF-16 code units, exact comparison, 32 entries.
    const auto add = [this](std::vector<wxString>& history, size_t& promoted, const wxString& text,
                            FindEscapeOptions options) {
        size_t length = 0;
        for (const auto ch : text)
            length += ch.GetValue() > 0xffff ? 2 : 1;
        if (text.empty() || length >= SearchLimits::HistoryTextUtf16Units) return;
        // Literal searches never decode escapes. Keep real line endings
        // distinct from typed \r and \n until the INI writer encodes them.
        const bool boostSyntax = options.regexPattern && request_.options.boostRegex &&
                                 (text.Contains("\\Q") || text.Contains("(?") || text.Contains("\\c"));
        const bool verbatim = !options.preserveEscapes || (boostSyntax && text.find_first_of("\r\n") == wxString::npos);
        wxString entry;
        if (verbatim && text.find(wxUniChar(0)) == wxString::npos)
            entry = text;
        else if (boostSyntax && text.find(wxUniChar(0)) == wxString::npos)
            entry = SingleLineBoostPattern(text);
        else
            entry = EscapeFindText(text, options).text;
        const auto end = history.begin() + promoted;
        const bool repeated = std::find(history.begin(), end, entry) != end;
        std::erase(history, entry);
        history.insert(history.begin(), std::move(entry));
        if (history.size() > SearchLimits::HistoryEntries) history.resize(SearchLimits::HistoryEntries);
        if (!repeated) promoted = std::min(promoted + 1, history.size());
    };
    try {
        const bool escaped = request_.options.transformBackslashes || request_.options.regularExpression;
        add(recentFind_, historyEdits_.find, request_.query,
            {.preserveEscapes = escaped, .regexPattern = request_.options.regularExpression});
        // Wildcards use literal query backslashes but the regex replacement formatter.
        if (replacement)
            add(recentReplace_, historyEdits_.replace, request_.replacement,
                {.preserveEscapes = escaped || request_.options.wildcardSearch,
                 .replacementFormat = UsesRegex() && !request_.options.transformBackslashes});
    } catch (const std::bad_alloc&) {
        editor_.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::BadAlloc));
    } catch (const std::length_error&) {
        editor_.Send(Scintilla::Message::SetStatus, std::to_underlying(Scintilla::Status::Failure));
    }
}

void SearchSession::ClearHistory(bool replacement) {
    (replacement ? recentReplace_ : recentFind_).clear();
    (replacement ? historyEdits_.replace : historyEdits_.find) = 0;
    if (replacement) historyEdits_.emptyReplacement = false;
}

std::optional<size_t> SearchSession::MatchCount() {
    return editor_.Occurrences().FindAllCount();
}

FindAllResult SearchSession::FindAll(bool selectAll) {
    using enum FindStatus;
    using Scintilla::Message;
    auto query = QueryBytes();
    if (!query) {
        // A previous count would overwrite the failure on the next UI update.
        if (MatchCount()) editor_.Occurrences().Clear();
        return {Failed};
    }
    if (query->empty()) return {EmptyQuery};
    editor_.Send(Message::SetStatus, static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok)));
    const bool multiline =
        (request_.options.regularExpression && request_.options.boostRegex && request_.options.dotAll) ||
        ((!request_.options.regularExpression || request_.options.transformBackslashes) &&
         query->find_first_of("\r\n") != std::string::npos);
    editor_.Occurrences().FindAll(std::move(*query), SearchFlags(), multiline, request_.bookmarkMatchedLines,
                                  selectAll);
    if (const auto count = editor_.Occurrences().FindAllCount()) return {Found, *count};
    return {UnmatchedSearchStatus(editor_)};
}

void SearchSession::SetWrapConfirmation(std::function<bool(SearchDirection)> confirm) {
    confirmWrap_ = std::move(confirm);
}

FindResult SearchSession::Find(SearchDirection direction, bool extendSelection) {
    using enum Scintilla::Message;
    const bool forward = direction == SearchDirection::Forward;
    const auto start = editor_.Send(forward ? GetSelectionEnd : GetSelectionStart);
    const auto match = FindTarget(start, direction, !extendSelection);
    if (match.status != FindStatus::Found) return match;
    if (extendSelection) {
        const auto anchor = editor_.Send(forward ? GetSelectionStart : GetSelectionEnd);
        SelectMatch(match);
        editor_.Send(EnsureVisible, editor_.Send(LineFromPosition, anchor));
        editor_.Send(SetSel, anchor, forward ? match.end : match.start);
        editor_.Send(ScrollCaret);
    } else {
        SelectMatch(match);
    }
    return match;
}

FindResult SearchSession::FindTarget(intptr_t start, SearchDirection direction, bool allowWrap) {
    const bool forward = direction == SearchDirection::Forward;
    const auto query = QueryBytes();
    if (!query) return {FindStatus::Failed};
    if (query->empty()) return {FindStatus::EmptyQuery};
    using Scintilla::Message;
    const auto flags = SearchFlags();
    const auto length = editor_.Send(Message::GetLength);
    const auto search = [this, &query = *query, flags](intptr_t from, intptr_t to) {
        using enum Scintilla::Message;
        editor_.Send(SetSearchFlags, static_cast<uintptr_t>(std::to_underlying(flags)));
        editor_.Send(SetStatus, static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok)));
        if (SearchTarget(editor_, query, from, to, flags)) return FindStatus::Found;
        return UnmatchedSearchStatus(editor_);
    };
    bool wrapped = false;
    // EditFindNext/EditFindPrev use the selection endpoint directly, even
    // after an empty match. Let the pinned matcher choose the backward path.
    auto status = search(start, forward ? length : 0);
    if (status == FindStatus::NotFound && allowWrap && request_.wrapAround && (forward ? start > 0 : start < length)) {
        if (confirmWrap_ && !confirmWrap_(direction)) return {FindStatus::Cancelled};
        wrapped = true;
        const auto wrapLength = editor_.Send(Message::GetLength);
        status = search(forward ? 0 : wrapLength, forward ? wrapLength : 0);
    }
    if (status != FindStatus::Found) return {status};
    return {FindStatus::Found, wrapped, editor_.Send(Message::GetTargetStart), editor_.Send(Message::GetTargetEnd)};
}

void SearchSession::SelectMatch(const FindResult& match) {
    using enum Scintilla::Message;
    const auto firstLine = editor_.Send(LineFromPosition, match.start);
    // The target is end-exclusive. A zero-width match still needs its own line;
    // a match ending at the next line start need not open that line's folds.
    const auto lastPosition = match.end > match.start ? editor_.Send(PositionBefore, match.end) : match.start;
    const auto lastLine = editor_.Send(LineFromPosition, lastPosition);
    for (auto line = firstLine; line <= lastLine; ++line)
        editor_.Send(EnsureVisible, line);
    editor_.Send(SetSel, match.start, match.end);
    editor_.Send(ScrollCaret);
}

Scintilla::FindOption SearchSession::SearchFlags() const {
    using enum Scintilla::FindOption;
    auto flags = None;
    if (request_.options.matchCase) flags = flags | MatchCase;
    if (request_.options.wholeWord) flags = flags | WholeWord;
    if (request_.options.wordStart) flags = flags | WordStart;
    if (request_.options.regularExpression) {
        flags = flags | RegExp |
                (request_.options.boostRegex    ? Cxx11RegEx
                 : request_.options.legacyRegex ? None
                                                : Posix);
        if (request_.options.boostRegex && request_.options.dotAll) flags = flags | RegexDotAll;
    } else if (request_.options.wildcardSearch)
        flags = flags | RegExp;
    return flags;
}

ReplaceOneResult SearchSession::ReplaceOne() {
    return ReplaceOne(true);
}

ReplaceOneResult SearchSession::ReplaceNext() {
    return ReplaceOne(replacementPrepared_);
}

ReplaceOneResult SearchSession::ReplaceOne(bool applyReplacement) {
    using enum Scintilla::Message;
    if (editor_.Send(GetReadOnly)) return {};
    const auto start = editor_.Send(GetSelectionStart);
    const auto end = editor_.Send(GetSelectionEnd);
    // Pinned EditReplace revalidates captures from selection start to EOF.
    const auto match = FindTarget(start, SearchDirection::Forward, true);
    if (match.status == FindStatus::Failed) return {false, std::nullopt, true};
    if (match.status != FindStatus::Found) return {false, match};
    if (match.wrapped || match.start != start || match.end != end) {
        SelectMatch(match);
        return {false, match};
    }
    bool changesBytes = false;
    auto after = end;
    const bool skip = applyReplacement && IsProtectedEdit(editor_, start, end);
    if (applyReplacement && !skip) {
        const auto revision = editor_.DocumentRevision();
        const auto replacement = ReplacementBytes();
        if (!replacement) return {false, std::nullopt, true};
        // An ungrouped replacement records Redo at the old match start.
        // That position can end up inside a new CRLF, native pair or
        // UTF-8 character completed by joining previously isolated bytes.
        DeferredUndoAction undo(editor_);
        const auto previous = start ? static_cast<unsigned char>(editor_.Send(GetCharAt, start - 1)) : 0;
        const bool mayJoin = previous == '\r' ||
                             (previous >= 0x80 && editor_.Send(PositionBefore, start) == start - 1) ||
                             (start > 0 && editor_.UsesNativeCharacterBoundaries() &&
                              NativeByteRuns::Intersects(*editor_.RawNativeBytes(), start - 1, start));
        const auto result =
            ReplaceTargetIfChanged(editor_, end - start, *replacement, UsesRegex(), mayJoin ? &undo : nullptr);
        if (!result)
            return {editor_.DocumentRevision() != revision, std::nullopt,
                    result.error() == ReplaceAllStatus::EditFailed};
        changesBytes = result->changed;
        if (changesBytes) after = editor_.Send(GetTargetEnd);
        SetSelectionAfterEdit(editor_, after, after);
    } else {
        if (skip) after = editor_.Send(PositionAfter, start);
        editor_.Send(SetSel, after, after);
    }
    // EditReplace resumes at the target end. The visible caret may have
    // moved past a newly joined CRLF, but a literal LF is still searchable.
    const auto next = FindTarget(after, SearchDirection::Forward, true);
    if (next.status == FindStatus::Found) SelectMatch(next);
    return {changesBytes, next};
}

ReplaceAllResult SearchSession::ReplaceAll() {
    return ReplaceRange(false, SelectionRepair::PreserveDirection);
}

ReplaceAllResult SearchSession::ReplaceInSelection(SelectionRepair repair) {
    if (IsRectangularSelection(editor_)) return {ReplaceAllStatus::RectangularSelection};
    return ReplaceRange(true, repair);
}

ReplaceAllResult SearchSession::ReplaceRange(bool inSelection, SelectionRepair repair) {
    using enum Scintilla::Message;
    if (editor_.Send(GetReadOnly)) return {ReplaceAllStatus::ReadOnly};
    const auto query = QueryBytes();
    if (!query) return {ReplaceAllStatus::EditFailed};
    if (query->empty()) return {ReplaceAllStatus::Completed};
    const auto replacement = ReplacementBytes();
    if (!replacement) return {ReplaceAllStatus::EditFailed};
    const auto revision = editor_.DocumentRevision();
    size_t count = 0;
    // A full-range replacement can collapse both endpoints before repair.
    const bool reversed = inSelection && editor_.Send(GetAnchor) > editor_.Send(GetCurrentPos);
    // A lone caret can accept a zero-width match. When only secondary ranges
    // contain text, the main caret is outside the requested selection.
    const bool secondaryOnly = inSelection && !HasMainSelectionText(editor_) && !editor_.Send(GetSelectionEmpty);
    const bool regex = UsesRegex();
    const bool regexStartOfLine = regex && query->starts_with('^');
    const bool mayHaveAlternatives = regexStartOfLine && query->contains('|');
    const auto flags = SearchFlags();
    std::optional<LineAnchorPatterns> anchors;
    if (Scintilla::FlagSet(flags, Scintilla::FindOption::Cxx11RegEx)) {
        anchors = PrepareSearchText(editor_, [&] { return PrepareLineAnchors(*query); });
        if (!anchors) return {ReplaceAllStatus::EditFailed};
    }
    const bool boostAnchors = anchors && anchors->hasCaret;
    const bool checkAdjacent =
        !request_.options.wordStart && !request_.options.wholeWord &&
        (anchors ? !anchors->needsEditedPrefix : query->starts_with('\n') || (regex && *query == R"(\n)"));
    AdjacentSearch adjacent{*query, flags};
    ReplacementCursor cursor{.position = inSelection ? editor_.Send(GetSelectionStart) : 0,
                             .limit = editor_.Send(GetLength)};
    intptr_t replacementEnd = cursor.position;
    bool changed = false;
    editor_.Send(SetSearchFlags, static_cast<uintptr_t>(std::to_underlying(flags)));
    bool suppressLineStart = false;
    std::string_view pattern = *query;
    {
        DeferredUndoAction undo(editor_);
        // An initial empty document is eligible; original EditReplaceAll stops
        // once a replacement reaches the updated document end.
        while (cursor.position < cursor.limit || (regex && cursor.position == cursor.limit)) {
            editor_.Send(SetStatus, static_cast<uintptr_t>(std::to_underlying(Scintilla::Status::Ok)));
            if (suppressLineStart)
                editor_.Send(SetSearchFlags, std::to_underlying(flags | Scintilla::FindOption::RegexNotBol));
            if (adjacent.pending)
                editor_.Send(SetTargetRange, cursor.position, cursor.position + adjacent.pending->length);
            const bool found = adjacent.pending || SearchTarget(editor_, pattern, cursor.position, cursor.limit, flags);
            if (suppressLineStart) editor_.Send(SetSearchFlags, std::to_underlying(flags));
            if (!found) {
                const auto status = UnmatchedSearchStatus(editor_);
                if (status == FindStatus::InvalidPattern)
                    return {ReplaceAllStatus::InvalidPattern, count, undo.Started()};
                if (status == FindStatus::Failed) return {ReplaceAllStatus::EditFailed, count, undo.Started()};
                break;
            }
            const MatchRange match{.start = editor_.Send(GetTargetStart), .end = editor_.Send(GetTargetEnd)};
            // Keep document-end matching context and the live selection limit.
            const auto limit = inSelection ? editor_.Send(GetSelectionEnd) : cursor.limit;
            if (secondaryOnly || match.end > limit) break;
            // ReplaceTarget bypasses style protection. A skipped match may
            // overlap an editable one, even when the first ends at EOF.
            if (IsProtectedEdit(editor_, match.start, match.end)) {
                adjacent.pending.reset();
                cursor.position = editor_.Send(PositionAfter, match.start);
                pattern = *query;
                suppressLineStart = false;
                continue;
            }
            const auto matchLength = match.end - match.start;
            // Record the original boundary before the edit moves it. A match
            // consuming the line ending already advances to the next line.
            const bool consumedLineEnd = (regexStartOfLine || boostAnchors) && matchLength &&
                                         LineStartAt(editor_, match.end, boostAnchors) != LineStart::None;
            adjacent.limit = limit;
            const auto result = ReplaceTargetIfChanged(editor_, matchLength, *replacement, regex, &undo,
                                                       checkAdjacent ? &adjacent : nullptr);
            if (!result) return {result.error(), count, editor_.DocumentRevision() != revision};
            cursor.limit += result->length - (matchLength + result->additionalBytes);
            cursor.position = match.start + result->length;
            count += result->matches;
            replacementEnd = cursor.position;
            // Deleting a prefix exposes a new line start. Suppress only that
            // anchor so other branches such as the y in ^x|y can still match.
            pattern = *query;
            suppressLineStart = false;
            if (boostAnchors && matchLength) {
                const auto start = LineStartAt(editor_, cursor.position, true);
                suppressLineStart = !consumedLineEnd && start == LineStart::Editor;
                if (!anchors->joined.empty() && consumedLineEnd && start == LineStart::None) pattern = anchors->joined;
                if (!anchors->suppressed.empty() && !consumedLineEnd && start == LineStart::BoostOnly)
                    pattern = anchors->suppressed;
            }
            // Keep the original empty-anchor progress and the built-in engine's line skip.
            const bool advanceByLine =
                regexStartOfLine && !consumedLineEnd && (matchLength ? !boostAnchors : !mayHaveAlternatives);
            if (!AdvanceReplacement(editor_, cursor, match, advanceByLine, boostAnchors)) break;
        }
        changed = undo.Started();
        if (inSelection && count && repair == SelectionRepair::PreserveDirection)
            RepairReplacementSelection(editor_, replacementEnd, reversed);
    }
    // Update Timestamps uses the live endpoints after closing the undo group.
    // A fully replaced marker then selects forward, but Redo restores the collapsed caret.
    if (inSelection && count && repair == SelectionRepair::AfterUndoGroup)
        RepairReplacementSelection(editor_, replacementEnd, editor_.Send(GetAnchor) > editor_.Send(GetCurrentPos));
    return {ReplaceAllStatus::Completed, count, changed};
}
