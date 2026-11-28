#include "editor/platform/width_kana.h"
#include "editor/platform/custom_case.h"
#include <wx/string.h>
#include <cwchar>
#ifdef __WXMSW__
#include <windows.h>
#else
#include "editor/platform/width_kana_data.h"
#include <algorithm>
#include <span>
#endif

namespace {
#ifndef __WXMSW__
const WidthKanaData::Mapping* Find(std::span<const WidthKanaData::Mapping> mappings, uint64_t key) {
    const auto found = std::ranges::lower_bound(mappings, key, {}, &WidthKanaData::Mapping::key);
    return found != mappings.end() && found->key == key ? &*found : nullptr;
}
int HangulIndex(std::span<const std::pair<uint32_t, uint32_t>> roles, uint32_t character) {
    const auto found = std::ranges::lower_bound(roles, character, {}, &std::pair<uint32_t, uint32_t>::first);
    return found != roles.end() && found->first == character ? static_cast<int>(found->second) : -1;
}
uint32_t ComposeHangul(uint32_t first, uint32_t second) {
    constexpr uint32_t syllableBase = 0xac00;
    constexpr uint32_t syllableLimit = 0xd7a4;
    constexpr uint32_t vowelCount = 21;
    constexpr uint32_t trailingCount = 28;
    const int lead = HangulIndex(WidthKanaData::HangulLead, first);
    const int vowel = HangulIndex(WidthKanaData::HangulVowel, second);
    if (lead >= 0 && vowel >= 0)
        return syllableBase + (static_cast<uint32_t>(lead) * vowelCount + static_cast<uint32_t>(vowel)) * trailingCount;
    const int trail = HangulIndex(WidthKanaData::HangulTrail, second);
    if (first >= syllableBase && first < syllableLimit && (first - syllableBase) % trailingCount == 0 && trail >= 0)
        return first + static_cast<uint32_t>(trail);
    return 0;
}
wxString CapturedMap(const wxString& input, int command) {
    using namespace WidthKanaData;
    std::span<const Mapping> singles;
    std::span<const Mapping> pairs;
    switch (command) {
    case CustomCaseCommand::Fullwidth:
        singles = FullwidthSingles;
        pairs = FullwidthPairs;
        break;
    case CustomCaseCommand::Halfwidth:
        singles = HalfwidthSingles;
        break;
    case CustomCaseCommand::Hiragana:
        singles = HiraganaSingles;
        break;
    case CustomCaseCommand::Katakana:
        singles = KatakanaSingles;
        break;
    default:
        return input;
    }
    wxString output;
    auto append = [&output, singles](uint32_t character) {
        if (const auto* mapped = Find(singles, character)) {
            output += wxUniChar(mapped->first);
            if (mapped->second != 0) output += wxUniChar(mapped->second);
        } else {
            output += wxUniChar(character);
        }
    };
    // NLS composes adjacent pairs in input order, without canonical reordering.
    // Keep the original scalar pending until composition succeeds or it is
    // emitted, and apply singleton mapping once. Iterating singleton mapping
    // to a fixed point would incorrectly turn mathematical A into fullwidth A.
    uint32_t pending = 0;
    bool havePending = false;
    for (const auto character : input) {
        const uint32_t next = character.GetValue();
        if (havePending && command == CustomCaseCommand::Fullwidth) {
            const auto composed = Find(pairs, (static_cast<uint64_t>(pending) << 21) | next);
            const auto hangul = ComposeHangul(pending, next);
            if (composed || hangul != 0) {
                pending = composed ? composed->first : hangul;
                continue;
            }
        }
        if (havePending) append(pending);
        pending = next;
        havePending = true;
    }
    if (havePending) append(pending);
    return output;
}
#endif
} // namespace

std::string MapWidthKana(std::string_view text, int command) {
    if (text.empty()) return {};
    const auto input = wxString::FromUTF8(text.data(), text.size());
    wxString output;
#ifdef __WXMSW__
    DWORD flags = 0;
    switch (command) {
    case CustomCaseCommand::Fullwidth:
        flags = LCMAP_FULLWIDTH;
        break;
    case CustomCaseCommand::Halfwidth:
        flags = LCMAP_HALFWIDTH;
        break;
    case CustomCaseCommand::Hiragana:
        flags = LCMAP_HIRAGANA;
        break;
    case CustomCaseCommand::Katakana:
        flags = LCMAP_KATAKANA;
        break;
    default:
        return std::string(text);
    }
    const auto source = input.ToStdWstring();
    const int length = static_cast<int>(source.size());
    const int count =
        LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, source.data(), length, nullptr, 0, nullptr, nullptr, 0);
    if (!count) return std::string(text);
    std::wstring mapped(count, L'\0');
    if (!LCMapStringEx(LOCALE_NAME_USER_DEFAULT, flags, source.data(), length, mapped.data(), count, nullptr, nullptr,
                       0))
        return std::string(text);
    output = wxString(mapped);
#else
    output = CapturedMap(input, command);
#endif
    // Pinned EditMapTextCase:1596 compares through the first UTF-16 NUL.
    if (output.empty() || output[0] == '\0' || std::wcscmp(input.wc_str(), output.wc_str()) == 0)
        return std::string(text);
    return output.ToStdString(wxConvUTF8);
}
