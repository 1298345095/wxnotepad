#include "editor/date_time.h"
#include "editor/editor_control.h"
#include <array>
#include <chrono>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <cstdlib>
#include <string_view>
#ifdef __WXMSW__
#include <windows.h>
#else
#include <langinfo.h>
#include <locale.h>
#endif

// Copyright (c) Notepad4 contributors; see licenses/Notepad4.txt.
namespace {
constexpr uint64_t TicksPerSecond = 10'000'000;
constexpr uint64_t TicksPerMillisecond = TicksPerSecond / std::milli::den;
constexpr uint64_t TicksPerMicrosecond = TicksPerSecond / std::micro::den;
constexpr uint64_t NanosecondsPerTick = std::nano::den / TicksPerSecond;
using UnixTick = std::chrono::duration<uint64_t, std::ratio<1, TicksPerSecond>>;
#ifdef __WXMSW__
constexpr uint64_t WindowsToUnixEpochTicks = UINT64_C(116444736000000000);
class TimestampFormatHandler final {
public:
    TimestampFormatHandler()
        : previous_(_set_thread_local_invalid_parameter_handler(
              [](const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {})) {}
    ~TimestampFormatHandler() { _set_thread_local_invalid_parameter_handler(previous_); }
    TimestampFormatHandler(const TimestampFormatHandler&) = delete;
    TimestampFormatHandler& operator=(const TimestampFormatHandler&) = delete;

private:
    _invalid_parameter_handler previous_;
};
#endif

#ifndef __WXMSW__
void RemoveTimeSeparator(std::wstring& date) {
    // Keep date punctuation such as the year-ending period in Croatian.
    if (date.ends_with(L"%dT") || date.ends_with(L"%FT")) date.pop_back();
    while (!date.empty() && std::wcschr(L" \t\u00a0,\u060c:/-", date.back()))
        date.pop_back();
}

std::wstring LongDateFormat(std::wstring_view format, std::wstring_view clock) {
    std::wstring date;
    bool time = false;
    for (size_t index = 0; index < format.size();) {
        // Match the whole clock first so literal prefixes such as Norwegian "kl." move with it.
        if (!clock.empty() && format.substr(index).starts_with(clock)) {
            RemoveTimeSeparator(date);
            time = true;
            index += clock.size();
            continue;
        }
        const size_t start = index++;
        if (format[start] == L'%' && index < format.size()) {
            // Some ISO date/time patterns use a colon in the UTC offset (%:z).
            if (format.substr(index).starts_with(L":z")) ++index;
            if ((format[index] == L'E' || format[index] == L'O') && index + 1 < format.size()) ++index;
            const auto specifier = format[index++];
            if (std::wcschr(L"HIklMpPrRsSTXzZ", specifier)) {
                RemoveTimeSeparator(date);
                time = true;
                continue;
            }
            if (time && !date.empty()) date += L' ';
            time = false;
        }
        if (!time) date.append(format, start, index - start);
    }
    // Persian and Iranian Azerbaijani wrap the entire pattern in a
    // right-to-left embedding. Its terminator belongs to the date too.
    if (time && date.starts_with(L'\u202b') && format.ends_with(L'\u202c')) date += L'\u202c';
    return date;
}

// POSIX locales expose a time pattern including seconds. Retain its hour cycle,
// minute separators and AM/PM marker while removing the seconds field.
size_t RemoveSeconds(std::wstring& format, size_t index, wchar_t specifier, locale_t locale) {
    const size_t start = index - 1;
    const size_t end = index + (specifier == L'S' ? 1 : 2);
    // The separator immediately before seconds belongs to that field.
    size_t separator = start;
    // Tibetan and Dzongkha put the unit before the number.
    constexpr std::wstring_view secondsPrefix = L"སྐར་ཆ";
    if (std::wstring_view(format).substr(0, start).ends_with(secondsPrefix)) separator -= secondsPrefix.size();
    while (separator && format[separator - 1] != L'%' && !iswalnum_l(format[separator - 1], locale))
        --separator;
    format.erase(separator, end - separator);
    // Drop locale suffixes such as the Chinese seconds character.
    const size_t next = format.find(L'%', separator);
    const size_t literalEnd = next == std::wstring::npos ? format.size() : next;
    const auto literal = format.substr(separator, literalEnd - separator);
    if (literal.find_first_not_of(L" \t") != std::wstring::npos)
        format.replace(separator, literal.size(), next == std::wstring::npos ? L"" : L" ");
    return separator;
}

std::wstring MinuteFormat(std::wstring format, locale_t locale) {
    for (size_t index = 0; index + 1 < format.size(); ++index) {
        if (format[index] != L'%') continue;
        const wchar_t specifier = format[++index];
        if (specifier == L'%') continue;
        if (specifier == L'r') {
            const auto expanded = wxString::FromUTF8(nl_langinfo_l(T_FMT_AMPM, locale)).ToStdWstring();
            format.replace(index - 1, 2, expanded.empty() ? L"%I:%M %p" : expanded);
            index -= 1;
        } else if (specifier == L'T' || specifier == L'X') {
            format.replace(index - 1, 2, L"%H:%M");
        } else if (specifier == L'S' || ((specifier == L'E' || specifier == L'O') && index + 1 < format.size() &&
                                         format[index + 1] == L'S')) {
            index = RemoveSeconds(format, index, specifier, locale);
        }
    }
    return format;
}
#endif

wxString LocalizedDateTime(const std::tm& time, bool shortDate, const wxString& format) {
    std::array<wchar_t, 256> output{};
#ifdef __WXMSW__
    if (!format.empty()) {
        // Custom insert and update formats share the thread-local CRT guard.
        const TimestampFormatHandler handler;
        if (!std::wcsftime(output.data(), output.size(), format.wc_str(), &time)) return {};
    } else {
        const SYSTEMTIME local{static_cast<WORD>(time.tm_year + 1900), static_cast<WORD>(time.tm_mon + 1),
                               static_cast<WORD>(time.tm_wday),        static_cast<WORD>(time.tm_mday),
                               static_cast<WORD>(time.tm_hour),        static_cast<WORD>(time.tm_min),
                               static_cast<WORD>(time.tm_sec),         0};
        std::array<wchar_t, 128> date{};
        std::array<wchar_t, 128> clock{};
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, shortDate ? DATE_SHORTDATE : DATE_LONGDATE, &local, nullptr,
                        date.data(), static_cast<int>(date.size()), nullptr);
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, clock.data(),
                        static_cast<int>(clock.size()));
        return wxString(clock.data()) + " " + date.data();
    }
#else
    locale_t locale = newlocale(LC_TIME_MASK | LC_CTYPE_MASK, "", nullptr);
    if (!locale) locale = newlocale(LC_TIME_MASK | LC_CTYPE_MASK, "C", nullptr);
    wxString pattern = format;
    if (pattern.empty()) {
        const auto clock = wxString::FromUTF8(nl_langinfo_l(T_FMT, locale)).ToStdWstring();
        const auto date = wxString::FromUTF8(nl_langinfo_l(shortDate ? D_FMT : D_T_FMT, locale)).ToStdWstring();
        pattern =
            wxString(MinuteFormat(clock, locale)) + " " + wxString(shortDate ? date : LongDateFormat(date, clock));
    }
    const auto length = wcsftime_l(output.data(), output.size(), pattern.wc_str(), &time, locale);
    freelocale(locale);
    if (!length) return {};
#endif
    return wxString(output.data());
}
} // namespace

DateTimeInsertionValue DateTimeInsertionClock() {
    DateTimeInsertionValue value{};
#ifdef __WXMSW__
    FILETIME time;
    GetSystemTimePreciseAsFileTime(&time);
    value.unixTicks =
        ((static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) - WindowsToUnixEpochTicks;
    SYSTEMTIME local;
    GetLocalTime(&local);
    value.local.tm_year = local.wYear - 1900;
    value.local.tm_mon = local.wMonth - 1;
    value.local.tm_mday = local.wDay;
    value.local.tm_wday = local.wDayOfWeek;
    value.local.tm_hour = local.wHour;
    value.local.tm_min = local.wMinute;
    value.local.tm_sec = local.wSecond;
    DYNAMIC_TIME_ZONE_INFORMATION zone;
    value.local.tm_isdst = static_cast<int>(GetDynamicTimeZoneInformation(&zone)) - 1;
    const auto date = std::chrono::year(local.wYear) / local.wMonth / local.wDay;
    value.local.tm_yday = static_cast<int>(
        (std::chrono::sys_days(date) - std::chrono::sys_days(std::chrono::year(local.wYear) / 1 / 1)).count());
#else
    value.unixTicks = std::chrono::duration_cast<UnixTick>(std::chrono::system_clock::now().time_since_epoch()).count();
    const auto seconds = static_cast<time_t>(value.unixTicks / TicksPerSecond);
    localtime_r(&seconds, &value.local);
#endif
    return value;
}

wxString FormatDateTimeInsertion(DateTimeInsertion command, const DateTimeInsertionValue& value,
                                 const wxString& format) {
    uint64_t timestamp = value.unixTicks;
    switch (command) {
        using enum DateTimeInsertion;
    case UnixSeconds:
        timestamp /= TicksPerSecond;
        break;
    case UnixMilliseconds:
        timestamp /= TicksPerMillisecond;
        break;
    case UnixMicroseconds:
        timestamp /= TicksPerMicrosecond;
        break;
    case UnixNanoseconds:
        timestamp *= NanosecondsPerTick;
        break;
    default:
        const auto seconds = static_cast<time_t>(value.unixTicks / TicksPerSecond);
        std::tm time = value.local;
#ifdef __WXMSW__
        if (command == UtcDateTime) gmtime_s(&time, &seconds);
#else
        if (command == UtcDateTime) gmtime_r(&seconds, &time);
#endif
        if (command == Short || command == Long) return LocalizedDateTime(time, command == Short, format);
        return wxString::Format(command == LocalDate     ? "%04d-%02d-%02d"
                                : command == UtcDateTime ? "%04d-%02d-%02dT%02d:%02d:%02dZ"
                                                         : "%04d-%02d-%02d %02d:%02d:%02d",
                                time.tm_year + 1900, time.tm_mon + 1, time.tm_mday, time.tm_hour, time.tm_min,
                                time.tm_sec);
    }
    return wxString::Format("%llu", static_cast<unsigned long long>(timestamp));
}

wxString FormatTimestampUpdate(const wxString& format) {
    return FormatDateTimeInsertion(DateTimeInsertion::Short, DateTimeInsertionClock(), format);
}

bool EditorControl::InsertDateTime(DateTimeInsertion command, const wxString& format) {
    const auto bytes = FormatDateTimeInsertion(command, DateTimeInsertionClock(), format).ToStdString(wxConvUTF8);
    if (bytes.empty()) return false;
    // Original Notepad4 calls SCI_REPLACESEL once, also for rectangles and multiple selections.
    Send(Scintilla::Message::ReplaceSel, 0, reinterpret_cast<intptr_t>(bytes.c_str()));
    return true;
}
