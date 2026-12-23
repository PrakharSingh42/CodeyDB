#include <algorithm>
#include <fstream>
#include <map>
#include <random>
#include "test.h"

using namespace codeydb;

TEST(BTreeDeepSplitsWithTinyPool) {
    TempDir dir;
    EngineOptions options = TestOptions(8);
    options.max_keys = 4;
    std::vector<int> keys(600);
    for (int i = 0; i < 600; i++) keys[i] = i - 300;
    std::shuffle(keys.begin(), keys.end(), std::mt19937(7));
    {
        Engine db(dir.path, options);
        db.Execute("CREATE TABLE t (id INT, v TEXT)");
        for (int k : keys) db.Execute("INSERT INTO t VALUES (" + std::to_string(k) + ", 'v')");
        CHECK(db.Inspect(".buffer").lines[0] == "frames:    8 of 8");
    }
    Engine db(dir.path, options);
    auto rows = db.Execute("SELECT * FROM t").rows;
    CHECK(rows.size() == 600);
    for (int i = 0; i < 600; i++) CHECK(rows[i][0] == std::to_string(i - 300));
    CHECK(db.Execute("SELECT * FROM t WHERE id = 299").rows.size() == 1);
}

TEST(RandomOperationsMatchModel) {
    TempDir dir;
    std::mt19937 random(42);
    std::map<int, std::string> model;
    auto db = std::make_unique<Engine>(dir.path, TestOptions());
    db->Execute("CREATE TABLE t (id INT, v TEXT)");
    for (int step = 0; step < 3000; step++) {
        std::map<int, std::string> next = model;
        bool txn = random() % 5 == 0, rollback = txn && random() % 2 == 0;
        if (txn) db->Execute("BEGIN");
        for (int i = 0, n = txn ? 1 + random() % 8 : 1; i < n; i++) {
            int k = random() % 100;
            std::string key = std::to_string(k), value = std::string(random() % 200, 'a' + k % 26);
            if (!next.count(k)) {
                db->Execute("INSERT INTO t VALUES (" + key + ", '" + value + "')");
                next[k] = value;
            } else if (random() % 3 == 0) {
                db->Execute("DELETE FROM t WHERE id = " + key);
                next.erase(k);
            } else {
                db->Execute("UPDATE t SET v = '" + value + "' WHERE id = " + key);
                next[k] = value;
            }
        }
        if (txn) db->Execute(rollback ? "ROLLBACK" : "COMMIT");
        if (!rollback) model = next;
        if (step % 500 == 499) {
            db.reset();  // restart without a checkpoint
            db = std::make_unique<Engine>(dir.path, TestOptions());
        }
    }
    Rows expected;
    for (const auto& [k, v] : model) expected.push_back({std::to_string(k), v});
    CHECK(db->Execute("SELECT * FROM t").rows == expected);
}

// Kill the process at every write in turn. After recovery the database must hold
// every acknowledged commit, plus at most the one that was in flight.
static void CrashEverywhere(uint64_t checkpoint_bytes) {
    EngineOptions options = TestOptions(8);
    options.max_keys = 4;  // splits, so single statements touch several pages
    options.checkpoint_bytes = checkpoint_bytes;
    const std::vector<std::vector<std::string>> steps = [] {
        std::vector<std::vector<std::string>> s;
        for (int i = 0; i < 25; i++) s.push_back({"INSERT INTO t VALUES (" + std::to_string(i) + ", 'new')"});
        s.push_back({"UPDATE t SET v = 'changed' WHERE id = 3"});
        s.push_back({"BEGIN", "DELETE FROM t WHERE id = 4", "INSERT INTO t VALUES (100, 'txn')",
                     "UPDATE t SET v = 'txn' WHERE id = 5", "COMMIT"});
        s.push_back({"BEGIN", "DELETE FROM t WHERE id = 6", "ROLLBACK"});
        s.push_back({"DELETE FROM t WHERE id = 7"});
        return s;
    }();

    std::vector<Rows> states;  // state after each step, from a run without crashes
    {
        TempDir dir;
        Engine db(dir.path, options);
        db.Execute("CREATE TABLE t (id INT, v TEXT)");
        states.push_back({});
        for (const auto& step : steps) {
            for (const auto& sql : step) db.Execute(sql);
            states.push_back(db.Execute("SELECT * FROM t").rows);
        }
    }

    for (long budget = 0;; budget++) {
        TempDir dir;
        size_t acknowledged = 0;
        bool crashed = false;
        {
            std::unique_ptr<Engine> db;
            try {
                db = std::make_unique<Engine>(dir.path, options);
                db->Execute("CREATE TABLE t (id INT, v TEXT)");
                FaultInjector::writes_left = budget;
                for (const auto& step : steps) {
                    for (const auto& sql : step) db->Execute(sql);
                    acknowledged++;
                }
                db->Checkpoint();
            } catch (const SimulatedCrash&) {
                crashed = true;
            }
        }
        FaultInjector::writes_left = -1;

        // Crash once more during recovery itself, then recover for real
        FaultInjector::writes_left = budget % 4;
        try {
            Engine db(dir.path, options);
        } catch (const SimulatedCrash&) {
        }
        FaultInjector::writes_left = -1;

        Engine db(dir.path, options);
        Rows got = db.Execute("SELECT * FROM t").rows;
        bool ok = got == states[acknowledged] ||
                  (acknowledged + 1 < states.size() && got == states[acknowledged + 1]);
        if (!ok) throw std::runtime_error("wrong data after crash at write " + std::to_string(budget));
        db.Execute("INSERT INTO t VALUES (500, 'after')");  // still usable
        if (!crashed) break;
    }
}

TEST(CrashAtEveryWrite) { CrashEverywhere(64 * 1024 * 1024); }
TEST(CrashAtEveryWriteWithCheckpoints) { CrashEverywhere(6000); }

TEST(TornLogTailIsDiscarded) {
    TempDir dir;
    {
        Engine db(dir.path, TestOptions(64));
        db.Execute("CREATE TABLE t (id INT)");
        db.Execute("INSERT INTO t VALUES (1)");
    }
    std::ofstream(dir.path + "/codey.wal", std::ios::app | std::ios::binary) << "half a record";
    Engine db(dir.path, TestOptions(64));
    CHECK((db.Execute("SELECT * FROM t").rows == Rows{{"1"}}));
}

TEST(CheckpointEmptiesLog) {
    TempDir dir;
    Engine db(dir.path, TestOptions(64));
    db.Execute("CREATE TABLE t (id INT)");
    db.Execute("INSERT INTO t VALUES (1)");
    CHECK(!db.Inspect(".wal").rows.empty());
    db.Inspect(".checkpoint");
    CHECK(db.Inspect(".wal").rows.empty());
    db.Execute("INSERT INTO t VALUES (2)");
    CHECK(db.Execute("SELECT * FROM t").rows.size() == 2);
}

TEST(SecondProcessIsLockedOut) {
    TempDir dir;
    Engine db(dir.path, TestOptions());
    CHECK_ERROR(Engine(dir.path, TestOptions()));
}
