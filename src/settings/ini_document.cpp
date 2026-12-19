#include "settings/ini_document.h"
#include "settings/ini_update.h"
#include "settings/ini_text.h"
#include "document/encoding/wx_conversion.h"
#include "editor/ascii_character.h"
#include <wx/convauto.h>
#include <wx/ffile.h>
#include <wx/filefn.h>
#include <wx/wxcrt.h>
#include <algorithm>
#include <compare>
#include <cstdlib>
#include <limits>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace {
// Indexed reads, linear scans and writes must agree on section names. Keep
// ASCII settings independent of LC_CTYPE and wx case rules for other letters.
std::strong_ordering CompareIniNames(const wxString& left, const wxString& right) {
    const auto fold = [](wxUniChar ch) {
        const auto value = ch.GetValue();
        return value < 128 ? static_cast<unsigned>(Ascii::Lower(value)) : wxTolower(ch).GetValue();
    };
    return std::lexicographical_compare_three_way(left.begin(), left.end(), right.begin(), right.end(),
                                                  [fold](wxUniChar a, wxUniChar b) { return fold(a) <=> fold(b); });
}

// Only marked history keys use escapes. Older numbered entries may
// contain literal backslashes, even when the text looks like an escape.
constexpr auto MultilineSuffix = ".multiline";

bool IsSearchHistory(const wxString& section) {
    return CompareIniNames(section, "Recent Find") == 0 || CompareIniNames(section, "Recent Replace") == 0;
}

wxString DecodeHistoryLines(const wxString& value) {
    wxString result;
    bool escaped = false;
    for (const auto ch : value) {
        if (escaped) {
            if (ch == 'r')
                result += '\r';
            else if (ch == 'n')
                result += '\n';
            else {
                if (ch != '\\') result += '\\';
                result += ch;
            }
            escaped = false;
        } else if (ch == '\\') {
            escaped = true;
        } else {
            result += ch;
        }
    }
    if (escaped) result += '\\';
    return result;
}

std::optional<std::wstring> DecodeIni(std::string_view bytes) {
    // wxConvAuto expects more input for a BOM alone, including an ambiguous UTF-16LE prefix.
    if (bytes.empty() || bytes == "\x{ff}\x{fe}") return std::wstring{};
    const auto bom = wxConvAuto::DetectBOM(bytes.data(), bytes.size());
    if (bom == wxBOM_Unknown) return std::nullopt;
    if (bom != wxBOM_None) {
        size_t length = 0;
        wxConvAuto::GetBOMChars(bom, &length);
        if (bytes.size() == length) return std::wstring{};
    }
#ifdef __WXMSW__
    if (bom == wxBOM_None) return EncodingConversion::ToWide(wxConvLocal, bytes);
#endif
    return EncodingConversion::ToWide(wxConvAuto(wxFONTENCODING_SYSTEM), bytes);
}
} // namespace

std::optional<std::string> IniDocument::ReadBytes(const wxString& path) {
    wxFFile input(path, "rb");
    if (!input.IsOpened()) return std::nullopt;
    const auto length = input.Length();
    if (length < 0 || !std::in_range<size_t>(length)) return std::nullopt;
    std::string bytes(static_cast<size_t>(length), '\0');
    if (input.Read(bytes.data(), bytes.size()) != bytes.size() || input.Error() || !input.Close()) return std::nullopt;
    return bytes;
}

bool IniDocument::Load(const wxString& defaultText) {
    index_.reset();
    lines_.clear();
    wxString text = defaultText;
    if (wxFileExists(path_)) {
        const auto bytes = ReadBytes(path_);
        if (!bytes) return false;
        const auto decoded = DecodeIni(*bytes);
        if (!decoded || !IsValidIniText(*decoded)) return false;
        text = wxString(*decoded);
    }
    // Treat CR, LF and CRLF as line endings, including in mixed files.
    // Otherwise rewriting a key can remove the next CR-separated field.
    auto first = text.cbegin();
    const auto end = text.cend();
    while (first != end) {
        auto next = std::find_if(first, end, [](wxUniChar ch) { return ch == '\r' || ch == '\n'; });
        lines_.emplace_back(first, next);
        if (next == end) break;
        const auto separator = *next++;
        if (separator == '\r' && next != end && *next == '\n') ++next;
        first = next;
    }
    return true;
}

bool IniDocument::SectionLess::operator()(const wxString& left, const wxString& right) const {
    return CompareIniNames(left, right) < 0;
}

void IniDocument::IndexValues() const {
    if (index_) return;
    std::map<wxString, Fields, SectionLess> sections;
    Fields* fields = nullptr;
    for (auto line : lines_) {
        line.Trim().Trim(false);
        if (line.StartsWith("[")) {
            fields = line.EndsWith("]") ? &sections[line.Mid(1, line.size() - 2)] : nullptr;
        } else if (fields && line.Contains('=')) {
            fields->try_emplace(line.BeforeFirst('=').Trim().Trim(false), line.AfterFirst('='));
        }
    }
    index_ = std::move(sections);
}

std::optional<wxString> IniDocument::FindValue(const wxString& key, const wxString& sectionName,
                                               KeyCase keyCase) const {
    if (index_ && keyCase == KeyCase::Exact) {
        const auto section = index_->find(sectionName);
        if (section != index_->end()) {
            const auto field = section->second.find(key);
            if (field != section->second.end()) return field->second;
        }
        return std::nullopt;
    }
    bool section = false;
    for (auto line : lines_) {
        line.Trim().Trim(false);
        if (line.StartsWith("[")) {
            section = CompareIniNames(line, "[" + sectionName + "]") == 0;
        } else if (section && line.Contains('=')) {
            const auto name = line.BeforeFirst('=').Trim().Trim(false);
            if (keyCase == KeyCase::Exact ? name == key : CompareIniNames(name, key) == 0) return line.AfterFirst('=');
        }
    }
    return std::nullopt;
}

bool IniDocument::ReadBool(const wxString& key, bool fallback, const wxString& sectionName) const {
    if (auto value = FindValue(key, sectionName)) {
        value->Trim().Trim(false);
        // Original IniSectionParser::GetBoolImpl accepts a leading 0 or 1.
        if (value->StartsWith("0")) return false;
        if (value->StartsWith("1")) return true;
    }
    return fallback;
}

int IniDocument::ReadInt(const wxString& key, int fallback, const wxString& sectionName) const {
    const auto field = FindValue(key, sectionName);
    if (!field) return fallback;
    // Original CRTStrToInt accepts a decimal prefix (including a sign).
    const auto value = field->ToStdString(wxConvUTF8);
    char* end = nullptr;
    const long number = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str()) return fallback;
    return static_cast<int>(std::clamp(number, static_cast<long>(std::numeric_limits<int>::min()),
                                       static_cast<long>(std::numeric_limits<int>::max())));
}

void IniDocument::WriteBool(const wxString& key, bool value, bool defaultValue, const wxString& sectionName) {
    WriteInt(key, value, defaultValue, sectionName);
}

std::vector<wxString> IniDocument::ReadHistory(const wxString& sectionName, size_t capacity,
                                               bool preserveWhitespace) const {
    std::vector<wxString> history;
    const bool search = IsSearchHistory(sectionName);
    bool section = false;
    for (const auto& raw : lines_) {
        if (history.size() == capacity) break;
        wxString line = raw;
        line.Trim().Trim(false);
        if (line.StartsWith("[")) {
            section = CompareIniNames(line, "[" + sectionName + "]") == 0;
        } else if (section && !line.StartsWith(";") && !line.StartsWith("#") && line.Contains('=')) {
            wxString value = raw.AfterFirst('=');
            wxString trimmed = value;
            trimmed.Trim().Trim(false);
            if (trimmed.StartsWith("\"") && trimmed.EndsWith("\"") && trimmed.length() >= 2)
                value = trimmed.Mid(1, trimmed.length() - 2);
            else if (!preserveWhitespace)
                value = trimmed;
            if (search && line.BeforeFirst('=').Trim().EndsWith(MultilineSuffix)) value = DecodeHistoryLines(value);
            if (!value.empty()) history.push_back(value);
        }
    }
    return history;
}

void IniDocument::RemoveSections(const std::function<bool(const wxString&)>& matches) {
    index_.reset();
    bool section = false;
    std::erase_if(lines_, [&](const wxString& original) {
        const auto line = original.Strip(wxString::both);
        if (line.StartsWith("[")) section = line.EndsWith("]") && matches(line.Mid(1, line.size() - 2));
        return section;
    });
}

void IniDocument::ReplaceHistorySection(const wxString& sectionName, const std::vector<wxString>& history) {
    RemoveSections([&](const wxString& name) { return CompareIniNames(name, sectionName) == 0; });
    if (history.empty()) return;
    lines_.push_back("[" + sectionName + "]");
    const bool search = IsSearchHistory(sectionName);
    for (size_t index = 0; index < history.size(); ++index) {
        auto key = wxString::Format("%02zu", index + 1);
        auto value = history[index];
        if (search && value.find_first_of("\r\n") != wxString::npos) {
            key += MultilineSuffix;
            value.Replace("\\", "\\\\");
            value.Replace("\r", "\\r");
            value.Replace("\n", "\\n");
        }
        lines_.push_back(key + "=\"" + value + "\"");
    }
}

void IniDocument::WriteInt(const wxString& key, int value, int defaultValue, const wxString& sectionName) {
    WriteString(key, wxString::Format("%d", value), wxString::Format("%d", defaultValue), sectionName);
}

void IniDocument::WriteString(const wxString& key, const wxString& value, const wxString& defaultValue,
                              const wxString& sectionName, bool includeDefault) {
    const bool remove = value == defaultValue && !includeDefault;
    if (remove && index_ && !FindValue(key, sectionName)) return;
    index_.reset();
    const auto header = "[" + sectionName + "]";
    bool settings = false;
    size_t insertion = 0;
    size_t index = 0;
    // Nothing is removed before the first matching header, so its insertion
    // point stays valid while duplicate keys are compacted in one pass.
    std::erase_if(lines_, [&](const wxString& original) {
        ++index;
        const auto line = original.Strip(wxString::both);
        if (line.StartsWith("[")) {
            settings = CompareIniNames(line, header) == 0;
            if (settings && !insertion) insertion = index;
            return false;
        }
        return settings && line.Contains('=') && line.BeforeFirst('=').Trim().Trim(false) == key;
    });
    if (remove) return;
    if (!insertion) {
        lines_.push_back(header);
        insertion = lines_.size();
    }
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(insertion), key + "=" + value);
}

void IniDocument::WriteFields(std::span<const Field> fields) {
    struct Section {
        std::vector<const Field*> writes;
        std::set<wxString> keys;
    };
    std::map<wxString, Section, SectionLess> sections;
    std::vector<decltype(sections)::iterator> sectionOrder;
    for (const auto& field : fields) {
        const auto [section, added] = sections.try_emplace("[" + field.section + "]");
        if (added) sectionOrder.push_back(section);
        section->second.writes.push_back(&field);
    }

    std::vector<wxString> updated;
    updated.reserve(lines_.size() + fields.size() + sections.size());
    const auto writeFields = [&](Section& section) {
        // WriteString inserts each new value immediately after the first header.
        for (const auto* field : section.writes | std::views::reverse) {
            if (section.keys.insert(field->key).second) updated.push_back(field->key + "=" + field->value);
        }
        section.writes.clear();
    };
    Section* current = nullptr;
    for (const auto& original : lines_) {
        const auto line = original.Strip(wxString::both);
        if (line.StartsWith("[")) {
            updated.push_back(original);
            const auto section = sections.find(line);
            current = section == sections.end() ? nullptr : &section->second;
            if (current) writeFields(*current);
        } else if (!current || !line.Contains('=') ||
                   !current->keys.contains(line.BeforeFirst('=').Trim().Trim(false))) {
            updated.push_back(original);
        }
    }
    for (const auto section : sectionOrder) {
        if (!section->second.writes.empty()) {
            updated.push_back(section->first);
            writeFields(section->second);
        }
    }
    lines_ = std::move(updated);
    index_.reset();
}

wxString IniDocument::ReadString(const wxString& key, const wxString& fallback, const wxString& sectionName) const {
    auto value = FindValue(key, sectionName);
    if (!value) return fallback;
    value->Trim().Trim(false);
    if (value->StartsWith("\"") && value->EndsWith("\"") && value->length() >= 2)
        value = value->Mid(1, value->length() - 2);
    return value->empty() ? fallback : *value;
}

bool IniDocument::Update(const std::function<void()>& edit) {
    IniDirectoryUpdate update(path_);
    return Update(update, [&] {
        edit();
        return true;
    });
}

bool IniDocument::Update(IniDirectoryUpdate& update, const std::function<bool()>& edit) {
    if (!update) return false;
    auto previous = std::move(lines_);
    // Callers still read this snapshot after a failed load, edit or commit.
    const auto restore = [&] {
        lines_ = std::move(previous);
        index_.reset();
    };
    try {
        if (update.Load(*this) && edit() && update.Commit(*this)) return true;
    } catch (...) {
        restore();
        throw;
    }
    restore();
    return false;
}

std::vector<wxString> IniDocument::SectionNames() const {
    std::vector<wxString> names;
    for (auto line : lines_) {
        line = line.Strip(wxString::both);
        if (line.StartsWith("[") && line.EndsWith("]")) names.push_back(line.Mid(1, line.length() - 2));
    }
    return names;
}
