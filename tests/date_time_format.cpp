#include "editor/date_time.h"
#include <wx/init.h>
#include <cstdio>
#include <print>
#include <cstdlib>
#include <string_view>

int main(int argc, char** argv) {
    wxInitializer initialize;
    if (!initialize) return 1;
    // 2024-01-02 03:04:05.1234567Z; local UTC-8 rolls into the previous day.
    constexpr uint64_t ticks = 17041646451234567;
    const auto check = [](DateTimeInsertion command, uint64_t value, std::string_view expected,
                          const wxString& format = {}) {
        std::tm local{};
        local.tm_year = 124;
        local.tm_mon = 0;
        local.tm_mday = 1;
        local.tm_wday = 1;
        local.tm_hour = 19;
        local.tm_min = 4;
        local.tm_sec = 5;
        const auto actual = FormatDateTimeInsertion(command, {value, local}, format);
        if (actual == wxString::FromUTF8(expected.data(), expected.size())) return true;
        std::println(stderr, "Expected <{}>, got <{}>", expected.substr(0, expected.find('\0')),
                     actual.utf8_str().data());
        return false;
    };
    bool ok = check(DateTimeInsertion::LocalDate, ticks, "2024-01-01");
    ok &= check(DateTimeInsertion::LocalDateTime, ticks, "2024-01-01 19:04:05");
    ok &= check(DateTimeInsertion::UtcDateTime, ticks, "2024-01-02T03:04:05Z");
    ok &= check(DateTimeInsertion::UnixSeconds, ticks, "1704164645");
    ok &= check(DateTimeInsertion::UnixMilliseconds, ticks, "1704164645123");
    ok &= check(DateTimeInsertion::UnixMicroseconds, ticks, "1704164645123456");
    ok &= check(DateTimeInsertion::UnixNanoseconds, ticks, "1704164645123456700");
    ok &= check(DateTimeInsertion::Short, ticks, "日期 2024年01月01日 19:04:05",
                wxString::FromUTF8("日期 %Y年%m月%d日 %H:%M:%S"));
    const std::string_view fixture = argc > 1 ? argv[1] : "";
    if (fixture == "--persian") {
        ok &= check(DateTimeInsertion::Long, ticks, "۱۹:۰۴ \u202bدوشنبه ۰۱ ژانویه ۲۴\u202c");
    } else if (fixture == "--tibetan") {
        for (const auto command : {DateTimeInsertion::Short, DateTimeInsertion::Long})
            ok &= check(command, ticks, "ཆུ་ཚོད19སྐར་མ04 སྤྱི་ལོ24ཟླ01ཚེས01");
    } else if (fixture == "--norwegian") {
        ok &= check(DateTimeInsertion::Long, ticks, "kl. 19.04 +0000 ma. 01. jan. 2024");
    } else if (fixture == "--italian") {
        ok &= check(DateTimeInsertion::Long, ticks, "19:04 lun 1 gen 2024");
    } else if (fixture == "--croatian") {
        ok &= check(DateTimeInsertion::Long, ticks, "19:04 ponedjeljak, 01. siječnja 2024.");
    } else if (fixture == "--czech") {
        ok &= check(DateTimeInsertion::Long, ticks, "19:04 po\u00a01.\u00a0ledna\u00a02024");
    } else if (fixture == "--iso-date") {
        ok &= check(DateTimeInsertion::Long, ticks, "19:04 2024-01-01");
    } else if (fixture == "--chinese") {
        ok &= check(DateTimeInsertion::Short, ticks, "19时04分 2024年01月01日");
        ok &= check(DateTimeInsertion::Long, ticks, "19时04分 2024年01月01日 星期一");
        ok &= check(DateTimeInsertion::Long, ticks, "星期一 一月", "%A %B");
    } else {
        ok &= check(DateTimeInsertion::Long, ticks, "Monday 1", "%A %w");
#ifndef __WXMSW__
        ok &= check(DateTimeInsertion::Short, ticks, "19:04 01/01/24");
        ok &= check(DateTimeInsertion::Long, ticks, "19:04 Mon Jan  1 2024");
#endif
    }
    ok &= check(DateTimeInsertion::UtcDateTime, 0, "1970-01-01T00:00:00Z");
#ifdef __WXMSW__
    static bool called = false;
    const _invalid_parameter_handler observer = [](const wchar_t*, const wchar_t*, const wchar_t*, unsigned,
                                                   uintptr_t) { called = true; };
    const auto previous = _set_thread_local_invalid_parameter_handler(observer);
    ok &= check(DateTimeInsertion::Short, ticks, "", "%Q");
    ok &= check(DateTimeInsertion::Long, ticks, "", "%");
    const auto restored = _set_thread_local_invalid_parameter_handler(previous);
    if (called || restored != observer) {
        std::fputs("Invalid time formats must be contained without changing the caller's CRT handler.\n", stderr);
        ok = false;
    }
#endif
    if (ok) std::puts("PASS: pinned insertion formats, local rollover, Unicode templates and 100ns precision");
    return ok ? 0 : 1;
}
