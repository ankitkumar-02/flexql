#ifndef QUERY_H
#define QUERY_H

#include <string>

/*
 * Main query entry point.
 * Takes any SQL string, executes it, returns result as a string.
 * On error, returns a string starting with "ERROR: "
 */
std::string executeSQL(const std::string &sql);

#endif /* QUERY_H */
