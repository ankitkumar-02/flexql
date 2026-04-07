#ifndef INDEX_H
#define INDEX_H

#include "../storage/storage.h"
#include <string>

/*
 * Primary Key Index
 * Uses an unordered_map (hash map) stored inside Table.
 * O(1) average lookup for WHERE col = value on PK column.
 */

/* Add a new entry to the table's primary key index */
void index_insert(Table *tbl, const std::string &pk_value, size_t row_pos);

/* Look up a row position by primary key value. Returns -1 if not found. */
int index_lookup(Table *tbl, const std::string &pk_value);

/* Remove a key from the index (for expired rows cleanup) */
void index_remove(Table *tbl, const std::string &pk_value);

#endif /* INDEX_H */
