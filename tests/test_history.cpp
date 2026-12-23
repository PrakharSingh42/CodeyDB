#include "test.h"

using namespace codeydb;

TEST(TransactionsCommitAndRollback) {
    TempDir dir;
    {
        Engine db(dir.path, TestOptions());
        db.Execute("CREATE TABLE t (id INT, v TEXT); INSERT INTO t VALUES (1, 'a')");
        db.Execute("BEGIN; UPDATE t SET v = 'b' WHERE id = 1; INSERT INTO t VALUES (2, 'x')");
        CHECK(db.Execute("SELECT * FROM t").rows.size() == 2);          // sees its own writes
        CHECK(db.Execute("SELECT * FROM t AS OF 9").rows.size() == 1);  // history is committed only
        CHECK(db.Execute("TAIL t FROM 1").lines.empty());
        db.Execute("ROLLBACK");
        CHECK((db.Execute("SELECT * FROM t").rows == Rows{{"1", "a"}}));
        db.Execute("BEGIN; INSERT INTO t VALUES (3, 'never committed')");
        CHECK_ERROR(db.Execute("BEGIN"));
        CHECK_ERROR(db.Execute("CREATE TABLE u (id INT)"));
    }
    Engine db(dir.path, TestOptions());
    CHECK((db.Execute("SELECT * FROM t").rows == Rows{{"1", "a"}}));
    db.Execute("INSERT INTO t VALUES (3, 'c')");  // a new transaction must not revive the old one
    CHECK((db.Execute("SELECT * FROM t").rows == Rows{{"1", "a"}, {"3", "c"}}));
    CHECK_ERROR(db.Execute("COMMIT"));
}

TEST(TimeTravelAndHistory) {
    TempDir dir;
    Engine db(dir.path, TestOptions());
    db.Execute("CREATE TABLE t (id INT, v TEXT)");
    std::vector<Rows> snapshots{{}};
    for (const char* sql : {"INSERT INTO t VALUES (1, 'a')", "INSERT INTO t VALUES (2, 'b')",
                            "UPDATE t SET v = 'c' WHERE id = 1", "DELETE FROM t WHERE id = 1",
                            "INSERT INTO t VALUES (1, 'd')"}) {
        db.Execute(sql);
        snapshots.push_back(db.Execute("SELECT * FROM t").rows);
    }
    for (size_t i = 0; i < snapshots.size(); i++) {
        CHECK(db.Execute("SELECT * FROM t AS OF " + std::to_string(i)).rows == snapshots[i]);
    }
    CHECK((db.Execute("HISTORY t WHERE id = 1").rows ==
           Rows{{"1", "insert", "1", "a"}, {"3", "update", "1", "c"},
                {"4", "delete", "1", "c"}, {"5", "insert", "1", "d"}}));
}

TEST(TailReportsNetChangesPerCommit) {
    TempDir dir;
    Engine db(dir.path, TestOptions());
    db.Execute("CREATE TABLE t (id INT, v TEXT); CREATE TABLE other (id INT)");
    db.Execute("INSERT INTO t VALUES (1, 'a\"b')");
    db.Execute("INSERT INTO other VALUES (9)");
    db.Execute("BEGIN; UPDATE t SET v = 'x' WHERE id = 1; UPDATE t SET v = 'y' WHERE id = 1;"
               "INSERT INTO t VALUES (2, 'gone'); DELETE FROM t WHERE id = 2; COMMIT");
    db.Execute("DELETE FROM t WHERE id = 1");

    auto events = db.Execute("TAIL t").lines;
    CHECK(events.size() == 3);
    CHECK(events[0].find("\"seq\":1,") != std::string::npos);
    CHECK(events[0].find("\"op\":\"insert\",\"before\":null,\"after\":{\"id\":1,\"v\":\"a\\\"b\"}") != std::string::npos);
    CHECK(events[1].find("\"op\":\"update\",\"before\":{\"id\":1,\"v\":\"a\\\"b\"},\"after\":{\"id\":1,\"v\":\"y\"}") != std::string::npos);
    CHECK(events[2].find("\"op\":\"delete\",\"before\":{\"id\":1,\"v\":\"y\"},\"after\":null") != std::string::npos);
    CHECK(db.Execute("TAIL t FROM 3").lines.size() == 1);
    CHECK(db.Execute("TAIL t FROM 4").lines.empty());
}

TEST(LargeTransactionSpansCommitChunks) {
    TempDir dir;
    {
        Engine db(dir.path, TestOptions());
        db.Execute("CREATE TABLE t (id INT); BEGIN");
        for (int i = 0; i < 700; i++) db.Execute("INSERT INTO t VALUES (" + std::to_string(i) + ")");
        db.Execute("COMMIT");
    }
    Engine db(dir.path, TestOptions());
    CHECK(db.Execute("TAIL t").lines.size() == 700);
    CHECK(db.Execute("SELECT * FROM t").rows.size() == 700);
}

TEST(ExplainAndInspect) {
    TempDir dir;
    Engine db(dir.path, TestOptions());
    db.Execute("CREATE TABLE t (id INT, v TEXT); INSERT INTO t VALUES (1, 'a')");
    CHECK(db.Execute("EXPLAIN SELECT * FROM t WHERE id = 1").lines[0].find("index") != std::string::npos);
    CHECK(db.Execute("EXPLAIN SELECT * FROM t WHERE v = 'a'").lines[0].find("full scan") != std::string::npos);
    for (const char* command : {".tables", ".pages", ".page 0", ".page 3", ".buffer", ".wal",
                                ".versions t 1", ".help"}) {
        auto r = db.Inspect(command);
        CHECK(!r.rows.empty() || !r.lines.empty());
    }
    CHECK_ERROR(db.Inspect(".page 999"));
    CHECK_ERROR(db.Inspect(".nope"));
}
