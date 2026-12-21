#pragma once

#include <wx/string.h>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

class IniDirectoryUpdate;

// One file's original INI representation. Reads and updates preserve unrelated
// lines, while saving retains the established UTF-16LE/BOM/CRLF format.
class IniDocument final {
public:
    explicit IniDocument(const wxString& path) : path_(path) {}
    const wxString& Path() const { return path_; }
    static std::optional<std::string> ReadBytes(const wxString& path);
    // A missing file starts with defaultText; a read failure leaves no lines.
    bool Load(const wxString& defaultText = {});
    // Bulk readers can index the current snapshot. Mutations discard the index.
    void IndexValues() const;
    bool Update(const std::function<void()>& edit);
    // A failed read, edit or commit restores the previous in-memory snapshot.
    bool Update(IniDirectoryUpdate& update, const std::function<bool()>& edit);
    std::vector<wxString> SectionNames() const;
    void RemoveSections(const std::function<bool(const wxString&)>& matches);
    enum class KeyCase { Exact, Insensitive };
    std::optional<wxString> FindValue(const wxString& key, const wxString& sectionName,
                                      KeyCase keyCase = KeyCase::Exact) const;
    bool ReadBool(const wxString& key, bool fallback, const wxString& sectionName = "Settings") const;
    int ReadInt(const wxString& key, int fallback, const wxString& sectionName = "Settings") const;
    wxString ReadString(const wxString& key, const wxString& fallback, const wxString& sectionName = "Settings") const;
    // Writes replace matching keys in every matching section. A default value
    // removes the stored field unless includeDefault is set; other values,
    // including an explicit empty string, are retained.
    void WriteBool(const wxString& key, bool value, bool defaultValue, const wxString& sectionName = "Settings");
    void WriteInt(const wxString& key, int value, int defaultValue, const wxString& sectionName = "Settings");
    void WriteString(const wxString& key, const wxString& value, const wxString& defaultValue,
                     const wxString& sectionName = "Settings", bool includeDefault = false);
    struct Field {
        wxString section;
        wxString key;
        wxString value;
    };
    // Equivalent to successive explicit writes, including empty values and insertion order.
    void WriteFields(std::span<const Field> fields);
    std::vector<wxString> ReadHistory(const wxString& sectionName, size_t capacity,
                                      bool preserveWhitespace = false) const;
    void ReplaceHistorySection(const wxString& sectionName, const std::vector<wxString>& history);

private:
    friend class IniDirectoryUpdate;
    struct SectionLess {
        bool operator()(const wxString& left, const wxString& right) const;
    };
    using Fields = std::map<wxString, wxString>;
    mutable std::optional<std::map<wxString, Fields, SectionLess>> index_;
    wxString path_;
    std::vector<wxString> lines_;
};
