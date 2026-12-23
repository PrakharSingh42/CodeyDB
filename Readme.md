# CodeyDB

A small database built the way real ones are, where you can look inside every
layer, rewind data and stream its changes. Written in C++17 with no dependencies.

It is for learning database internals and for testing change data capture (CDC)
consumers. It is not a replacement for SQLite.

## Build

Needs CMake 3.10+, a C++17 compiler, and Linux or macOS.

```bash
cmake -S . -B build
cmake --build build
./build/test_runner
./build/codeydb            # or: ./build/codeydb --data mydir -c "SQL"
```

## Explorer

See the engine work in a browser: the B+Tree splitting, the buffer pool, the
log, row version chains and a time travel slider.

```bash
python3 explorer/server.py      # then open http://127.0.0.1:8321
```

Press "Load sample data", then "Insert a row" a few times, then "Crash and
recover". It uses small settings (8 cached pages, 4 keys per node) so that splits
and evictions are easy to see. It listens on your machine only.

## Two-minute demo

```sql
CREATE TABLE users (id INT, name TEXT);
INSERT INTO users VALUES (1, 'Asha');
INSERT INTO users VALUES (2, 'Ravi');

BEGIN;
UPDATE users SET name = 'Asha K' WHERE id = 1;
DELETE FROM users WHERE id = 2;
COMMIT;

SELECT * FROM users;                -- now
SELECT * FROM users AS OF 2;        -- before the transaction
HISTORY users WHERE id = 1;         -- every version of a row
TAIL users FROM 2;                  -- what changed, as JSON
EXPLAIN SELECT * FROM users WHERE id = 1;

.versions users 1
.wal
.pages
```

**Crash it:** kill the process (`kill -9`) at any moment and start it again.
Every commit that reported success is still there, and unfinished transactions
are invisible.

**Replicate it:**

```bash
./examples/sync_to_sqlite.py users mirror.sqlite --data data
```

## How it works

    SQL parser -> engine (MVCC transactions)
                       |
          heap pages + B+Tree pages
                       |
                  buffer pool ----> write-ahead log ----> recovery
                       |
                   data file

| File | Contents |
|---|---|
| `src/storage.cpp` | 4 KB pages with checksums, clock buffer pool, WAL, recovery, checkpoints |
| `src/btree.cpp` | B+Tree index from primary key to newest row version |
| `src/engine.cpp` | Slotted heap pages, catalog, transactions, `AS OF`, `TAIL` |
| `src/parser.cpp` | SQL |
| `src/inspect.cpp` | The dot commands |
| `src/state.cpp`, `explorer/` | The web explorer |

- **Atomic changes.** All pages changed by one operation go into one log record,
  so a B+Tree split is never half applied.
- **Redo only.** Rows are never overwritten. An update adds a version, and a
  version is visible only if its transaction committed, so nothing needs undoing.
- **Commit numbers.** Each committed write transaction gets the next number.
  `AS OF n` and `TAIL ... FROM n` use it.
- **Change stream.** Each commit stores the list of rows it changed, so `TAIL`
  does not depend on the log, which is emptied at every checkpoint.

## Limits

- One process and one writer at a time. There are no concurrent readers.
- The primary key is the first column and must be `INT`. `UPDATE` and `DELETE`
  work by primary key only.
- A row must fit in one page (about 4000 bytes).
- No joins, secondary indexes, `DROP TABLE` or `ALTER TABLE`.
- Old versions are never removed, so the data file only grows.
- Startup reads the list of all commits, so it slows as history grows.
- Data folders from version 1 are not read.
