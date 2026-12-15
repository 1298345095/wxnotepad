#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/native_byte_runs.h"
#include "editor/ascii_character.h"
#include "editor/platform/utf8_scalar.h"
#include "editor/platform/native_encoding.h"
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
bool SchemeCharacter(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '-' ||
           ch == '.';
}
std::string ReadScheme(std::string_view text, size_t& prefixLength) {
    const auto colon = text.find(':');
    const auto prefix = text.substr(0, colon);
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
                                               ".xml", ".html", ".htm",  ".pdf", ".hta", ".xbap"};
    for (const auto ext : extensions) {
        if (path.size() >= ext.size() &&
            std::ranges::equal(path.substr(path.size() - ext.size()), ext, {}, Ascii::Lower))
            return true;
    }
    return false;
}
bool NormalizeSeparators(std::string_view scheme) {
    return scheme == "http" || scheme == "https" || scheme == "ftp" || scheme == "file" || scheme == "news" ||
           scheme == "snews" || scheme == "nntp" || scheme == "gopher" || scheme == "telnet" || scheme == "search" ||
           scheme == "search-ms";
}
struct UrlParts {
    std::string scheme;
    std::string_view path;
    std::string_view query;
    std::string_view fragment;
    bool opaque = false;
};
UrlParts SplitUrl(std::string_view text) {
    size_t prefixLength = 0;
    UrlParts parts;
    parts.scheme = ReadScheme(text, prefixLength);
    const auto& scheme = parts.scheme;
    const auto rest = text.substr(prefixLength);
    parts.path = rest;
    if (scheme == "mailto" || scheme == "about" || scheme == "javascript" || scheme == "vbscript" ||
        scheme == "shell" || scheme == "knownfolder") {
        parts.opaque = true;
        return parts;
    }
    const auto query = rest.find('?');
    auto fragment = rest.find('#');
    if (scheme == "file") {
        while (fragment < query && !StartsFileFragment(rest.substr(0, fragment)))
            fragment = rest.find('#', fragment + 1);
    }
    parts.path = rest.substr(0, std::min(query, fragment));
    if (query != std::string_view::npos)
        parts.query = rest.substr(query, fragment > query ? fragment - query : std::string_view::npos);
    if (fragment != std::string_view::npos)
        parts.fragment = rest.substr(fragment, query > fragment ? query - fragment : std::string_view::npos);
    return parts;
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
bool HasFileDrivePrefix(std::string_view path) {
    if (path.size() < 2) return false;
    const auto first = WindowsUtf8::ReadScalar(path);
    // UrlEscapeW checks the second UTF-16 unit. A pipe accepts any first
    // unit, while a colon requires an ASCII or Latin-1 letter.
    const auto ch = first.value;
    if (ch > 0xffff || first.consumed == path.size()) return false;
    const auto separator = path[first.consumed];
    if (separator != ':') return separator == '|';
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= U'À' && ch <= U'ÿ' && ch != U'×' && ch != U'÷');
}
std::string EncodeFilePath(std::string_view path) {
    const auto escapePath = [](std::string_view value) { return Escape(value, false, false, true); };
    // UrlEscapeW accepts drive letters both directly and after a slash
    // prefix. It also accepts UNC paths with extra leading separators.
    const auto slashes = std::min(path.find_first_not_of('/'), path.size());
    path.remove_prefix(slashes);
    const bool drive = HasFileDrivePrefix(path);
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
    if (NormalizeSeparators(scheme)) std::replace(path.begin(), path.end(), '\\', '/');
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
    const auto parts = SplitUrl(text);
    std::string result = parts.scheme.empty() ? "" : parts.scheme + ':';
    if (parts.opaque) return result + Escape(parts.path, false, true, true);
    result += EncodePath(parts.scheme, std::string(parts.path));
    result += parts.query;
    result += parts.fragment;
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

void AppendWithNativeBytes(NativeTextCopy& output, std::string_view text, const NativeByteRanges& raw,
                           const auto& convert) {
    size_t offset = 0;
    const auto convertUntil = [&](size_t end) {
        if (end > offset) output.bytes += convert(text.substr(offset, end - offset));
    };
    for (const auto& range : raw) {
        convertUntil(range.start);
        const auto start = static_cast<intptr_t>(output.bytes.size());
        output.bytes += text.substr(range.start, range.end - range.start);
        output.raw.push_back({start, static_cast<intptr_t>(output.bytes.size())});
        offset = range.end;
    }
    convertUntil(text.size());
}

void RestoreUrlLiterals(NativeTextCopy& output, const NativeTextCopy& source, std::string_view selection,
                        std::string_view input, const NativeByteRanges& decoded) {
    if (source.raw.empty()) return;
    // URL delimiters lie outside native characters. The most recent run
    // before each delimiter accounts for the cumulative UTF-8 length change.
    const auto sourceOffset = [&](intptr_t position) {
        const auto next = std::ranges::upper_bound(decoded, position, {}, &NativeByteRange::end);
        if (next == decoded.begin()) return position;
        const auto index = static_cast<size_t>(next - decoded.begin() - 1);
        return position - decoded[index].end + source.raw[index].end;
    };
    const auto parts = SplitUrl(input);
    if (parts.opaque) return;
    // Keep the platform encoder's path and scheme. Restore native spans only
    // where the encoder actually copied a field without escaping it.
    const auto appendLiteral = [&](std::string_view field) {
        if (field.empty()) return;
        const auto start = sourceOffset(field.data() - selection.data());
        const auto end = sourceOffset(field.data() + field.size() - selection.data());
        NativeByteRanges ranges;
        NativeByteRuns::CopyRanges(ranges, source.raw, start, end, 0);
        const auto original = std::string_view(source.bytes).substr(start, end - start);
        AppendWithNativeBytes(output, original, ranges, WindowsUtf8::ReplaceInvalid);
    };
    const auto prefix = static_cast<size_t>(parts.path.data() - input.data());
    const bool moniker = parts.scheme == "mk" && parts.path.starts_with('@');
    if (prefix > output.bytes.size()) return;
    if (moniker || output.bytes.compare(prefix, 2, "//") == 0) {
        const auto separators = NormalizeSeparators(parts.scheme) ? "/\\" : "/";
        const auto first = moniker ? 0 : parts.path.find_first_not_of(separators);
        if (first != std::string_view::npos) {
            auto host = parts.path.substr(first);
            host = host.substr(0, host.find_first_of(separators));
            const auto normalized = WindowsUtf8::ReplaceInvalid(host);
            const auto dest = prefix + (moniker ? 0 : 2);
            if (output.bytes.compare(dest, normalized.size(), normalized) == 0) {
                auto tail = output.bytes.substr(dest + normalized.size());
                output.bytes.resize(dest);
                appendLiteral(host);
                output.bytes += tail;
            }
        }
    }
    // A query can move before the fragment. Map each from its original
    // selection offset, even if both contain identical text.
    const auto suffix = WindowsUtf8::ReplaceInvalid(parts.query) + WindowsUtf8::ReplaceInvalid(parts.fragment);
    if (output.bytes.ends_with(suffix)) {
        output.bytes.resize(output.bytes.size() - suffix.size());
        appendLiteral(parts.query);
        appendLiteral(parts.fragment);
    }
}

NativeTextCopy DecodeSelection(std::string_view input, const NativeByteRanges& raw, std::optional<unsigned> page) {
    // A decoded NUL exposes the original allocation length, measured in
    // document bytes. Only this case needs to reconstruct the native length.
    const bool decodedNul = (page || !raw.empty()) && input.contains("%00");
    if (raw.empty() || decodedNul) {
        const auto length = decodedNul && page ? NativeBytesFromRanges(input, 0, raw, page).size() : input.size();
        return {Convert(input, UrlConversion::Decode, length), {}};
    }
    NativeTextCopy result;
    // Literal native bytes cannot participate in an ASCII percent escape.
    AppendWithNativeBytes(result, input, raw,
                          [](std::string_view part) { return Convert(part, UrlConversion::Decode, part.size()); });
    return result;
}
} // namespace

std::string EditorControl::UrlEncodedSelection() {
    const auto text = SelectionUtf8();
    auto input = std::string_view(text);
    const auto first = input.find_first_not_of(trimSet);
    if (first == std::string_view::npos) return {};
    input = input.substr(first, input.find_last_not_of(trimSet) - first + 1);
    return Convert(input, UrlConversion::Encode, text.size());
}

bool EditorControl::ConvertUrl(UrlConversion command) {
    using Scintilla::Message;
    // Original 89b8b36 EditURLEncode/EditURLDecode and EditReplaceMainSelection.
    const auto length = Send(Message::GetSelText);
    if (!length) return true;
    if (Send(Message::SelectionIsRectangle)) return false;
    auto [source, start, end] = core_->ReadConversionSelection(
        command == UrlConversion::Decode ? Core::ConversionInput::ScanAscii : Core::ConversionInput::PreserveNative);
    if (source.bytes.empty()) return true;
    NativeByteRanges decoded;
    std::string unicode;
    std::string_view selection = source.bytes;
    if (command != UrlConversion::Decode && nativeBufferCodePage_ && !source.raw.empty()) {
        unicode = DecodeNativeSpans(source.bytes, source.raw, *nativeBufferCodePage_, &decoded);
        selection = unicode;
    }
    auto input = selection;
    if (command != UrlConversion::Decode) {
        const auto first = input.find_first_not_of(trimSet);
        if (first == std::string_view::npos) return true;
        input = input.substr(first, input.find_last_not_of(trimSet) - first + 1);
    }
    auto output = command == UrlConversion::Decode ? DecodeSelection(input, source.raw, nativeBufferCodePage_)
                                                   : NativeTextCopy{Convert(input, command, selection.size()), {}};
    if (command == UrlConversion::Encode) RestoreUrlLiterals(output, source, selection, input, decoded);
    ReplaceRangeAndSelect(start, end, output.bytes, std::move(output.raw));
    return true;
}
