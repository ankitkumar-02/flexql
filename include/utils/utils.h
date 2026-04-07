#ifndef UTILS_H
#define UTILS_H

#include <string>
#include <vector>

/* Format a result set into the standard output format:
 *   COL = value\n
 *   COL = value\n
 *   \n
 *   OK: N row(s) returned\n
 */
std::string formatResultSet(
    const std::vector<std::string> &col_names,
    const std::vector<std::vector<std::string>> &rows
);

/* Compare two string values using operator op.
 * Tries numeric comparison first, falls back to string comparison. */
bool compareValues(const std::string &a, const std::string &op, const std::string &b);

#endif /* UTILS_H */
