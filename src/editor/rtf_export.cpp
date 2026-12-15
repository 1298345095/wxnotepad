#include "editor/editor_control.h"
#include "editor/character_boundary.h"
#include "editor/platform/clipboard.h"
#include "editor/platform/native_encoding.h"
#include "editor/platform/utf8_scalar.h"
#include "editor/selection_scope.h"
#include "Scintilla.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <wx/string.h>
#ifdef __WXMSW__
#include <windows.h>
#endif

namespace {
using enum Scintilla::Message;
constexpr size_t StyleCount = static_cast<size_t>(Scintilla::StylesCommon::Max) + 1;
constexpr unsigned DefaultStyle = static_cast<unsigned>(Scintilla::StylesCommon::Default);
constexpr unsigned DefaultBackground = 2;
constexpr auto Paragraph = R"(\pard\box\cbpat)";
constexpr auto ParagraphEnd = "\\par\n";

struct StyledRange {
    std::string packed;
    size_t length;
    unsigned codePage;
    size_t clippedStart = 0;
    size_t clippedEnd = 0;
};

StyledRange ReadRange(EditorControl& editor, Sci_Position start, Sci_Position end) {
    std::string packed(2 * static_cast<size_t>(end - start) + 2, '\0');
    const Sci_TextRangeFull range{{start, end}, packed.data()};
    const auto length = static_cast<size_t>(editor.Send(GetStyledTextFull, 0, reinterpret_cast<intptr_t>(&range)));
    return {std::move(packed), length, static_cast<unsigned>(editor.Send(GetCodePage))};
}

#ifdef __WXMSW__
void ConvertAnsi(StyledRange& range, Sci_Position start, unsigned codePage, const NativeByteRanges& rawBytes) {
    const std::string_view styles(range.packed.data(), range.length);
    const std::string_view text(range.packed.data() + range.length + 1, range.length);
    std::string converted;
    std::string convertedStyles;
    size_t offset = 0;
    auto raw = rawBytes.begin();
    while (offset < range.length) {
        auto end = range.length;
        const auto position = start + static_cast<Sci_Position>(offset);
        while (raw != rawBytes.end() && raw->end <= position)
            ++raw;
        const bool inRaw = raw != rawBytes.end() && raw->start <= position;
        if (raw != rawBytes.end()) end = std::min(end, static_cast<size_t>((inRaw ? raw->end : raw->start) - start));
        if (inRaw) {
            converted += text.substr(offset, end - offset);
            convertedStyles += styles.substr(offset, end - offset);
        } else {
            // Styles are byte-indexed. Like the Unicode writer, use
            // the first byte's style for each complete UTF-8 scalar.
            const auto limit = end;
            end = offset;
            do {
                end += WindowsUtf8::ReadScalar(text.substr(end, limit - end)).consumed;
            } while (end < limit && styles[end] == styles[offset]);
            const auto before = converted.size();
            converted += NativeBytesFromRanges(text.substr(offset, end - offset), 0, {}, codePage);
            convertedStyles.append(converted.size() - before, styles[offset]);
        }
        offset = end;
    }
    range.length = converted.size();
    range.packed = std::move(convertedStyles);
    range.packed += '\0';
    range.packed += converted;
    range.packed += '\0';
    range.codePage = codePage;
}
#endif

unsigned RtfAnsiCodePage() {
#ifdef __WXMSW__
    UINT page = ::GetACP();
    if (page == CP_UTF8) {
        constexpr LCTYPE legacyAnsi = 0x00000666;
        ::GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, legacyAnsi | LOCALE_RETURN_NUMBER,
                          reinterpret_cast<LPWSTR>(&page), sizeof(page) / sizeof(WCHAR));
    }
    return page;
#else
    constexpr unsigned westernAnsiCodePage = 1252;
    return westernAnsiCodePage;
#endif
}

bool IsRtfDelimiter(char ch) {
    return ch == '\\' || ch == '{' || ch == '}';
}

void AppendAnsiPair(std::string& output, std::string_view bytes) {
    if (!IsRtfDelimiter(bytes[1])) {
        output.append(bytes.substr(0, 2));
        return;
    }
    // Hex-escape both bytes together so a trail byte cannot start a control.
    constexpr char hex[] = "0123456789abcdef";
    for (const unsigned char byte : bytes.substr(0, 2)) {
        output += R"(\')";
        output += hex[byte >> 4];
        output += hex[byte & 15];
    }
}

void AppendUnicode(std::string& output, unsigned scalar);

void AppendFontName(std::string& output, std::string_view name) {
    // Font names come from UTF-8 styles, independently of the document's
    // ANSI page. A literal semicolon would terminate the font table entry.
    while (!name.empty()) {
        const auto scalar = WindowsUtf8::ReadScalar(name);
        if (scalar.value >= 0x80 || scalar.value == ';') {
            AppendUnicode(output, scalar.value);
        } else {
            if (IsRtfDelimiter(name.front())) output += '\\';
            output += name.front();
        }
        name.remove_prefix(scalar.consumed);
    }
}

struct Style {
    std::string font;
    unsigned foreground;
    unsigned background;
    int size;
    int weight;
    Scintilla::CharacterSet charset;
    bool italic;
    bool underline;
    bool strike;
    bool eolFilled;

    bool operator==(const Style&) const = default;
};

Style ReadStyle(EditorControl& editor, unsigned id) {
    const auto fontLength = static_cast<size_t>(editor.Send(StyleGetFont, id));
    std::string font(fontLength + 1, '\0');
    editor.Send(StyleGetFont, id, reinterpret_cast<intptr_t>(font.data()));
    font.resize(fontLength);
    return {std::move(font),
            static_cast<unsigned>(editor.Send(StyleGetFore, id)),
            static_cast<unsigned>(editor.Send(StyleGetBack, id)),
            static_cast<int>(editor.Send(StyleGetSizeFractional, id)),
            static_cast<int>(editor.Send(StyleGetWeight, id)),
            static_cast<Scintilla::CharacterSet>(editor.Send(StyleGetCharacterSet, id)),
            editor.Send(StyleGetItalic, id) != 0,
            editor.Send(StyleGetUnderline, id) != 0,
            editor.Send(StyleGetStrike, id) != 0,
            editor.Send(StyleGetEOLFilled, id) != 0};
}

using StyleMap = std::array<uint8_t, StyleCount>;

std::vector<Style> ReadUsedStyles(EditorControl& editor, std::string_view buffer, StyleMap& indices) {
    std::array<bool, StyleCount> used{};
    for (const unsigned char style : buffer)
        used[style] = true;
    std::vector<Style> styles{ReadStyle(editor, DefaultStyle)};
    used[DefaultStyle] = false;
    for (unsigned style = 0; style < used.size(); ++style) {
        if (!used[style]) continue;
        auto value = ReadStyle(editor, style);
        const auto existing = std::ranges::find(styles, value);
        indices[style] = static_cast<uint8_t>(existing - styles.begin());
        if (existing == styles.end()) styles.push_back(std::move(value));
    }
    return styles;
}

struct RtfStyle {
    std::array<std::string, 7> controls;
    unsigned background;
    bool eolFilled;
    bool escapeNative = false;
};

unsigned ColorIndex(std::vector<unsigned>& colors, unsigned value, size_t first) {
    const auto found = std::find(colors.begin() + static_cast<std::ptrdiff_t>(first), colors.end(), value);
    const auto index = static_cast<unsigned>(found - colors.begin()) + 1;
    if (found == colors.end()) colors.push_back(value);
    return index;
}
std::vector<RtfStyle> AppendTables(std::string& output, const std::vector<Style>& styles, unsigned codePage) {
    // RichEdit can use the system ANSI page for a default font even when
    // the RTF header names a different page. Bind that font to the text.
    const bool specifyPage = codePage != RtfAnsiCodePage();
#ifdef __WXMSW__
    auto pageCharset = Scintilla::CharacterSet::Default;
    CHARSETINFO info{};
    if (::TranslateCharsetInfo(reinterpret_cast<DWORD*>(static_cast<uintptr_t>(codePage)), &info, TCI_SRCCODEPAGE))
        pageCharset = static_cast<Scintilla::CharacterSet>(info.ciCharset);
#endif
    struct Font {
        wxString name;
        Scintilla::CharacterSet charset;
    };
    std::vector<Font> fonts;
    std::vector<unsigned> colors;
    std::vector<RtfStyle> records;
    output += R"({\rtf1\ansi\ansicpg)" + std::to_string(codePage) + R"(\deff0\deftab420{\fonttbl)";
    for (const auto& style : styles) {
        const auto font = wxString::FromUTF8(style.font);
        using enum Scintilla::CharacterSet;
        const auto charset = style.charset == Ansi ? Default : style.charset;
        const auto existing = std::ranges::find_if(
            fonts, [&](const Font& other) { return other.charset == charset && other.name.CmpNoCase(font) == 0; });
        const auto index = std::to_string(existing - fonts.begin());
        if (existing == fonts.end()) {
            fonts.push_back({font, charset});
            output += R"({\f)" + index + R"(\fnil)";
            if (charset != Default)
                output += R"(\fcharset)" + std::to_string(static_cast<int>(charset));
            else if (specifyPage)
                output += R"(\cpg)" + std::to_string(codePage);
            output += ' ';
            AppendFontName(output, style.font);
            output += ";}";
        }
        const auto foreground = ColorIndex(colors, style.foreground, 0);
        const auto background = ColorIndex(colors, style.background, 1);
        const auto halfPoints = style.size / (Scintilla::FontSizeMultiplier / 2);
        records.push_back(
            {{R"(\f)" + index, R"(\fs)" + std::to_string(halfPoints), R"(\cf)" + std::to_string(foreground),
              style.weight >= static_cast<int>(Scintilla::FontWeight::SemiBold) ? R"(\b)" : R"(\b0)",
              style.italic ? R"(\i)" : R"(\i0)", style.underline ? R"(\ul)" : R"(\ulnone)",
              style.strike ? R"(\strike)" : R"(\strike0)"},
             background,
             style.eolFilled});
#ifdef __WXMSW__
        records.back().escapeNative = charset != Default && charset != pageCharset;
#endif
    }
    output += R"(}{\colortbl;)";
    for (const auto color : colors) {
        constexpr unsigned componentMask = 0xff;
        output += R"(\red)" + std::to_string(color & componentMask) + R"(\green)" +
                  std::to_string((color >> 8) & componentMask) + R"(\blue)" +
                  std::to_string((color >> 16) & componentMask) + ';';
    }
    output += "}\n";
    return records;
}

void AppendStyle(std::string& output, const RtfStyle* previous, const RtfStyle& current) {
    const auto before = output.size();
    for (size_t index = 0; index < current.controls.size(); ++index) {
        if (!previous || current.controls[index] != previous->controls[index]) output += current.controls[index];
    }
    if (output.size() != before) output += ' ';
}

void AppendUnicode(std::string& output, unsigned scalar) {
    const auto appendUnit = [&output](unsigned unit) {
        output += R"(\u)" + std::to_string(static_cast<int16_t>(unit)) + '?';
    };
    constexpr unsigned supplementary = 0x10000;
    if (scalar < supplementary) {
        appendUnit(scalar);
    } else {
        appendUnit(0xd800 + ((scalar - supplementary) >> 10));
        appendUnit(0xdc00 + (scalar & 0x3ff));
    }
}

class ParagraphStyles {
public:
    explicit ParagraphStyles(const RtfStyle* initial)
        : background_(initial && initial->eolFilled ? initial->background : DefaultBackground),
          eolFilled_(initial && initial->eolFilled) {}

    void Start(std::string& output) const { output += Paragraph + std::to_string(background_); }

    void Apply(std::string& output, const RtfStyle& current) {
        if (&current == previous_) return;
        AppendStyle(output, previous_, current);
        previous_ = &current;
        const auto next = current.background == background_ ? 0 : current.background;
        if (highlight_ == next) return;
        output += R"(\highlight)" + std::to_string(next) + ' ';
        highlight_ = next;
    }

    void EndLine(std::string& output, const RtfStyle* nextLine) {
        if (!UpdateBackground(nextLine)) {
            output += "\\line\n";
            return;
        }
        previous_ = nullptr;
        output += ParagraphEnd;
        Start(output);
        // Paragraph defaults do not clear character highlighting.
        if (std::exchange(highlight_, 0U)) output += R"(\highlight0)";
    }

private:
    bool UpdateBackground(const RtfStyle* nextLine) {
        const bool previouslyFilled = std::exchange(eolFilled_, nextLine && nextLine->eolFilled);
        if (eolFilled_) return std::exchange(background_, nextLine->background) != nextLine->background;
        if (!previouslyFilled) return false;
        background_ = DefaultBackground;
        return true;
    }

    unsigned background_;
    bool eolFilled_;
    unsigned highlight_ = 0;
    const RtfStyle* previous_ = nullptr;
};
std::string SerializeRtf(EditorControl& editor, const StyledRange& range, intptr_t start) {
    const std::string_view packed = range.packed;
    const auto length = range.length;
    const bool unicode = range.codePage == Scintilla::CpUtf8;
    const auto codePage = unicode || !range.codePage ? RtfAnsiCodePage() : range.codePage;
    StyleMap indices{};
    const auto styles = ReadUsedStyles(editor, packed.substr(0, length), indices);
    std::string output;
    const auto rtf = AppendTables(output, styles, codePage);
    const auto styleAt = [&](size_t offset) -> const RtfStyle& {
        return rtf[indices[static_cast<unsigned char>(packed[offset])]];
    };
    const auto text = packed.substr(length + 1, length);
    const auto paragraphAt = [&](size_t lineStart) -> const RtfStyle* {
        // Only a separator in the exported bytes can fill a paragraph.
        // PositionFromLine also returns EOF for a missing next line.
        auto eol = text.find_first_of("\r\n", lineStart);
        if (eol == text.npos) return nullptr;
        if (text[eol] == '\r' && eol + 1 < length && text[eol + 1] == '\n') ++eol;
        return &styleAt(eol);
    };
    ParagraphStyles paragraphs(paragraphAt(0));
    paragraphs.Start(output);
    const bool useTabs = editor.Send(GetUseTabs);
    const auto tabWidth = static_cast<size_t>(editor.Send(GetTabWidth));
    size_t column = 0;
    if (!useTabs && start > 0) {
        // Only an expanded tab on the first exported line depends on the omitted prefix.
        const auto first = text.find_first_of("\t\r\n");
        if (first != text.npos && text[first] == '\t') {
            if (range.clippedStart) start = SnapToCharacterBoundary(editor, start, BoundaryDirection::Backward);
            column = static_cast<size_t>(editor.Send(GetColumn, start, -1));
        }
    }
    for (size_t offset = 0; offset < length; ++offset) {
        const auto& style = styleAt(offset);
        paragraphs.Apply(output, style);
        const auto character = text[offset];
        ++column;
        if (offset < range.clippedStart || offset >= length - range.clippedEnd) {
            AppendUnicode(output, Scintilla::Internal::unicodeReplacementChar);
            offset = (offset < range.clippedStart ? range.clippedStart : length) - 1;
        } else if (character == '\t') {
            if (useTabs) {
                output += R"(\tab )";
            } else {
                const auto padding = tabWidth - ((column - 1) % tabWidth);
                output.append(padding, ' ');
                column += padding - 1;
            }
        } else if (character == '\r' || character == '\n') {
            column = 0;
            if (character == '\r' && offset + 1 < length && text[offset + 1] == '\n') ++offset;
            paragraphs.EndLine(output, paragraphAt(offset + 1));
        } else if (character == '\0') {
            // Native readers can stop at a literal NUL in the clipboard format.
            AppendUnicode(output, 0);
        } else if (!unicode && static_cast<unsigned char>(character) >= 0x80) {
            const auto bytes = text.substr(offset, length - range.clippedEnd - offset);
            const auto width = NativeLegacyCharacterWidth(bytes, codePage);
            if (!width) {
                // Otherwise a dangling lead can consume the next RTF control.
                AppendUnicode(output, Scintilla::Internal::unicodeReplacementChar);
            } else {
                // RichEdit decodes raw bytes using the font charset ahead of the document code page.
                if (style.escapeNative)
                    AppendUnicode(output, NativeDefaultEncodingCharacter(bytes, codePage));
                else if (width == 2)
                    AppendAnsiPair(output, bytes);
                else
                    output += bytes.substr(0, width);
                offset += width - 1;
            }
        } else if (unicode && static_cast<unsigned char>(character) >= 0x80) {
            // Decode only the selected bytes. A partial or malformed scalar
            // must not borrow the next character or emit an unpaired surrogate.
            const auto scalar = WindowsUtf8::ReadScalar(text.substr(offset));
            AppendUnicode(output, scalar.value);
            offset += scalar.consumed - 1;
        } else {
            if (IsRtfDelimiter(character)) output += '\\';
            output += character;
        }
    }
    output += ParagraphEnd;
    output += '}';
    return output;
}
} // namespace

void EditorControl::CopyAsRtf([[maybe_unused]] std::optional<unsigned> nativeCodePage) {
    if (IsRectangularSelection(*this) && Send(GetSelectionEmpty)) return;
    auto start = Send(GetSelectionStart);
    auto end = Send(GetSelectionEnd);
    if (start == end) {
        // A secondary selection must never make an empty main range export the whole file.
        if (IsWholeLineSelection(*this) || !Send(GetSelectionEmpty)) return;
        start = 0;
        end = Send(GetLength);
    }
    if (end == start) return;
    Send(Colourise, 0, end);
    auto range = ReadRange(*this, start, end);
    // A clipped UTF-8 fragment survives ANSI conversion verbatim and can
    // look like a different, complete DBCS character. Measure both fragments
    // in the source buffer, keeping CR and LF independently selectable.
    if (Send(GetCharAt, start) != '\n')
        range.clippedStart = std::min(end, SnapToCharacterBoundary(*this, start, BoundaryDirection::Forward)) - start;
    if (range.clippedStart < range.length && Send(GetCharAt, end) != '\n')
        range.clippedEnd = end - SnapToCharacterBoundary(*this, end, BoundaryDirection::Backward);
#ifdef __WXMSW__
    if (nativeCodePage && range.codePage == Scintilla::CpUtf8 && *nativeCodePage != Scintilla::CpUtf8)
        ConvertAnsi(range, start, *nativeCodePage, *RawNativeBytes());
#endif
    EditorClipboard::WriteRtf(*GetParent(), SerializeRtf(*this, range, start));
}
