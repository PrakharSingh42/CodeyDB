#!/usr/bin/env python3
"""Mirror one CodeyDB table into SQLite using the TAIL change stream.

The last applied commit number is saved in the same SQLite transaction as the
data, so the script can be stopped at any point and run again safely.
"""
import argparse
import itertools
import json
import sqlite3
import subprocess
import sys


def codeydb(args, command):
    result = subprocess.run([args.binary, "--data", args.data, "-c", command],
                            capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(result.stderr.strip())
    return result.stdout.splitlines()


def table_columns(args):
    for line in codeydb(args, ".tables"):
        name, _, columns = line.partition(" | ")
        if name == args.table:
            return [tuple(c.split()) for c in columns.split(", ")]
    sys.exit(f"Table not found: {args.table}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("table")
    parser.add_argument("sqlite_file")
    parser.add_argument("--binary", default="./build/codeydb")
    parser.add_argument("--data", default="data")
    parser.add_argument("--limit", type=int, help="apply at most this many commits")
    args = parser.parse_args()

    columns = table_columns(args)
    types = {"INT": "INTEGER", "TEXT": "TEXT"}
    definition = ", ".join(f'"{name}" {types[kind]}' for name, kind in columns)
    key = columns[0][0]

    db = sqlite3.connect(args.sqlite_file)
    db.execute(f'CREATE TABLE IF NOT EXISTS "{args.table}" ({definition}, PRIMARY KEY ("{key}"))')
    db.execute("CREATE TABLE IF NOT EXISTS _codeydb_offset (name TEXT PRIMARY KEY, seq INTEGER)")
    row = db.execute("SELECT seq FROM _codeydb_offset WHERE name = ?", (args.table,)).fetchone()
    last = row[0] if row else 0

    events = [json.loads(line) for line in codeydb(args, f"TAIL {args.table} FROM {last}")]
    commits = itertools.groupby(events, key=lambda e: e["seq"])
    applied = 0
    for seq, group in itertools.islice(commits, args.limit):
        with db:  # one SQLite transaction per CodeyDB commit
            for event in group:
                if event["op"] == "delete":
                    db.execute(f'DELETE FROM "{args.table}" WHERE "{key}" = ?', (event["before"][key],))
                else:
                    values = [event["after"][name] for name, _ in columns]
                    marks = ", ".join("?" * len(values))
                    db.execute(f'INSERT OR REPLACE INTO "{args.table}" VALUES ({marks})', values)
                applied += 1
            db.execute("INSERT OR REPLACE INTO _codeydb_offset VALUES (?, ?)", (args.table, seq))
            last = seq
    print(f"applied {applied} change(s), now at commit {last}")


if __name__ == "__main__":
    main()
