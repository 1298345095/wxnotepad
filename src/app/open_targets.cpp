#include "app/editor_frame.h"
#include "editor/editor_control.h"
#include "editor/ascii_character.h"
#include "SciLexer.h"
#include "ScintillaStructures.h"
#include "app/native_launch.h"
#include "document/document_file.h"
#include "app/desktop_launch.h"
#include "syntax/syntax_detection.h"
#include "text/ascii_case.h"
#include "settings/environment_expansion.h"
#include "settings/settings_store.h"
#include "diagnostics/trace.h"
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/msgdlg.h>
#include <wx/menu.h>
#include <wx/translation.h>
#include <wx/uri.h>
#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#ifdef __WXMSW__
#include <windows.h>
#include "app/explorer_selections.h"
#include <shlwapi.h>
#elif defined(__WXGTK__)
#include <gio/gio.h>
#endif

namespace {
using Scintilla::Message;
bool MarkdownLinkTail(EditorControl& editor, std::string_view tail, intptr_t start) {
    // A title must be separated from the destination by spaces or tabs.
    if (tail.starts_with(')')) return true;
    const auto title = tail.find_first_not_of(" \t");
    if (title == std::string_view::npos || title == 0) return false;
    const auto quote = tail[title];
    if (quote == ')') return true;
    if (quote != '"' && quote != '\'' && quote != '(') return false;
    const auto closing = quote == '(' ? ')' : quote;
    size_t depth = 1;
    for (auto i = title + 1; i < tail.size(); ++i) {
        if (tail[i] == '\\' && !editor.IsNativeTrailByte(start + static_cast<intptr_t>(i))) {
            ++i;
        } else if (quote == '(' && tail[i] == '(') {
            ++depth;
        } else if (tail[i] == closing && --depth == 0) {
            const auto end = tail.find_first_not_of(" \t", i + 1);
            return end != std::string_view::npos && tail[end] == ')';
        }
    }
    return false;
}
std::optional<std::string> MarkdownDestinationAt(EditorControl& editor, std::string_view line, intptr_t opening,
                                                 intptr_t caret, std::optional<intptr_t> selectionEnd) {
    auto first = line.find_first_not_of(" \t");
    if (first == std::string_view::npos) return {};
    const bool bracketed = line[first] == '<';
    if (bracketed) ++first;
    const auto isDelimiter = [bracketed](char ch) {
        return bracketed ? ch == '<' || ch == '>' : ch == '(' || ch == ')';
    };
    bool escapedDelimiter = false;
    size_t depth = 0;
    auto last = first;
    for (; last < line.size(); ++last) {
        const auto ch = line[last];
        if (ch == '\\' && last + 1 < line.size() && !editor.IsNativeTrailByte(opening + static_cast<intptr_t>(last))) {
            const auto next = line[last + 1];
            if (isDelimiter(next)) {
                escapedDelimiter = true;
                ++last;
            } else if (next == '\\') {
                ++last;
            }
            continue;
        }
        if (bracketed) {
            // Spaces and parentheses are literal inside angle brackets.
            if (ch == '>' || ch == '<') break;
            continue;
        }
        if (ch == ' ' || ch == '\t' || (ch == ')' && !depth)) break;
        if (ch == '(') ++depth;
        if (ch == ')') --depth;
    }
    if (depth) return {};
    const auto offset = static_cast<size_t>(caret - opening);
    if (offset < first || offset > last) return {};
    const auto validTail = [&](size_t pos) {
        return MarkdownLinkTail(editor, line.substr(pos), opening + static_cast<intptr_t>(pos));
    };
    if (bracketed) {
        // A Windows directory may end in a backslash. Reconsider escaped
        // closing brackets only within this destination, never past another '<'.
        auto close = line.rfind('>', last);
        while (close != std::string_view::npos && close >= offset && !validTail(close + 1))
            close = line.rfind('>', close - 1);
        if (close == std::string_view::npos || close < offset) return {};
        last = close;
    } else if (!validTail(last)) {
        return {};
    }
    if (selectionEnd && (offset != first || *selectionEnd != opening + static_cast<intptr_t>(last))) return {};
    auto target = editor.RangeUtf8(opening + static_cast<intptr_t>(first), opening + static_cast<intptr_t>(last));
    // Decode only syntax used for balancing. Keep Windows path separators
    // and doubled backslashes intact, including an initial UNC prefix.
    if (escapedDelimiter) {
        size_t out = 0;
        for (size_t i = 0; i < target.size(); ++i) {
            if (target[i] == '\\' && i + 1 < target.size()) {
                const auto next = target[i + 1];
                if (isDelimiter(next))
                    ++i;
                else if (next == '\\')
                    target[out++] = target[i++];
            }
            target[out++] = target[i];
        }
        target.resize(out);
    }
    return target;
}
size_t FirstPossibleBareLink(std::string_view line, size_t caret) {
    // A bare destination enclosing the caret must balance every opening
    // parenthesis before it. Stop at whitespace, allowing one final close
    // after a title. Count ambiguous escapes in favor of a possible match.
    const auto space = line.find_first_of(" \t", caret);
    size_t closes = space != std::string_view::npos;
    for (auto pos = std::min(space, line.size()); pos > 0;) {
        --pos;
        if (line[pos] == ')') {
            ++closes;
        } else if (line[pos] == '(' && (!pos || line[pos - 1] != '\\')) {
            if (closes)
                --closes;
            else if (pos < caret)
                return pos;
        }
    }
    return 0;
}
std::optional<std::string> InlineMarkdownDestination(EditorControl& editor, intptr_t caret, intptr_t start,
                                                     intptr_t end, std::optional<intptr_t> selectionEnd = {}) {
    // A balanced or angle-bracketed destination may itself contain ](.
    // Prefer the first complete destination enclosing the caret.
    constexpr std::string_view delimiter = "](";
    Scintilla::TextToFindFull link{{start, caret}, delimiter.data(), 0, {0, 0}};
    if (start >= caret || editor.Send(Message::FindTextFull, 0, reinterpret_cast<intptr_t>(&link)) < 0) return {};
    const auto first = link.chrgText.cpMin;
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(Message::GetRangePointer, first, end - first));
    if (!bytes) return {};
    const std::string_view line(bytes, static_cast<size_t>(end - first));
    const auto prefix = line.substr(0, static_cast<size_t>(caret - first));
    const auto firstBare = prefix.find(delimiter, delimiter.size()) == std::string_view::npos
                               ? 0
                               : FirstPossibleBareLink(line, prefix.size());
    for (size_t pos = 0; pos != std::string_view::npos; pos = prefix.find(delimiter, pos + delimiter.size())) {
        const auto marker = first + static_cast<intptr_t>(pos);
        if (editor.IsNativeTrailByte(marker)) continue;
        const auto after = pos + delimiter.size();
        if (pos < firstBare) {
            const auto firstByte = line.find_first_not_of(" \t", after);
            if (firstByte == std::string_view::npos || line[firstByte] != '<') continue;
        }
        if (auto target = MarkdownDestinationAt(editor, line.substr(after), first + static_cast<intptr_t>(after), caret,
                                                selectionEnd))
            return target;
    }
    return {};
}
std::string MarkdownTarget(EditorControl& editor, intptr_t caret, intptr_t start, intptr_t end, intptr_t lineEnd) {
    // Incomplete Markdown links still need a label boundary. A literal
    // parenthesis in a folder name must not discard the path before it.
    Scintilla::TextToFindFull find{{start, end}, "](", 2, {0, 0}};
    while (editor.Send(Message::FindTextFull, 0, reinterpret_cast<intptr_t>(&find)) >= 0) {
        find.chrg.cpMin = find.chrgText.cpMax;
        if (editor.IsNativeTrailByte(find.chrgText.cpMin)) continue;
        const auto position = find.chrgText.cpMax - 1;
        const auto match = editor.Send(Message::BraceMatch, position, find.chrgText.cpMax);
        // A closing parenthesis on a later line does not extend the URL.
        const auto linkEnd = match < 0 || match > lineEnd ? end : match;
        if (caret > position && caret <= linkEnd) return editor.RangeUtf8(position + 1, linkEnd);
    }
    return editor.RangeUtf8(start, end);
}
// The comma in a diagnostic location belongs to the filename token even
// when the caret is on the column number. Ordinary commas still split targets.
bool IsLocationComma(EditorControl& editor, intptr_t comma) {
    if (editor.Send(Message::GetCharAt, comma) != ',') return false;
    const auto digit = [&](intptr_t position) {
        const auto ch = editor.Send(Message::GetCharAt, position);
        return ch >= '0' && ch <= '9';
    };
    auto line = comma;
    while (line > 0 && digit(line - 1))
        --line;
    if (!line || line == comma || editor.Send(Message::GetCharAt, line - 1) != '(') return false;
    auto close = comma + 1;
    while (digit(close))
        ++close;
    return close > comma + 1 && editor.Send(Message::GetCharAt, close) == ')';
}
constexpr auto attributeFlags =
    static_cast<uintptr_t>(Scintilla::FindOption::RegExp | Scintilla::FindOption::Cxx11RegEx);
bool HasMarkupAttributes(EditorControl& editor) {
    const auto lexer = editor.Send(Message::GetLexer);
    return lexer == SCLEX_HTML || lexer == SCLEX_PHPSCRIPT;
}
bool IsMarkupAttribute(EditorControl& editor, const Scintilla::CharacterRangeFull& match) {
    const auto styled = editor.Send(Message::GetEndStyled);
    if (match.cpMin >= styled) editor.Send(Message::Colourise, styled, match.cpMax);
    const auto style = editor.Send(Message::GetStyleIndexAt, match.cpMin);
    return style == SCE_H_ATTRIBUTE || style == SCE_H_ATTRIBUTEUNKNOWN;
}
bool NextAttributeCandidate(EditorControl& editor, Scintilla::TextToFindFull& find, bool markup) {
    if (editor.Send(Message::FindTextFull, attributeFlags, reinterpret_cast<intptr_t>(&find)) < 0) return false;
    // In markup, a quote in a comment or string can pair with one beyond a
    // real attribute. Resume after the first ASCII letter so the lexer can
    // validate overlapping candidates. Plain text keeps whole-value matches.
    find.chrg.cpMin = markup ? find.chrgText.cpMin + 1 : find.chrgText.cpMax;
    return true;
}
intptr_t HrefSearchStart(EditorControl& editor, intptr_t lineStart) {
    // The name, equals sign and value may be on different lines. Look
    // back only through the whitespace and optional '=' before this line.
    auto pos = lineStart;
    const auto skipSpace = [&] {
        while (pos &&
               std::string_view(" \t\r\n\f\v").contains(static_cast<char>(editor.Send(Message::GetCharAt, pos - 1))))
            --pos;
    };
    skipSpace();
    if (pos && editor.Send(Message::GetCharAt, pos - 1) == '=') {
        --pos;
        skipSpace();
    }
    // Include the preceding byte for the attribute-name boundary check.
    constexpr intptr_t nameLength = std::string_view("href").size();
    return std::max<intptr_t>(0, pos - nameLength - 1);
}
std::optional<std::string> InlineDestination(EditorControl& editor, intptr_t caret, intptr_t start, intptr_t end,
                                             std::optional<intptr_t> selectionEnd = {}) {
    if (HasMarkupAttributes(editor)) {
        // Local hrefs can contain token delimiters even without quotes.
        // Use the same unquoted boundaries as name and id below.
        constexpr auto pattern = R"((?<!\S)href\s*=\s*(?:'#[^']*'|"#[^"]*"|#[^\s'"<>]+?(?=\s|/?>|$)))";
        Scintilla::TextToFindFull find{{HrefSearchStart(editor, start), end}, pattern, 0, {0, 0}};
        while (NextAttributeCandidate(editor, find, true)) {
            const auto& match = find.chrgText;
            if (match.cpMin >= caret) break;
            if (match.cpMax < caret || !IsMarkupAttribute(editor, match)) continue;
            const auto last = editor.Send(Message::GetCharAt, match.cpMax - 1);
            const auto valueEnd = match.cpMax - (last == '\'' || last == '"');
            if (caret > valueEnd) continue;
            const auto text = editor.RangeUtf8(match.cpMin, valueEnd);
            const auto hash = text.find('#');
            if (hash == std::string::npos) break;
            const auto first = match.cpMin + static_cast<intptr_t>(hash);
            if (caret < first || (selectionEnd && (caret != first || *selectionEnd != valueEnd))) break;
            return text.substr(hash);
        }
    }
    return InlineMarkdownDestination(editor, caret, start, end, selectionEnd);
}
struct TargetText {
    std::string text;
    bool inlineLink = false;
};
std::optional<intptr_t> TargetDelimiter(EditorControl& editor, intptr_t from, intptr_t limit) {
    if (from == limit) return {};
    const auto first = std::min(from, limit);
    const auto length = std::max(from, limit) - first;
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(Message::GetRangePointer, first, length));
    if (!bytes) return {};
    const std::string_view text(bytes, static_cast<size_t>(length));
    constexpr std::string_view delimiters = " \t\r\n\f\v'`\"<>|*,;";
    const bool forward = from < limit;
    // The same byte can be punctuation in UTF-8 or part of a native character.
    for (intptr_t offset = 0; offset < length; ++offset) {
        const auto index = forward ? offset : length - 1 - offset;
        const auto ch = text[static_cast<size_t>(index)];
        const auto pos = first + index;
        if (delimiters.contains(ch) && !editor.IsNativeTrailByte(pos) && !(ch == ',' && IsLocationComma(editor, pos)))
            return pos;
    }
    return {};
}
intptr_t EnclosingLinkStart(EditorControl& editor, intptr_t lineStart, intptr_t linkStart) {
    // The scanner recognizes :// and www., so it can mark just the inner
    // address of a local fragment, protocol-relative URL or mailto URI.
    if (linkStart <= lineStart) return linkStart;
    const auto separator = TargetDelimiter(editor, linkStart, lineStart);
    const auto first = separator ? *separator + 1 : lineStart;
    if (first == linkStart) return linkStart;
    const auto length = linkStart - first;
    const auto* bytes = reinterpret_cast<const char*>(editor.Send(Message::GetRangePointer, first, length));
    if (!bytes) return linkStart;
    const std::string_view prefix(bytes, static_cast<size_t>(length));
    if (prefix.starts_with('#')) return first;
    constexpr std::string_view mail = "mailto:";
    const bool mailto = std::ranges::equal(prefix.substr(0, mail.size()), mail, std::equal_to{}, Ascii::Lower);
    if (mailto) return first;
    if (!prefix.starts_with("//")) return linkStart;
    const auto authorityEnd = prefix.find_first_of("/?#", 2);
    return authorityEnd != std::string_view::npos && authorityEnd > 2 ? first : linkStart;
}
TargetText CaretTarget(EditorControl& editor) {
    const auto caret = editor.Send(Message::GetCurrentPos);
    const auto line = editor.Send(Message::LineFromPosition, caret);
    auto start = editor.Send(Message::PositionFromLine, line);
    const auto lineEnd = editor.Send(Message::GetLineEndPosition, line);
    auto end = lineEnd;
    if (start == end) return {};
    constexpr auto link = std::to_underlying(Scintilla::IndicatorNumbers::Link);
    const auto styled = editor.Send(Message::GetEndStyled);
    const auto lexer = editor.Send(Message::GetLexer);
    // Plain text has no style buffer, but LexNull still populates URL indicators.
    // Respect the core's URL size limit when there are no token styles to resolve.
    if (styled < lineEnd && lexer != SCLEX_CONTAINER &&
        (lexer != SCLEX_NULL ||
         editor.Send(Message::IndicGetStyle, link) == std::to_underlying(Scintilla::IndicatorStyle::TextFore)))
        editor.Send(Message::Colourise, styled, lineEnd);
    // A caret just after a pasted target points at the following separator.
    // Look up the last character of the target without crossing a line boundary.
    const auto chAtCaret = editor.Send(Message::GetCharAt, caret);
    const auto probe = caret > start && (caret == lineEnd || chAtCaret == ' ' || chAtCaret == '\t')
                           ? editor.Send(Message::PositionBefore, caret)
                           : caret;
    const auto style = editor.Send(Message::GetStyleIndexAt, probe);
    const bool hotspot = editor.Send(Message::StyleGetHotSpot, style);
    // Markdown styling also marks inline destinations as hotspots. Resolve
    // their syntax before falling back to the styled span.
    if (!hotspot || lexer == SCLEX_MARKDOWN) {
        if (auto target = InlineDestination(editor, caret, start, end)) return {std::move(*target), true};
    }
    // EditGetStringAroundCaret at 35f165be uses the lexer's URL range
    // before falling back to token delimiters such as commas.
    if (editor.Send(Message::IndicatorValueAt, link, probe)) {
        const auto first = editor.Send(Message::IndicatorStart, link, probe);
        const auto last = editor.Send(Message::IndicatorEnd, link, probe);
        return {editor.RangeUtf8(EnclosingLinkStart(editor, start, first), last)};
    }
    if (hotspot) {
        // Adjacent lines can share the hotspot style, including the newline.
        auto first = std::min(probe, lineEnd);
        end = first;
        while (first > start && editor.Send(Message::GetStyleIndexAt, first - 1) == style)
            --first;
        while (end < lineEnd && editor.Send(Message::GetStyleIndexAt, end) == style)
            ++end;
        return {editor.RangeUtf8(first, end)};
    }
    if (const auto delimiter = TargetDelimiter(editor, caret, end)) {
        const auto next = *delimiter + 1;
        const auto ch = editor.Send(Message::GetCharAt, next);
        end = editor.Send(Message::GetCharAt, *delimiter) == ',' && ch >= '0' && ch <= '9'
                  ? editor.Send(Message::WordEndPosition, next, true)
                  : *delimiter;
    }
    if (const auto delimiter = TargetDelimiter(editor, caret, start)) start = *delimiter + 1;
    return {MarkdownTarget(editor, caret, start, end, lineEnd)};
}
TargetText SelectedTarget(EditorControl& editor) {
    // Adapted from Notepad4 89b8b36 EditGetStringAroundCaret/EditOpenSelection.
    // See licenses/Notepad4.txt.
    if (editor.Send(Message::GetSelectionEmpty)) return CaretTarget(editor);
    // Apply link syntax only when the entire destination is the explicit selection.
    if (editor.Send(Message::GetSelections) == 1 &&
        editor.Send(Message::GetSelectionMode) == std::to_underlying(Scintilla::SelectionMode::Stream)) {
        const auto first = editor.Send(Message::GetSelectionStart);
        const auto last = editor.Send(Message::GetSelectionEnd);
        const auto line = editor.Send(Message::LineFromPosition, first);
        const auto end = editor.Send(Message::GetLineEndPosition, line);
        // An unquoted attribute can end exactly at the line break. The
        // exclusive selection end then equals the line's end position.
        if (last <= end) {
            const auto start = editor.Send(Message::PositionFromLine, line);
            if (auto target = InlineDestination(editor, first, start, end, last)) return {std::move(*target), true};
        }
    }
    auto text = editor.SelectionUtf8();
    if (const auto end = text.find_first_of("\r\n\t"); end != std::string::npos) text.resize(end);
    return {std::move(text)};
}
bool FindAnchorAttribute(EditorControl& editor, const wxString& fragment) {
    const auto value = fragment.utf8_string();
    const bool markup = HasMarkupAttributes(editor);
    for (const char* attribute : {"name", "id"}) {
        // Match the attribute syntax only. Identical byte sequences can spell
        // different values in native spans and in the surrounding UTF-8 text.
        const auto pattern =
            std::string(R"((?<!\S))") + attribute + R"(\s*=\s*(?:'[^'\r\n]+'|"[^"\r\n]+"|[^\s'"<>]+?)(?=\s|/?>|$))";
        Scintilla::TextToFindFull find{{0, editor.Send(Message::GetLength)}, pattern.c_str(), 0, {0, 0}};
        while (NextAttributeCandidate(editor, find, markup)) {
            const auto text = editor.RangeUtf8(find.chrgText.cpMin, find.chrgText.cpMax);
            const auto start = text.find_first_not_of(" \t\r\n\f\v", text.find('=') + 1);
            if (start == std::string::npos) continue;
            auto candidate = std::string_view(text).substr(start);
            if (candidate.front() == '\'' || candidate.front() == '"')
                candidate = candidate.substr(1, candidate.size() - 2);
            if (candidate != value) continue;
            if (markup && !IsMarkupAttribute(editor, find.chrgText)) continue;
            editor.Send(Message::EnsureVisible, editor.Send(Message::LineFromPosition, find.chrgText.cpMin));
            editor.JumpToPosition(find.chrgText.cpMax);
            editor.Send(Message::SetSel, find.chrgText.cpMin, find.chrgText.cpMax);
            return true;
        }
    }
    return false;
}
wxString DecodeLinkText(const wxString& text) {
    // wxURI::Unescape reads the decoded buffer as a C string. A decoded
    // NUL would silently turn a filename or fragment into a shorter one.
    if (!text.Contains('%') || text.Contains("%00")) return {};
    const auto decoded = wxURI::Unescape(text);
    if (decoded == text || decoded.find_first_of("\r\n") != wxString::npos) return {};
    return decoded;
}
bool FindAnchor(EditorControl& editor, const wxString& target) {
    if (target.size() <= 1 || target[0] != '#') return false;
    const auto fragment = target.Mid(1);
    if (FindAnchorAttribute(editor, fragment)) return true;
    const auto decoded = DecodeLinkText(fragment);
    return !decoded.empty() && FindAnchorAttribute(editor, decoded);
}
wxString TrimTarget(const wxString& text, const wxString& delimiters) {
    const auto start = text.find_first_not_of(delimiters);
    if (start == wxString::npos) return {};
    return text.Mid(start, text.find_last_not_of(delimiters) - start + 1);
}
wxString UnquoteTarget(const wxString& text) {
    if (text.size() < 2) return text;
    const auto first = text[0];
    if ((first == '<' && text.Last() == '>') ||
        ((first == '\'' || first == '"' || first == '`') && text.Last() == first))
        return text.Mid(1, text.size() - 2);
    return text;
}
std::optional<wxString> ExistingPath(const wxString& target, const wxString& document) {
    if (target.empty() || target.StartsWith("//")) return {};
    const auto existing = [](const wxString& candidate) -> std::optional<wxString> {
#ifdef __WXMSW__
        // Original EditOpenSelectionCheckFile checks the raw name first.
        // wxFileName::GetFullPath normalizes DOS volumes, so doing that to an
        // unclassified "filename:line:column" or URI can stall on a fake volume.
        if (GetFileAttributesW(candidate.wc_str()) == INVALID_FILE_ATTRIBUTES) return {};
        const auto length = GetFullPathNameW(candidate.wc_str(), 0, nullptr, nullptr);
        if (length != 0) {
            std::wstring absolute(length, L'\0');
            const auto count = GetFullPathNameW(candidate.wc_str(), length, absolute.data(), nullptr);
            if (count != 0 && count < length) {
                absolute.resize(count);
                return wxString(absolute);
            }
        }
        return candidate;
#else
        if (!wxFileExists(candidate) && !wxDirExists(candidate)) return {};
        const auto path = DocumentFiles::AbsoluteDocumentPath(candidate);
        if (path.empty()) return {};
        return path;
#endif
    };
    if (const auto path = existing(target)) return path;
    // Expand only leading native filesystem variables, preserving URL encoding.
#ifdef __WXMSW__
    if (target.StartsWith("%")) {
        if (const auto path = existing(ExpandWindowsEnvironment(target))) return path;
    }
#else
    if (target.StartsWith("$") || target.StartsWith("~")) {
        wxFileName expanded(target);
        expanded.Normalize(wxPATH_NORM_ENV_VARS | wxPATH_NORM_TILDE | wxPATH_NORM_ABSOLUTE);
        if (const auto path = existing(expanded.GetFullPath())) return path;
    }
#endif
    if (!document.empty() && wxFileName(target).IsRelative()) {
        const auto candidate = wxFileName(document).GetPathWithSep() + target;
        if (const auto path = existing(candidate)) return path;
    }
    return {};
}
struct Location {
    wxString file;
    long long line = 1;
    long long column = 1;
    bool present = false;
};
Location FileLocation(wxString target) {
    // Pinned EditOpenSelection: trailing dot / ')' and :line[:column] or
    // (line[,column]). Only an existing resulting filename commits the suffix.
    Location result{target};
    // The original ignores ')' only while scanning a possible location; the
    // target itself keeps it, including balanced parentheses inside a URI.
    if (target.EndsWith(")")) target.RemoveLast();
    auto end = target.length();
    auto position = end;
    const auto digit = [](wxUniChar ch) { return ch >= '0' && ch <= '9'; };
    while (position > 0 && digit(target[position - 1]))
        --position;
    if (position == end || position == 0) return result;
    const auto separator = target[position - 1];
    if (separator != ':' && separator != ',' && separator != '(') return result;
    if (!target.Mid(position).ToLongLong(&result.line)) return result;
    auto suffix = position - 1;
    if (separator != '(') {
        end = suffix;
        position = end;
        while (position > 0 && digit(target[position - 1]))
            --position;
        if (position < end && position > 0 && target[position - 1] == (separator == ':' ? ':' : '(')) {
            result.column = result.line;
            if (!target.Mid(position, end - position).ToLongLong(&result.line)) return result;
            suffix = position - 1;
        }
    }
    result.file = target.Left(suffix);
    result.line = std::max(1LL, result.line);
    result.column = std::max(1LL, result.column);
    result.present = true;
    return result;
}
struct ResolvedPath {
    std::optional<wxString> path;
    Location location;
};
ResolvedPath ResolvePath(const wxString& target, const wxString& document) {
    if (auto path = ExistingPath(target, document)) return {std::move(path), {}};
    auto location = FileLocation(target);
    if (!location.present) return {};
    auto path = ExistingPath(location.file, document);
    if (!path) {
        // Diagnostic output can quote just the filename, leaving :line:column
        // or (line,column) outside. Literal quotes in a filename still win.
        const auto unquoted = UnquoteTarget(location.file);
        if (unquoted != location.file && unquoted != ".") path = ExistingPath(unquoted, document);
    }
    return {std::move(path), std::move(location)};
}
bool IsBareWebAddress(const wxString& target) {
    if (LowerAscii(target.Left(4)) != "www.") return false;
    const auto authority = target.substr(0, target.find_first_of("/?#"));
    if (authority.Contains('@')) return false;
    const auto port = authority.AfterFirst(':');
    return !authority.Contains(':') || (!port.empty() && port.IsNumber());
}
std::optional<wxString> EncodedMarkdownPath(const wxString& target, const wxString& document) {
    // Only decode local paths, leaving URI handlers to interpret their own escapes.
    if (target.StartsWith("//") || IsBareWebAddress(target) || target.find_first_of(":#?") != wxString::npos) return {};
    const auto decoded = DecodeLinkText(target);
    if (decoded.empty() || decoded == "." || decoded.StartsWith("\\\\") || decoded.Contains(':')) return {};
    return ExistingPath(decoded, document);
}
wxString TrimSchemePrefix(wxString target) {
    // A scheme inside the path or query belongs to the outer address.
    if (target.StartsWith("//") || IsBareWebAddress(target)) return target;
    // Original EditOpenSelection ignores punctuation before a scheme/drive name.
    // Preserve absolute native paths that legitimately contain a location colon.
    if (const auto colon = target.find(':');
        colon != wxString::npos && (target.Contains("://") || !wxFileName(target).IsAbsolute())) {
        auto first = colon;
        const auto schemeChar = [](wxUniChar ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '+' ||
                   ch == '-' || ch == '.';
        };
        while (first > 0 && schemeChar(target[first - 1]))
            --first;
        while (first < colon &&
               !((target[first] >= 'a' && target[first] <= 'z') || (target[first] >= 'A' && target[first] <= 'Z')))
            ++first;
        if (first < colon) target = target.Mid(first);
    }
    return target;
}
wxString ExternalTarget(const wxString& target, const std::optional<wxString>& path) {
    wxString external;
    if (path)
        external = *path;
    else if (target.StartsWith("//"))
        external = "http:" + target;
    else if (IsBareWebAddress(target))
        external = "http://" + target;
    else if (target.Contains(':'))
        external = target;
    else if (target.Contains('@'))
        external = "mailto:" + target;
    return external;
}
} // namespace

bool EditorFrame::ShowContainingFolder(const wxString& target) {
    if (target.empty()) return false;
    // Remove trailing separators before asking for the parent of a directory.
    // DirName keeps the separator of a filesystem root.
    const auto path = wxFileName::IsPathSeparator(target.Last()) ? wxFileName::DirName(target).GetPath() : target;
#ifdef __WXMSW__
    const bool rootDirectory = PathIsRootW(path.wc_str()) != FALSE;
#else
    const bool rootDirectory = wxFileName::DirName(path).GetDirCount() == 0;
#endif
    if (wxDirExists(path) && rootDirectory) {
        wxString error;
        return LaunchDesktopTarget(*this, path, path, error);
    }
    const auto directory = wxFileName(path).GetPath();
    if (!wxDirExists(directory)) return false;
#ifdef __WXMSW__
    if (!explorerSelections_) explorerSelections_ = std::make_unique<ExplorerSelections>(*this);
    if (explorerSelections_->Start(path)) return true;
#elif defined(__WXGTK__)
    wxString detail;
    if (RequestFileManager(FileManagerAction::ShowItems, path, detail)) return true;
#endif
    wxString error;
    return LaunchDesktopTarget(*this, directory, directory, error);
}

void EditorFrame::AppendOpenTargetCommands(wxMenu* menu) {
    for (const bool folder : {false, true}) {
        const int id = wxWindow::NewControlId();
        if (!folder) openSelectionId_ = id;
        // TRANSLATORS: Original Action on Selection commands; open the target or its containing directory.
        menu->Append(id, folder ? _("Open Containing &Folder") : _("&Open File, Folder, Link, etc."));
        Bind(
            wxEVT_MENU,
            [this, folder](wxCommandEvent&) {
                if (!OpenSelection(folder))
                    // TRANSLATORS: Selected file/folder/link launch failure and dialog title; no parameters.
                    wxMessageBox(_("Could not open the selected target."), _("Could not open target"),
                                 wxOK | wxICON_ERROR, this);
            },
            id);
        Bind(
            wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& event) { event.Enable(editor_->Send(Message::GetLength) != 0); },
            id);
    }
}
bool EditorFrame::OpenSelection(bool containingFolder) {
    const auto source = SelectedTarget(*editor_);
    // Neither native paths nor the anchor search pattern can carry an embedded NUL.
    if (source.text.contains('\0')) return true;
    const auto selected = wxString::FromUTF8(source.text);
    const auto spaced = TrimTarget(selected, " \t\r\n");
    if (spaced.empty() || spaced == ".") return true;
    // Check literal names and fragments inside a matching pair of delimiters
    // before treating punctuation in the name as surrounding prose.
    wxString target;
    ResolvedPath resolved;
    for (const auto& candidate : {selected, spaced, UnquoteTarget(spaced), TrimTarget(spaced, " \t\r\n'`\"<>|:*,;")}) {
        if (candidate.empty() || candidate == ".") return true;
        if (candidate == target) continue;
        target = candidate;
        resolved = ResolvePath(target, document_.Path());
        if (resolved.path) break;
        if (FindAnchor(*editor_, target)) return true;
        // The inline link parser already removed the delimiters and title.
        // Punctuation still inside the destination belongs to the link.
        if (source.inlineLink) {
            if (auto path = EncodedMarkdownPath(target, document_.Path())) {
                resolved = {std::move(path), {}};
            } else if (resolved.location.present) {
                // Decode only the filename. Escaped punctuation cannot introduce a location.
                resolved.path = EncodedMarkdownPath(resolved.location.file, document_.Path());
            }
            break;
        }
    }
    if (!resolved.path && !source.inlineLink && target.EndsWith(".")) {
        target.RemoveLast();
        resolved = ResolvePath(target, document_.Path());
        if (!resolved.path && FindAnchor(*editor_, target)) return true;
    }
    if (!resolved.path) {
        // A local fragment can contain URI punctuation, including ':' and '@'.
        if (target.StartsWith("#")) return true;
        const auto normalized = TrimSchemePrefix(target);
        if (normalized != target) {
            // A location colon cannot introduce a scheme after discarding
            // the directory or the first words of a missing file name.
            if (resolved.location.present && target.find(':') == resolved.location.file.length()) return true;
            target = normalized;
            resolved = ResolvePath(target, document_.Path());
        }
    }
    const auto& path = resolved.path;
    const auto& location = resolved.location;
    if (containingFolder) {
        if (path) return ShowContainingFolder(*path);
        // Never hand an unresolved folder request to a browser or mail handler.
        return true;
    }
    if (path && !wxDirExists(*path)) {
        const wxFileName name(*path);
        const auto extension = LowerAscii(name.GetExt());
        SyntaxDetectionOptions detection;
        detection.extensions = Preferences().schemeExtensions;
        detection.favoriteSchemes = Preferences().favoriteSchemes;
        const bool supported = location.present || name.GetFullName().StartsWith(".") || extension.empty() ||
                               extension == "cgi" || extension == "fcgi" ||
                               DetectLanguage(*path, {}, detection).has_value();
        if (supported) {
            std::vector<wxString> arguments{wxStandardPaths::Get().GetExecutablePath(), "--startup-file", *path};
            if (location.present) {
                arguments.emplace_back("--startup-caret");
                arguments.push_back(wxString::Format("%lld,%lld", location.line, location.column));
            }
            wxString error;
            return NativeLaunch::SpawnArguments(arguments, name.GetPath(), error);
        }
    }
    const auto external = ExternalTarget(target, path);
    if (!external.empty()) {
        wxString error;
        return LaunchDesktopTarget(*this, external, path ? wxFileName(*path).GetPath() : wxGetCwd(), error);
    }
    return true;
}
bool EditorFrame::OpenContainingFolder() {
    return !document_.Path().empty() && ShowContainingFolder(document_.Path());
}
