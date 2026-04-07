# FlexQL Design Document

GitHub repository link: `[add repository URL here before submission]`

## 1. Overview

FlexQL is a simplified SQL-like database driver implemented entirely in C++. The system has two runtime components:

- A TCP server that receives SQL-like commands, parses them, executes them, and returns formatted results
- A client library plus REPL that uses the required public APIs: `flexql_open`, `flexql_close`, `flexql_exec`, and `flexql_free`

The implementation targets the assignment feature set:

- `CREATE TABLE`
- `INSERT`
- `SELECT *`
- `SELECT col1, col2`
- Single-condition `WHERE`
- `INNER JOIN ... ON ... [WHERE ...]`
- Primary-key indexing
- Query-result caching
- Row expiration timestamps

## 2. Architecture

### Client side

- `src/client/flexql.cpp` implements the required C/C++ API.
- `src/client/client.cpp` provides an interactive REPL.
- The client sends each SQL statement to the server using a length-prefixed TCP message.
- For `SELECT` queries, `flexql_exec` parses the returned row stream and invokes the callback once per row.

### Server side

- `src/server/server.cpp` listens on a TCP port and accepts multiple simultaneous clients.
- Each accepted socket is handled in a dedicated worker thread (thread-per-connection).
- Each incoming SQL string is dispatched to `executeSQL()` in `src/query/query.cpp`.
- Results are formatted into a text protocol and sent back to the client.

### Network protocol

- Each request and response is sent as:
  - 4-byte big-endian payload length
  - payload bytes
- This makes message boundaries explicit and keeps client/server parsing simple.

## 3. Data Storage Design

### Chosen layout: row-major

Each table stores:

- Table name
- Column definitions
- A `vector<Row>` containing all rows
- The primary-key index

Each row stores:

- `vector<string> values`
- `time_t expiry`

Row-major storage was chosen because:

- Inserts append naturally to the table
- Full-row `SELECT *` is straightforward
- The assignment focuses on correctness and feature coverage more than analytical columnar scans

## 4. Schema Representation

Each column is represented by:

- `name`
- `type`
- `primary_key`
- `not_null`

Supported types in the implementation:

- `DECIMAL`
- `VARCHAR`
- `INT` and `INTEGER` are accepted and mapped through the DECIMAL path

`DATETIME` is left unsupported because the assignment marks it as optional.

Schema enforcement done during `INSERT`:

- Column-count validation
- `NOT NULL` validation
- DECIMAL type validation
- Primary-key non-empty validation
- Primary-key uniqueness validation

## 5. Query Processing

### CREATE TABLE

- Parses the table name and column list
- Validates duplicate columns and unsupported types
- Stores schema metadata in memory
- Records the primary-key column index when present

### INSERT

- Parses `VALUES(...)`
- Parses optional `EXPIRY <seconds>`
- Validates row values against schema rules
- Appends the row to the table
- Updates the primary-key index
- Invalidates cache entries for the modified table

### SELECT with WHERE

- Supports `SELECT *` and projected column lists
- Supports exactly one condition in the `WHERE` clause
- Uses the primary-key index for equality predicates on the PK column
- Falls back to a full scan for all other cases

### INNER JOIN

- Implemented using a nested-loop cross-product algorithm
- The `ON` predicate is then applied to retain matching row pairs
- An optional single-condition `WHERE` clause is applied after the join pair is formed
- Supports `SELECT *` and projected column lists in joined queries

## 6. Primary Indexing

The primary-key index is an `unordered_map<string, size_t>` stored inside each table.

Why this design:

- Average-case `O(1)` lookup for equality conditions on the primary key
- Very simple to maintain on inserts
- Directly matches the assignment requirement for primary indexing

Current use:

- `SELECT ... WHERE pk = value` hits the index instead of scanning all rows

## 7. Caching Strategy

FlexQL uses an LRU cache keyed by the SQL string.

Design choices:

- Capacity: 1000 results
- Stored structure: query string -> formatted result text
- Invalidation: table-level invalidation after `INSERT`

Current behavior:

- Results are inserted into the cache after `SELECT`
- Reads still go to the main database path for consistency and to match the assignment note that cache lookup should not be used in the hot path

## 8. Expiration Handling

Rows may be inserted with:

```sql
INSERT INTO TABLE_NAME VALUES(...) EXPIRY 60;
```

Implementation details:

- `EXPIRY N` is converted to `time(nullptr) + N`
- `expiry == 0` means the row never expires
- Expired rows are skipped during all SELECT and JOIN paths
- Expired rows may remain in memory, but they are logically invisible to queries

## 9. Concurrency Design

The server supports concurrent clients using a thread-per-connection model.

Safety mechanisms:

- Global mutex for table-map metadata (`g_db.tables_mtx`)
- Per-table mutex for row/index read-write operations (`tbl->mtx`)

Reasoning:

- Accept-loop threading allows multiple clients to be served in parallel
- Per-table locking keeps operations on different tables independent
- Metadata locking is kept short (table lookup only), reducing global contention

## 10. Required API Behavior

### `flexql_open`

- Initializes Winsock
- Resolves the host/port
- Opens a TCP connection
- Returns an opaque `FlexQL*` handle

### `flexql_close`

- Sends `.exit`
- Closes the socket
- Cleans up Winsock
- Releases the handle

### `flexql_exec`

- Sends SQL to the server
- Receives the formatted result
- Returns `FLEXQL_ERROR` and an allocated error string when execution fails
- Invokes the callback once per result row for SELECT output
- Stops callback processing early if the callback returns `1`

### `flexql_free`

- Frees memory allocated by the API for error messages

## 11. Build and Execution Instructions

### Visual Studio

```bat
compile.bat
```

### Run

Terminal 1:

```powershell
bin\flexql-server.exe
```

Terminal 2:

```powershell
bin\flexql-client.exe 127.0.0.1 9000
```

## 12. Performance Evaluation Plan

The repo includes `scripts\benchmark.ps1` for local benchmarking.

It measures:

- Total time to insert a configurable number of rows
- End-to-end throughput (rows per second)
- SQL subset correctness checks after benchmark insertions

The benchmark helper is intended for local measurement and smoke testing. Official course evaluation should still use the provided grading/benchmark script if one is supplied separately.

## 13. Limitations and Assumptions

- Tables exist only in memory for the lifetime of the server process
- `DATETIME` is not implemented
- Only one `WHERE` condition is supported
- Join predicates are limited to equality
- Expired rows remain in memory until process exit (logical expiration only)
