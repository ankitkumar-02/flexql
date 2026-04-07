#include "../../include/index/index.h"

void index_insert(Table *tbl, const std::string &pk_value, size_t row_pos) {
    if (!tbl) return;
    tbl->pk_index[pk_value] = row_pos;
}

int index_lookup(Table *tbl, const std::string &pk_value) {
    if (!tbl) return -1;
    auto it = tbl->pk_index.find(pk_value);
    if (it == tbl->pk_index.end()) return -1;
    return (int)it->second;
}

void index_remove(Table *tbl, const std::string &pk_value) {
    if (!tbl) return;
    tbl->pk_index.erase(pk_value);
}
