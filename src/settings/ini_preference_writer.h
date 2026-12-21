#pragma once

#include "settings/ini_document.h"
#include <type_traits>

// Multiple independent checkboxes can share one integer INI key. Apply
// local changes to the latest value read under the settings lock.
inline int MergePreferenceFlags(int current, int previous, int stored) {
    const int changed = current ^ previous;
    return (current & changed) | (stored & ~changed);
}

template <typename Group> struct IniPreferenceWriter {
    IniDocument& document;
    const Group& values;
    const Group& defaults;
    const Group* previous;
    const Group& stored;

    template <typename T>
    void operator()(const char* key, T Group::* member, const wxString& section = "Settings") const {
        // Preserve peer edits while retaining normalization and removal of explicitly stored defaults.
        if (previous && values.*member == previous->*member && values.*member != stored.*member) return;
        if constexpr (std::is_same_v<T, wxString>)
            document.WriteString(key, values.*member, defaults.*member, section);
        else
            document.WriteInt(key, static_cast<int>(values.*member), static_cast<int>(defaults.*member), section);
    }
};
