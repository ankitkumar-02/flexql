#ifndef PARSER_H
#define PARSER_H

#include <string>
#include <vector>

/* Types of SQL statements we support */
enum SqlType {
    SQL_CREATE_TABLE,
    SQL_INSERT,
    SQL_SELECT,
    SQL_UNKNOWN
};

/* A parsed WHERE clause condition */
struct WhereClause {
    bool        active = false;
    std::string col;
    std::string op;
    std::string val;
};

/* Utility functions used by the parser and query engine */

/* Convert string to uppercase */
std::string toUpper(const std::string &s);

/* Trim whitespace from both ends */
std::string trim(const std::string &s);

/* Remove surrounding quotes from a value */
std::string unquote(const std::string &s);

/* Split string by delimiter, respecting quoted strings */
std::vector<std::string> splitRespectingQuotes(const std::string &s, char delim);

/* Parse a WHERE expression like "col = value" or "col > 5" */
WhereClause parseWhereExpr(const std::string &expr);

/* Detect which SQL type this statement is */
SqlType detectSqlType(const std::string &sql);

#endif /* PARSER_H */
