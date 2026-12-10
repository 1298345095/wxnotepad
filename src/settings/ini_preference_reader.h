#pragma once

#include "settings/ini_document.h"
#include <type_traits>

template <typename Group> struct IniPreferenceReader {
    const IniDocument& document;
    Group& values;
    const Group& defaults;

    template <typename T>
    void operator()(const char* key, T Group::* member, const wxString& section = "Settings") const {
        if constexpr (std::is_same_v<T, bool>)
            values.*member = document.ReadBool(key, defaults.*member, section);
        else if constexpr (std::is_same_v<T, wxString>)
            values.*member = document.ReadString(key, defaults.*member, section);
        else
            values.*member = static_cast<T>(document.ReadInt(key, static_cast<int>(defaults.*member), section));
    }
};
