# FlexQL - A Flexible SQL-like Database Driver

## Folder Structure

```text
flexql/
+-- bin/                        <- compiled .exe files
+-- build/                      <- intermediate build files
+-- include/                    <- all headers
|   +-- common/flexql.h         <- public API
|   +-- network/network.h
|   +-- parser/parser.h
|   +-- query/query.h
|   +-- storage/storage.h
|   +-- index/index.h
|   +-- cache/cache.h
|   +-- expiration/expiration.h
|   +-- concurrency/concurrency.h
|   +-- utils/utils.h
+-- src/                        <- source files
|   +-- client/client.cpp       <- REPL terminal
|   +-- client/flexql.cpp       <- client API implementation
|   +-- server/server.cpp       <- TCP server
|   +-- network/network.cpp
|   +-- parser/parser.cpp
|   +-- query/query.cpp         <- SQL execution engine
|   +-- storage/storage.cpp
|   +-- index/index.cpp
|   +-- cache/cache.cpp
|   +-- expiration/expiration.cpp
+-- tests/                      <- smoke tests
|   +-- api_smoke.cpp           <- API + SQL subset correctness
|   +-- concurrency_smoke.cpp   <- multi-client concurrency validation
|   +-- benchmark_flexql.cpp    <- benchmark + SQL subset checks
+-- scripts/benchmark.ps1       <- automatic benchmark launcher
+-- data/                       <- runtime data/logs
+-- compile.bat                 <- build script
+-- README.md                   <- this file
```

## How to Compile (Windows, Visual Studio)

1. Open **Developer Command Prompt for VS** (search in Start menu).
2. Navigate to this folder:
   ```text
   cd C:\path\to\flexql
   ```
3. Run the build script:
   ```text
   compile.bat
   ```
4. On success you will see:
   - `bin\flexql-server.exe`
   - `bin\flexql-client.exe`
   - `bin\api-smoke.exe`
   - `bin\concurrency-smoke.exe`
   - `bin\benchmark-flexql.exe`

## How to Run

**Terminal 1 - Start the server:**

```text
bin\flexql-server.exe
```

**Terminal 2 - Start the client:**

```text
bin\flexql-client.exe 127.0.0.1 9000
```

## Automatic Benchmark And Test Run

If you want screenshot-style automatic output with insert progress and unit-test results, run:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\benchmark.ps1 -Rows 10000000
powershell -ExecutionPolicy Bypass -File scripts\benchmark.ps1 -Rows 10000000 -BatchSize 50000
```

This command:

- starts the FlexQL server automatically
- runs the benchmark and SQL subset checks
- prints progress and PASS/FAIL lines in the terminal
- saves the same output to `data\benchmark-results.txt`

## Full PDF Feature Verification

Run all feature checks (API behavior, multi-client concurrency, benchmark + SQL subset):

```powershell
powershell -ExecutionPolicy Bypass -File scripts\verify_pdf_features.ps1 -BenchmarkRows 10000000
```

## Direct Benchmark Runner Usage

`benchmark_flexql.cpp` supports:

```text
bin\benchmark-flexql.exe [rows|--unit-test] [host] [port] [batch_size]
```

Examples:

```powershell
bin\benchmark-flexql.exe 10000000
bin\benchmark-flexql.exe --unit-test
bin\benchmark-flexql.exe 500000 127.0.0.1 9100
bin\benchmark-flexql.exe 10000000 127.0.0.1 9100 100000
```

## Supported SQL Commands

### CREATE TABLE

```sql
CREATE TABLE STUDENT(ID INT PRIMARY KEY NOT NULL, NAME VARCHAR(50) NOT NULL);
```

### INSERT

```sql
INSERT INTO STUDENT VALUES(1,'Alice');
```

### INSERT with expiry (row disappears after N seconds)

```sql
INSERT INTO STUDENT VALUES(3,'Temp') EXPIRY 60;
```

### SELECT all columns

```sql
SELECT * FROM STUDENT;
```

### SELECT specific columns

```sql
SELECT NAME FROM STUDENT;
```

### SELECT with WHERE

```sql
SELECT * FROM STUDENT WHERE ID = 1;
SELECT * FROM STUDENT WHERE NAME = 'Alice';
```

### INNER JOIN (implemented as cross join per spec)

```sql
SELECT * FROM STUDENT INNER JOIN COURSE ON STUDENT.ID = COURSE.STUDENT_ID;
```

### Exit

```text
.exit
```

## Design Decisions

### Storage

- **Row-major format**: each table stores a `vector<Row>`, where each `Row`
  contains a `vector<string>` of column values.
- Row-major is ideal for `INSERT` and full-row `SELECT` operations.

### Indexing

- **Hash map (`unordered_map`)** on the primary key column.
- Provides average-case `O(1)` lookup for `WHERE pk = value`.

### Caching

- **LRU (Least Recently Used)** cache with 1000-entry capacity.
- Cache is populated after every `SELECT`.
- Cache is invalidated per table after every `INSERT`.
- Results are still computed from the DB path for consistency.

### Expiration Timestamps

- Every row has an `expiry` field (Unix timestamp, `0` means never expires).
- Set via `EXPIRY <seconds>` suffix on `INSERT`.
- Expired rows are skipped during `SELECT` automatically.

### Multithreading

- Server accepts multiple simultaneous clients (thread-per-connection).
- Per-table mutexes plus a global table registry mutex protect shared state.

### INNER JOIN

- Implemented as a nested-loop cross join as specified.
- All rowA x rowB combinations are generated and filtered.
