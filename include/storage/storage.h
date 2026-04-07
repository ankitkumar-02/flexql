#ifndef STORAGE_H
#define STORAGE_H

#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <ctime>

/* Supported column types. INT is mapped to DECIMAL internally. */
enum ColumnType {
    TYPE_DECIMAL,   /* handles INT and DECIMAL/FLOAT */
    TYPE_VARCHAR    /* TEXT, VARCHAR, CHAR */
};

/* One column definition */
struct ColumnDef {
    std::string name;
    ColumnType  type;
    bool        primary_key;
    bool        not_null;
};

/* One row of data */
struct Row {
    std::vector<std::string> values;
    time_t expiry;  /* 0 = never expires, else unix timestamp */
};

/* One table */
struct Table {
    std::string            name;
    std::vector<ColumnDef> columns;
    std::vector<Row>       rows;
    int                    pk_col;   /* index of primary key column, -1 if none */

    /* Primary key index: pk_value -> position in rows[] */
    std::unordered_map<std::string, size_t> pk_index;

    std::mutex mtx; /* per-table mutex for thread safety */

    Table() : pk_col(-1) {}
};

/* The entire database */
struct Database {
    std::unordered_map<std::string, Table *> tables;
    std::mutex tables_mtx;

    Database()  {}
    ~Database() { for (auto &p : tables) delete p.second; }
};

/* Global database instance (defined in storage.cpp) */
extern Database g_db;

#endif /* STORAGE_H */
