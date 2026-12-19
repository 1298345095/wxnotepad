// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
#include "editor/character_information.h"
#include "editor/character_boundary.h"
#include "editor/editor_control.h"
#include "editor/editor_core.h"
#include "editor/platform/native_encoding.h"
#include "editor/target_edit.h"
#include <algorithm>
#include <string>
#include <format>
#include <iterator>
#include <wx/dynlib.h>
#include <wx/log.h>
#ifdef __WXMSW__
#include <windows.h>
#else
#include "document/encoding/chinese_codec.h"
#include "document/encoding/gbk_codec.h"
#include "document/encoding/japanese_korean_codec.h"
#include "document/encoding/single_byte_codec.h"
#include "editor/platform/utf8_scalar.h"
#if __has_include(<unicode/uvernum.h>)
// Optional build-host system ICU version; the application never links or bundles
// ICU. Without the system header or runtime service, omit the optional fields.
#include <unicode/uvernum.h>
#endif
#endif

namespace {
class CharacterMetadata final {
public:
    CharacterMetadata() {
        wxLogNull quiet;
        wxString suffix;
#ifdef __WXMSW__
        wchar_t directory[MAX_PATH]{};
        if (!GetSystemDirectoryW(directory, MAX_PATH)) return;
        if (!library_.Load(wxString(directory) + "/icu.dll", wxDL_VERBATIM | wxDL_NOW)) return;
#elif defined(U_ICU_VERSION_MAJOR_NUM)
        suffix = wxString::Format("_%d", U_ICU_VERSION_MAJOR_NUM);
        if (!library_.Load(wxString::Format("libicuuc.so.%d", U_ICU_VERSION_MAJOR_NUM), wxDL_VERBATIM | wxDL_NOW))
            return;
#else
        return;
#endif
        name_ = reinterpret_cast<CharName>(library_.GetSymbol("u_charName" + suffix));
        property_ = reinterpret_cast<IntProperty>(library_.GetSymbol("u_getIntPropertyValue" + suffix));
        propertyName_ = reinterpret_cast<PropertyName>(library_.GetSymbol("u_getPropertyValueName" + suffix));
    }
    void Append(std::string& output, uint32_t character) const {
        // Original U_EXTENDED_CHAR_NAME and UCHAR_GENERAL_CATEGORY. Load all
        // three exports before adding either optional field, as Notepad4 does.
        if (!name_ || !property_ || !propertyName_) return;
        constexpr int extendedCharacterName = 2;
        constexpr int generalCategory = 0x1005;
        constexpr int shortPropertyName = 0;
        constexpr int longPropertyName = 1;
        char name[256]{};
        int error = 0;
        name_(character, extendedCharacterName, name, static_cast<int>(std::size(name)), &error);
        const auto category = property_(character, generalCategory);
        std::format_to(std::back_inserter(output), "\nName: {}\nCategory: {} {}", name,
                       propertyName_(generalCategory, category, shortPropertyName),
                       propertyName_(generalCategory, category, longPropertyName));
    }

private:
    using CharName = int32_t (*)(uint32_t, int, char*, int32_t, int*);
    using IntProperty = int32_t (*)(uint32_t, int);
    using PropertyName = const char* (*)(int, int32_t, int);
    wxDynamicLibrary library_;
    CharName name_ = nullptr;
    IntProperty property_ = nullptr;
    PropertyName propertyName_ = nullptr;
};

uint32_t NativeCharacter(std::string_view bytes, unsigned page) {
#ifndef __WXMSW__
    // Read exactly one retained character. Two single-byte letters can
    // otherwise look like a valid UTF-8 scalar together.
    const auto encodings = ReloadEncodings();
    const auto entry = std::ranges::find(encodings, page, &FileEncodingInfo::codePage);
    const auto width = NativeLegacyCharacterWidth(bytes, page);
    // Other multibyte and stateful encodings need more than this native
    // buffer's single-character width information.
    if (width && entry != encodings.end() &&
        (entry->family == CodecFamily::SingleByte || page == Gb18030CodePage ||
         Scintilla::Internal::IsDBCSCodePage(static_cast<int>(page)))) {
        const auto first = bytes.substr(0, width);
        std::optional<std::string> decoded;
        switch (entry->family) {
        case CodecFamily::SingleByte:
            decoded = DecodeSingleByte(first, entry->encoding);
            break;
        case CodecFamily::Gbk:
            decoded = DecodeGbk(first);
            break;
        case CodecFamily::Chinese:
            decoded = DecodeChinese(first, entry->encoding);
            break;
        case CodecFamily::JapaneseKorean:
            decoded = DecodeJapaneseKorean(first, entry->encoding);
            break;
        default:
            break;
        }
        if (decoded && !decoded->empty()) return WindowsUtf8::ReadScalar(*decoded).value;
    }
#endif
    return NativeDefaultEncodingCharacter(bytes, page);
}
} // namespace

bool ShowHexCode(EditorControl& editor, std::optional<unsigned> nativeCodePage) {
    using enum Scintilla::Message;
    // Notepad4 89b8b36 EditShowHex: the binary selection getter preserves NUL,
    // and multiple selections retain the original inter-selection EOL bytes.
    const auto selection =
        editor.core_->ReadConversionSelection(EditorControl::Core::ConversionInput::Binary, nativeCodePage);
    const auto& bytes = selection.text.bytes;
    if (bytes.empty()) return true;
    if (editor.Send(SelectionIsRectangle)) return false;
    const auto end = selection.end;
    if (IsProtectedEdit(editor, end, end)) return true;
    std::string output("[");
    for (const unsigned char byte : bytes) {
        output += "0123456789ABCDEF"[byte >> 4];
        output += "0123456789ABCDEF"[byte & 15];
        output += ' ';
    }
    output.back() = ']';
    const auto revision = editor.DocumentRevision();
    const TargetEditGroup group(editor);
    editor.Send(InsertText, end, reinterpret_cast<intptr_t>(output.c_str()));
    // Read-only Show Hex retains the original clamped selection movement.
    if (editor.DocumentRevision() == revision && !editor.Send(GetReadOnly)) return true;
    SetSelectionAfterEdit(editor, end, end + static_cast<intptr_t>(output.size()));
    return true;
}

std::string CharacterInformation(EditorControl& editor, std::optional<unsigned> nativeCodePage) {
    using enum Scintilla::Message;
    // Adapted from Notepad4 89b8b36 EditShowCharacterInfo. GetCharacterAndWidth
    // supplies the scalar at the *selection start*, including zero at EOF.
    const auto start = editor.Send(GetSelectionStart);
    // CR and LF have separate character information even inside a CRLF.
    const auto position = editor.Send(GetCharAt, start) == '\n'
                              ? start
                              : SnapToCharacterBoundary(editor, start, BoundaryDirection::Backward);
#ifndef __WXMSW__
    // Linux keeps unmarked text in UTF-8 even in a native session.
    if (nativeCodePage && !NativeByteRuns::Intersects(*editor.RawNativeBytes(), position, position + 1))
        nativeCodePage.reset();
#endif
    const auto character = nativeCodePage
                               ? NativeCharacter(editor.NativeBytesAfter(position, nativeCodePage), *nativeCodePage)
                               : static_cast<uint32_t>(editor.Send(GetCharacterAndWidth, position));
    std::string output = character < 0x10000 ? std::format("Unicode: U+{:04X}\nUTF-16:", character)
                                             : std::format("Unicode: U+{:06X}\nUTF-16:", character);
    if (character >= 0x10000) {
        std::format_to(std::back_inserter(output), " {:04X} {:04X}", 0xd800 + ((character - 0x10000) >> 10),
                       0xdc00 + (character & 0x3ff));
    } else {
        std::format_to(std::back_inserter(output), " {:04X}", character);
    }
    output += "\nUTF-8:";
    // Original WideCharToMultiByte(CP_UTF8, 0) replaces the singleton surrogate
    // used by the core to report an invalid UTF-8 byte. Keep that sentinel in
    // the Unicode/UTF-16 fields while matching its original UTF-8 conversion.
    const auto utf8Character = character >= 0xd800 && character <= 0xdfff ? 0xfffd : character;
    const auto bytes = utf8Character <= 0x7f ? std::string(1, static_cast<char>(utf8Character))
                                             : wxString(wxUniChar(utf8Character)).utf8_string();
    for (const unsigned char byte : bytes)
        std::format_to(std::back_inserter(output), " {:02X}", byte);
    std::format_to(std::back_inserter(output), "\nHTML: &#{};", character);
    static const CharacterMetadata metadata;
    metadata.Append(output, character);
    return output;
}
