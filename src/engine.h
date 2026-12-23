#pragma once
// Tables, MVCC transactions, time travel and the change stream.
//
// Rows are never overwritten. Each change adds a version that points to the
// previous one, and a version is visible only once its transaction has committed.
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "btree.h"
#include "parser.h"
#include "storage.h"

namespace codeydb {

constexpr uint32_t M_PAGE_COUNT = 24;  // offset on the meta page

std::string JsonString(const std::string& s);  // quoted and escaped

// Order-preserving mapping of a signed integer key onto the unsigned B+Tree key space
uint64_t EncodeKey(const std::string& text);

struct Version {
    uint64_t xid = 0;
    uint64_t prev = 0;  // row id of the previous version, 0 if none
    bool deleted = false;
    std::vector<std::string> values;  // INT columns are stored as decimal text
};

// Decoding of stored data, shared with the state snapshot. Throws DbError if damaged.
std::string HeapRecord(const char* page, uint32_t slot);
Version DecodeVersion(uint64_t rid, const std::string& record);

struct QueryResult {
    std::vector<std::string> columns;            // empty for statements without rows
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> lines;              // free-form output (TAIL, EXPLAIN, inspection)
    std::string message;
    uint64_t rows_affected = 0;
};

struct EngineOptions : StorageOptions {
    uint32_t max_keys = NODE_CAPACITY;  // lowered by tests to force deep trees
};

class Engine {
public:
    explicit Engine(const std::string& dir, const EngineOptions& options = {});

    QueryResult Execute(const Statement& statement);
    QueryResult Execute(const std::string& sql);  // runs all statements, returns the last result
    QueryResult Inspect(const std::string& command);  // ".pages", ".wal", ...
    void Checkpoint();
    // Everything inside every layer as JSON, for the explorer. Does not disturb the cache.
    std::string StateJson(const std::string& table);

    bool InTransaction() const { return explicit_txn_; }
    uint64_t LastCommit() const { return last_seq_; }

private:
    struct Table {
        uint32_t id = 0;
        uint32_t root = 0;
        std::vector<ColumnDef> columns;
    };
    struct Change {
        uint32_t table;
        uint64_t key;
        uint64_t rid;
    };

    EngineOptions options_;
    Storage storage_;
    std::map<std::string, Table> tables_;
    std::unordered_map<uint64_t, uint64_t> committed_;  // xid -> commit number
    uint64_t last_seq_ = 0;

    bool explicit_txn_ = false;
    uint64_t xid_ = 0;  // current transaction, 0 until it first writes
    std::vector<Change> changes_;
    bool poisoned_ = false;
    uint64_t versions_read_ = 0;

    // Meta page fields
    uint64_t Meta(uint32_t at);
    void SetMeta(uint32_t at, uint64_t value);
    uint32_t AllocatePage();

    template <typename Fn> void Mutate(Fn fn);
    void Initialize();
    void LoadCatalog();
    void LoadCommits();

    BPlusTree Tree(uint32_t root) { return BPlusTree(storage_, root, options_.max_keys); }
    uint64_t HeapInsert(const std::string& record);
    std::string HeapRead(uint64_t rid);
    Version ReadVersion(uint64_t rid, size_t columns);
    std::optional<Version> Visible(uint64_t head, size_t columns, std::optional<uint64_t> as_of);

    Table& Find(const std::string& name);
    void Commit();
    void EndTransaction();

    QueryResult CreateTable(const Statement& s);
    QueryResult Insert(const Statement& s);
    QueryResult Modify(const Statement& s);
    QueryResult Select(const Statement& s);
    QueryResult History(const Statement& s);
    QueryResult Tail(const Statement& s);
    void WriteRow(Table& table, uint64_t key, const Version& version);
};

} // namespace codeydb
