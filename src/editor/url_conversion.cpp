#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/ascii_character.h"
#include "editor/platform/utf8_scalar.h"
#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>
#ifdef __WXMSW__
#include <windows.h>
#include <shlwapi.h>
#endif

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
constexpr std::string_view trimSet = " \a\b\f\n\r\t\v";
size_t OriginalAllocation(size_t length) {
    return ((length + 1 + 15) & ~size_t{15}) * 3;
}
#ifdef __WXMSW__
std::string Convert(std::string_view text, UrlConversion command, size_t length) {
    // Keep the original API/count boundary, including its zero-filled result
    // when UrlUnescapeW rejects a decoded NUL (see captured fixtures).
    std::vector<wchar_t> input(text.size() + 1);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), input.data(),
                        static_cast<int>(input.size()));
    DWORD count = static_cast<DWORD>(OriginalAllocation(length) * (command == UrlConversion::Decode ? 1 : 3));
    std::vector<wchar_t> output(count);
    if (command == UrlConversion::Decode) {
        UrlUnescapeW(input.data(), output.data(), &count, URL_UNESCAPE_AS_UTF8);
    } else {
        const DWORD flags = command == UrlConversion::ComponentEncode
                                ? URL_ESCAPE_AS_UTF8 | URL_ESCAPE_ASCII_URI_COMPONENT | URL_ESCAPE_SEGMENT_ONLY
                                : URL_ESCAPE_AS_UTF8;
        UrlEscapeW(input.data(), output.data(), &count, flags);
    }
    std::string result(static_cast<size_t>(count) * 3, '\0');
    const int written = WideCharToMultiByte(CP_UTF8, 0, output.data(), static_cast<int>(count), result.data(),
                                            static_cast<int>(result.size()), nullptr, nullptr);
    result.resize(static_cast<size_t>(written));
    return result;
}
#else
std::string Escape(std::string_view text, bool component, bool slash = false, bool extras = false) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (const unsigned char ch : text) {
        const bool unreserved = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                                std::string_view("-._~").find(static_cast<char>(ch)) != std::string_view::npos;
        const bool unsafe = ch <= ' ' || ch >= 127 ||
                            std::string_view(R"("<>&\^`{}|[])").find(static_cast<char>(ch)) != std::string_view::npos;
        if (component ? !unreserved : unsafe || (slash && ch == '/') || (extras && (ch == '?' || ch == '#'))) {
            result += '%';
            result += hex[ch >> 4];
            result += hex[ch & 15];
        } else {
            result += static_cast<char>(ch);
        }
    }
    return result;
}
bool SchemeCharacter(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '-' ||
           ch == '.';
}
std::string ReadScheme(const std::string& text, size_t& prefixLength) {
    const auto colon = text.find(':');
    const auto prefix = std::string_view(text).substr(0, colon);
    std::string scheme;
    if (colon != std::string::npos && colon > 1 && std::all_of(prefix.begin(), prefix.end(), SchemeCharacter)) {
        prefixLength = colon + 1;
        scheme = text.substr(0, colon);
        for (auto& ch : scheme)
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    }
    return scheme;
}
bool StartsFileFragment(std::string_view path) {
    // UrlEscapeW treats '#' as part of the filename except immediately
    // after certain document extensions (see original-url-conversion.md).
    constexpr std::string_view extensions[] = {".doc", ".docx", ".dot",  ".rtf", ".xls", ".xlsx",
                                               ".xlt", ".ppt",  ".pptx", ".pps", ".pot", ".xps",
                                               ".xml", ".html", ".htm",  ".pdf", ".hta"};
    for (const auto ext : extensions) {
        if (path.size() >= ext.size() &&
            std::ranges::equal(path.substr(path.size() - ext.size()), ext, {}, Ascii::Lower))
            return true;
    }
    return false;
}
std::string EncodeFilePath(std::string_view path) {
    const auto escapePath = [](std::string_view value) { return Escape(value, false, false, true); };
    // UrlEscapeW accepts drive letters both directly and after a slash
    // prefix. It also accepts UNC paths with extra leading separators.
    const auto slashes = std::min(path.find_first_not_of('/'), path.size());
    path.remove_prefix(slashes);
    const bool drive = path.size() >= 2 && Ascii::Lower(path[0]) >= 'a' && Ascii::Lower(path[0]) <= 'z' &&
                       (path[1] == ':' || path[1] == '|');
    if (!slashes && !drive) return escapePath(path);
    constexpr size_t MaxDriveSlashes = 4;
    constexpr size_t MaxNetworkSlashes = 6;
    const bool network = slashes == 2 || (slashes >= 4 && slashes <= MaxNetworkSlashes);
    if (network && !(drive && slashes <= MaxDriveSlashes)) {
        const auto host = path.substr(0, path.find('/'));
        path.remove_prefix(host.size());
        if (wxString::FromUTF8(host.data(), host.size()).CmpNoCase("localhost") != 0)
            return "//" + std::string(host) + (path.empty() ? "/" : escapePath(path));
        path.remove_prefix(path.starts_with("//") ? 2 : path.starts_with('/') ? 1 : 0);
    }
    return "///" + escapePath(path);
}
std::string EncodePath(std::string_view scheme, std::string path) {
    const bool normalize = scheme == "http" || scheme == "https" || scheme == "ftp" || scheme == "file" ||
                           scheme == "news" || scheme == "snews" || scheme == "nntp" || scheme == "gopher" ||
                           scheme == "telnet";
    if (normalize) std::replace(path.begin(), path.end(), '\\', '/');
    if (scheme == "file") return EncodeFilePath(path);
    if (scheme == "mk") {
        // A help moniker keeps the @ prefix through the first forward slash.
        // There is no authority or implicit trailing slash for this scheme.
        if (path.starts_with('@')) {
            const auto end = path.find('/');
            if (end == std::string::npos) return path;
            return path.substr(0, end) + Escape(std::string_view(path).substr(end), false);
        }
        if (path.starts_with('\\')) path.front() = '/';
        return Escape(path, false);
    }
    if (path.starts_with("//")) {
        const auto end = path.find('/', 2);
        return path.substr(0, end) +
               (end == std::string::npos ? "/" : Escape(std::string_view(path).substr(end), false));
    }
    // UrlEscapeW consumes a backslash immediately after a single leading
    // slash. The remaining path cannot introduce an authority.
    if (path.starts_with("/\\")) path.erase(1, 1);
    if (scheme.empty() && path.starts_with('\\')) path.front() = '/';
    return Escape(path, false, !scheme.empty() && !path.starts_with('/'));
}
std::string Encode(const std::string& text, bool component) {
    if (component) return Escape(text, true);
    size_t prefixLength = 0;
    const auto scheme = ReadScheme(text, prefixLength);
    std::string result = scheme.empty() ? "" : scheme + ':';
    auto rest = std::string_view(text).substr(prefixLength);
    if (scheme == "mailto" || scheme == "about" || scheme == "javascript" || scheme == "vbscript" || scheme == "shell")
        return result + Escape(rest, false, true, true);
    const auto query = rest.find('?');
    auto fragment = rest.find('#');
    if (scheme == "file") {
        while (fragment < query && !StartsFileFragment(rest.substr(0, fragment)))
            fragment = rest.find('#', fragment + 1);
    }
    result += EncodePath(scheme, std::string(rest.substr(0, std::min(query, fragment))));
    if (query != std::string_view::npos)
        result += rest.substr(query, fragment > query ? fragment - query : std::string_view::npos);
    if (fragment != std::string_view::npos)
        result += rest.substr(fragment, query > fragment ? query - fragment : std::string_view::npos);
    return result;
}
std::string Convert(std::string_view text, UrlConversion command, size_t length) {
    const auto input = WindowsUtf8::ReplaceInvalid(text);
    if (command != UrlConversion::Decode) return Encode(input, command == UrlConversion::ComponentEncode);
    std::string bytes;
    for (size_t index = 0; index < input.size(); ++index) {
        if (input[index] != '%' || index + 2 >= input.size()) {
            bytes += input[index];
            continue;
        }
        const int high = Ascii::HexDigit(input[index + 1]);
        const int low = Ascii::HexDigit(input[index + 2]);
        if (high < 0 || low < 0) {
            bytes += input[index];
            continue;
        }
        const auto ch = static_cast<char>(high * 16 + low);
        if (!ch) return std::string(OriginalAllocation(length), '\0');
        bytes += ch;
        index += 2;
    }
    return WindowsUtf8::ReplaceInvalid(bytes);
}
#endif

NativeTextCopy DecodeSelection(std::string_view input, const NativeByteRanges& raw) {
    // A decoded NUL triggers the original whole-selection allocation behavior.
    if (raw.empty() || input.contains("%00")) return {Convert(input, UrlConversion::Decode, input.size()), {}};
    NativeTextCopy result;
    size_t offset = 0;
    const auto decodeUntil = [&](size_t end) {
        if (end > offset)
            result.bytes += Convert(input.substr(offset, end - offset), UrlConversion::Decode, end - offset);
    };
    // Literal native bytes cannot participate in an ASCII percent escape.
    for (const auto& range : raw) {
        decodeUntil(range.start);
        const auto start = static_cast<intptr_t>(result.bytes.size());
        result.bytes += input.substr(range.start, range.end - range.start);
        result.raw.push_back({start, static_cast<intptr_t>(result.bytes.size())});
        offset = range.end;
    }
    decodeUntil(input.size());
    return result;
}
} // namespace

std::string EditorControl::UrlEncodedSelection() {
    using Scintilla::Message;
    const auto length = Send(Message::GetSelText);
    if (!length) return {};
    std::string text(static_cast<size_t>(length) + 1, '\0');
    Send(Message::GetSelText, 0, reinterpret_cast<intptr_t>(text.data()));
    text.resize(static_cast<size_t>(length));
    auto input = std::string_view(text);
    const auto first = input.find_first_not_of(trimSet);
    if (first == std::string_view::npos) return {};
    input = input.substr(first, input.find_last_not_of(trimSet) - first + 1);
    return Convert(input, UrlConversion::Encode, static_cast<size_t>(length));
}

bool EditorControl::ConvertUrl(UrlConversion command) {
    using Scintilla::Message;
    // Original 89b8b36 EditURLEncode/EditURLDecode and EditReplaceMainSelection.
    const auto length = Send(Message::GetSelText);
    if (!length) return true;
    if (Send(Message::SelectionIsRectangle)) return false;
    std::string text(static_cast<size_t>(length) + 1, '\0');
    Send(Message::GetSelText, 0, reinterpret_cast<intptr_t>(text.data()));
    text.resize(static_cast<size_t>(length));
    auto input = std::string_view(text);
    if (command != UrlConversion::Decode) {
        const auto first = input.find_first_not_of(trimSet);
        if (first == std::string_view::npos) return true;
        input = input.substr(first, input.find_last_not_of(trimSet) - first + 1);
    }
    auto output = command == UrlConversion::Decode
                      ? DecodeSelection(input, core_->SelectedNativeRanges())
                      : NativeTextCopy{Convert(input, command, static_cast<size_t>(length)), {}};
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    ReplaceRangeAndSelect(start, end, output.bytes, std::move(output.raw));
    return true;
}
