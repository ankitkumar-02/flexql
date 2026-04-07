# Performance Results

## Benchmark Setup

Local benchmark command used:

```powershell
.\scripts\benchmark.ps1 -Rows 10000000 -Port 9172 -BatchSize 50000
```

What the helper measures:

- Total batched insert time for a configurable number of rows
- Insert throughput (rows/sec)
- SQL subset checks after insertion benchmark

Notes:

- This is a local repo benchmark intended for development and submission support.
- The benchmark sends inserts in batches through the client REPL protocol.
- Official course grading should still rely on the provided benchmark/leaderboard script if one is supplied separately.

## Sample Results

Recorded on this workspace on April 7, 2026:

```text
Rows inserted: 10000000
Elapsed: 7931 ms
Throughput: 1260875 rows/sec
Unit Test Summary: 21/21 passed, 0 failed.
```

## Interpretation

- Insert performance benefits from append-only row-major storage and direct primary-index maintenance.
- SQL subset checks validate core query correctness after high-volume writes.
- Cache entries are populated after SELECT, but result reads intentionally continue to use the main database path.

## Scaling Guidance

To run the optimized 1 crore (10,000,000-row) benchmark:

```powershell
.\scripts\benchmark.ps1 -Rows 10000000
```
