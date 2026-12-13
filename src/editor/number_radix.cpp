#include "editor/editor_control.h"
#include "editor/ascii_character.h"
#include "editor/editor_core.h"
#include <array>
#include <charconv>
#include <string>
#include <string_view>
#include <utility>

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
using Scintilla::Message;
bool IsAlphaNumeric(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}
void ConvertNumRadix(std::string& output, uint64_t num, unsigned radix) {
    // Adapted from Notepad4 89b8b36 Edit.cpp::ConvertNumRadix.
    if (radix == 16 || radix == 10) {
        std::array<char, 32> buffer{};
        const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), num, static_cast<int>(radix));
        if (radix == 16) output += "0x";
        output.append(buffer.data(), result.ptr);
    } else {
        std::array<char, 80> buffer{};
        unsigned index = buffer.size() - 1;
        unsigned bitCount = 0;
        const unsigned shift = radix == 8 ? 3 : 1;
        do {
            buffer[--index] = static_cast<char>('0' + (num & (radix - 1)));
            num >>= shift;
            ++bitCount;
            if (radix == 2 && num && (bitCount & 7) == 0) buffer[--index] = '_';
        } while (num);
        buffer[--index] = radix == 8 ? 'O' : 'b';
        buffer[--index] = '0';
        output += buffer.data() + index;
    }
}
uint64_t ReadNumber(std::string_view& input, unsigned radix) {
    uint64_t value = 0;
    while (!input.empty()) {
        if (input.front() != '_') {
            const int digit = Ascii::HexDigit(input.front());
            if (digit < 0 || static_cast<unsigned>(digit) >= radix) break;
            value = value * radix + static_cast<unsigned>(digit);
        }
        input.remove_prefix(1);
    }
    return value;
}

void ConvertLeadingZero(std::string& output, std::string_view& input, unsigned radix) {
    input.remove_prefix(1);
    const char prefix = input.empty() ? '\0' : static_cast<char>(Ascii::Lower(input.front()));
    const unsigned base = prefix == 'x' ? 16 : prefix == 'o' ? 8 : prefix == 'b' ? 2 : 10;
    if (base == radix || (base == 10 && (prefix < '0' || prefix > '9'))) {
        output += '0';
        return;
    }
    if (base != 10) input.remove_prefix(1);
    ConvertNumRadix(output, ReadNumber(input, base), radix);
}

void ConvertNumbers(std::string& output, std::string_view input, unsigned radix) {
    // Preserve the pinned EditConvertNumRadix scanner, including unsigned wrap,
    // incomplete prefixes, underscores and the already-matching radix shortcut.
    while (!input.empty()) {
        const auto ch = input.front();
        if (ch == '0') {
            ConvertLeadingZero(output, input, radix);
        } else if (ch >= '1' && ch <= '9' && radix != 10) {
            ConvertNumRadix(output, ReadNumber(input, 10), radix);
        } else {
            size_t count = 1;
            if (IsAlphaNumeric(ch) || ch == '_') {
                while (count < input.size() && (IsAlphaNumeric(input[count]) || input[count] == '_'))
                    ++count;
            }
            output += input.substr(0, count);
            input.remove_prefix(count);
        }
    }
}
} // namespace

bool EditorControl::ConvertNumberRadix(unsigned radix) {
    const auto input = SelectedBytes(std::nullopt, SelectionFormat::Text);
    if (input.empty()) return true;
    if (Send(Message::SelectionIsRectangle)) return false;
    // A deleted lead byte can leave a marked ASCII letter or underscore.
    // Recheck the pairs so those standalone bytes participate in the scan.
    auto raw = core_->SelectedNativeRanges(/*separateAscii=*/true);
    std::string output;
    // A native character can end in an ASCII letter or underscore. Keep
    // its bytes out of the identifier and number scanners.
    const std::string_view text(input);
    size_t offset = 0;
    for (auto& range : raw) {
        const auto start = static_cast<size_t>(range.start);
        const auto end = static_cast<size_t>(range.end);
        ConvertNumbers(output, text.substr(offset, start - offset), radix);
        range.start = static_cast<intptr_t>(output.size());
        output += text.substr(start, end - start);
        range.end = static_cast<intptr_t>(output.size());
        offset = end;
    }
    ConvertNumbers(output, text.substr(offset), radix);
    // Original EditReplaceMainSelection: GetSelText may concatenate multiple
    // selections, but replacement and direction use only the main selection.
    const auto start = Send(Message::GetSelectionStart);
    const auto end = Send(Message::GetSelectionEnd);
    ReplaceRangeAndSelect(start, end, output, std::move(raw));
    return true;
}
