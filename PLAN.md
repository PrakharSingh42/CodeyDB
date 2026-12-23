# CodeyDB plan

## Goal

A small database built the way real ones are, where you can **look inside every
layer**, rewind data and stream its changes.

It is for people learning database internals, and for people who want a local
source of change events to test a CDC consumer. It is not trying to replace SQLite.

## Architecture

    SQL parser -> executor -> transactions (MVCC)
                                  |
                    heap pages + B+Tree pages
                                  |
                            buffer pool  ---->  WAL  ---->  TAIL (change events)
                                  |              |
                              data file      recovery

| Part | Design |
|---|---|
| Pager | One data file of 4 KB pages, each with a checksum and `page_lsn` |
| Buffer pool | Fixed number of frames, pin counts, dirty flags, clock eviction |
| Heap | Slotted pages holding typed rows |
| B+Tree | The existing tree, moved onto the pager; key to newest row version |
| WAL | Redo only; a page is never written before the log entries that changed it |
| MVCC | Each version has `xmin`, `xmax` and a pointer to the previous version |
| Catalog | Stored in tables of its own, so it is logged and recovered like any data |

### Why the WAL can be redo only
An update never overwrites a row. It adds a new version. If a transaction aborts
or the process dies, its versions are simply never visible, so nothing has to be
undone. The cost is that the data file grows until old versions are cleaned up.

The same versions provide rollback, snapshot reads and time travel.

## Milestones

Each one ends with passing tests and a command that shows what was built.

| # | Build | Look inside with | Done when |
|---|---|---|---|
| 1 | SQL: `UPDATE`, typed columns, quoting, clear errors, `-c` | | A script can create, change and query a table |
| 2 | Pager and buffer pool; move the B+Tree onto them | `.pages`, `.buffer` | Tests pass with a pool of only 8 frames |
| 3 | Slotted heap pages, typed row format, catalog tables | `.page 7` | Rows of different sizes survive restart |
| 4 | WAL and recovery: LSNs, checksums, `fsync` on commit, full page image on first change after a checkpoint | `.wal` | Killing the process at any write point loses no committed change |
| 5 | Transactions: `BEGIN`, `COMMIT`, `ROLLBACK`, MVCC visibility, one writer at a time | `.versions t 1` | Uncommitted and rolled back changes are never read |
| 6 | Checkpoints and WAL segments | `.checkpoint` | Recovery reads only the log since the last checkpoint |
| 7 | Time travel: `SELECT ... AS OF <lsn>`, `HISTORY` | | Results match snapshots taken at those points |
| 8 | Change stream: `TAIL t FROM <lsn>`, JSON with `before` and `after`, committed changes only, in commit order; example consumer into SQLite | | A consumer stopped halfway resumes to an identical copy |
| 9 | `EXPLAIN` with pages read and buffer hits; README demo; safer `dockerfile` | `EXPLAIN` | The demo runs from a fresh clone |

### Stretch, in rough order
- Vacuum: remove old versions, which limits how far back `AS OF` can go
- Secondary indexes
- Many readers alongside one writer (latches on buffer frames)
- Group commit, with a benchmark showing the difference
- Joins and a simple query planner

## Testing

- A fault-injecting file layer that stops or tears a write at a chosen point
- Random operations compared against an in-memory model, with restarts in between
- Sanitizers (address and undefined behaviour) on every test run

## Rules that keep it honest

- `TAIL` and `AS OF` need old WAL and old versions, so nothing is deleted until
  vacuum exists. Disk use grows without limit until then.
- One process and one writer. No network server.

## Decisions to make

1. **Name:** the repo says CodeyDB, the code says PrakharDB. This plan assumes CodeyDB.
2. **Old data:** the new format does not read existing `data/` folders. This plan
   assumes no migration is needed.

## Status

Milestones 1 to 9 are built. Where the build differs from the plan above:

- The log is redo only and each record covers one atomic operation.
- `TAIL` and `AS OF` read a commit list stored in the data file, not the WAL, so
  checkpoints can empty the log. It is one file, not segments.
- There is one session, so MVCC provides rollback, crash safety and history, not
  concurrent snapshot reads.

The stretch items are not built.
