#pragma once

#include <clocale>
#include <string>

// Turkish distinguishes dotted and dotless I. On hosts without this locale
// the same ASCII cases still run with the process's original character rules.
class TurkishCtype {
public:
    TurkishCtype() {
#ifdef _WIN32
        std::setlocale(LC_CTYPE, "Turkish_Turkey.1254");
#else
        std::setlocale(LC_CTYPE, "tr_TR.UTF-8");
#endif
    }
    ~TurkishCtype() { std::setlocale(LC_CTYPE, previous_.c_str()); }

private:
    const std::string previous_ = std::setlocale(LC_CTYPE, nullptr);
};
