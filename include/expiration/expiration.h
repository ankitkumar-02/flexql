#ifndef EXPIRATION_H
#define EXPIRATION_H

#include <ctime>
#include <string>

/*
 * Row Expiration Support
 *
 * Each row can have an expiry timestamp.
 * expiry == 0  -> row never expires
 * expiry  > 0  -> row expires at that unix timestamp
 *
 * INSERT syntax with expiry:
 *   INSERT INTO table VALUES (...) EXPIRY 300;
 *   (300 = seconds from now until expiry)
 */

/* Returns true if the row has expired */
inline bool isExpired(time_t expiry) {
    if (expiry == 0) return false;
    return expiry < time(nullptr);
}

/* Parse EXPIRY from end of INSERT SQL.
 * Returns 0 if no EXPIRY clause found.
 * Returns unix timestamp if found.
 * Also strips the EXPIRY clause from sql_inout. */
time_t parseAndStripExpiry(std::string &sql_inout);

#endif /* EXPIRATION_H */
