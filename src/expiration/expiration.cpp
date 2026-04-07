#include "../../include/expiration/expiration.h"
#include "../../include/parser/parser.h"
#include <cctype>
#include <ctime>
#include <string>

static bool equalsAtIgnoreCase(const std::string &text, size_t start, const char *keyword) {
    for (size_t i = 0; keyword[i] != '\0'; i++) {
        if (start + i >= text.size()) return false;
        if (std::toupper((unsigned char)text[start + i]) != keyword[i]) return false;
    }
    return true;
}

time_t parseAndStripExpiry(std::string &sql_inout) {
    /* Fast-path parser for trailing EXPIRY <seconds> without copying large SQL strings. */
    size_t tail = sql_inout.find_last_not_of(" \t\r\n;");
    if (tail == std::string::npos) return 0;

    if (!std::isdigit((unsigned char)sql_inout[tail])) return 0;

    size_t num_start = tail;
    while (num_start > 0 && std::isdigit((unsigned char)sql_inout[num_start - 1])) {
        num_start--;
    }

    size_t kw_end = (num_start == 0)
                  ? std::string::npos
                  : sql_inout.find_last_not_of(" \t\r\n", num_start - 1);
    if (kw_end == std::string::npos || kw_end + 1 < 6) return 0;

    size_t expiry_pos = kw_end + 1 - 6;
    if (!equalsAtIgnoreCase(sql_inout, expiry_pos, "EXPIRY")) return 0;
    if (expiry_pos > 0 && !std::isspace((unsigned char)sql_inout[expiry_pos - 1])) return 0;

    time_t seconds = 0;
    try {
        seconds = (time_t)std::stoll(sql_inout.substr(num_start, tail - num_start + 1));
    } catch (...) {
        return 0;
    }
    if (seconds <= 0) return 0;

    sql_inout = trim(sql_inout.substr(0, expiry_pos));
    if (!sql_inout.empty() && sql_inout.back() != ';') {
        sql_inout += ";";
    }

    return time(nullptr) + seconds;
}
