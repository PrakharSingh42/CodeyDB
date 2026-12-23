// Dot commands that show what is inside each layer
#include <sstream>
#include "common.h"
#include "engine.h"

namespace codeydb {

namespace {
const char* TypeName(char type) {
    switch (static_cast<PageType>(type)) {
        case PageType::META: return "meta";
        case PageType::LEAF: return "btree-leaf";
        case PageType::INTERNAL: return "btree-internal";
        case PageType::HEAP: return "heap";
        default: return "free";
    }
}
} // namespace

QueryResult Engine::Inspect(const std::string& command) {
    std::istringstream in(command);
    std::string name;
    in >> name;
    QueryResult result;

    if (name == ".tables") {
        result.columns = {"table", "columns"};
        for (const auto& [table, meta] : tables_) {
            std::string columns;
            for (const auto& c : meta.columns) columns += (columns.empty() ? "" : ", ") + c.name + " " + c.type;
            result.rows.push_back({table, columns});
        }
    } else if (name == ".pages") {
        result.columns = {"page", "type", "lsn"};
        for (uint32_t id = 0; id < Meta(M_PAGE_COUNT); id++) {
            PageRef page = storage_.Read(id);
            result.rows.push_back({std::to_string(id), TypeName(page->data[PAGE_TYPE_AT]),
                                   std::to_string(Load<uint64_t>(page->data.data() + PAGE_LSN_AT))});
        }
    } else if (name == ".page") {
        uint64_t id = 0;
        if (!(in >> id) || id >= Meta(M_PAGE_COUNT)) throw DbError("Usage: .page <existing page number>");
        PageRef page = storage_.Read(static_cast<uint32_t>(id));
        const char* p = page->data.data();
        PageType type = static_cast<PageType>(p[PAGE_TYPE_AT]);
        result.lines.push_back(std::string("type: ") + TypeName(p[PAGE_TYPE_AT]));
        result.lines.push_back("lsn:  " + std::to_string(Load<uint64_t>(p + PAGE_LSN_AT)));
        if (type == PageType::HEAP) {
            uint16_t count = Load<uint16_t>(p + 16);
            result.lines.push_back("slots: " + std::to_string(count) + ", free bytes: " +
                                   std::to_string(Load<uint16_t>(p + 18) - 20 - count * 4));
            for (uint16_t i = 0; i < count && i < (PAGE_SIZE - 20) / 4; i++) {
                result.lines.push_back("  slot " + std::to_string(i) + " at " +
                                       std::to_string(Load<uint16_t>(p + 20 + i * 4)) + ", " +
                                       std::to_string(Load<uint16_t>(p + 22 + i * 4)) + " bytes");
            }
        } else if (type == PageType::LEAF || type == PageType::INTERNAL) {
            uint16_t count = Load<uint16_t>(p + 16);
            result.lines.push_back("keys: " + std::to_string(count));
            result.lines.push_back((type == PageType::LEAF ? "next leaf: " : "leftmost child: ") +
                                   std::to_string(Load<uint64_t>(p + 24)));
        }
    } else if (name == ".buffer") {
        BufferStats s = storage_.Stats();
        result.lines = {"frames:    " + std::to_string(s.cached) + " of " + std::to_string(s.capacity),
                        "dirty:     " + std::to_string(s.dirty),
                        "hits:      " + std::to_string(s.hits),
                        "misses:    " + std::to_string(s.misses),
                        "evictions: " + std::to_string(s.evictions),
                        "writes:    " + std::to_string(s.writes)};
    } else if (name == ".wal") {
        result.columns = {"lsn", "bytes", "pages (* = full image)"};
        for (const WalEntry& e : storage_.LogEntries()) {
            std::string pages;
            for (const auto& [id, full] : e.pages) pages += std::to_string(id) + (full ? "* " : " ");
            result.rows.push_back({std::to_string(e.lsn), std::to_string(e.bytes), pages});
        }
    } else if (name == ".versions") {
        std::string table, key;
        if (!(in >> table >> key)) throw DbError("Usage: .versions <table> <primary key>");
        Table& t = Find(table);
        result.columns = {"page:slot", "txn", "state", "deleted", "values"};
        auto head = Tree(t.root).Find(EncodeKey(key));
        for (uint64_t rid = head.value_or(0); rid != 0;) {
            Version v = ReadVersion(rid, t.columns.size());
            auto commit = committed_.find(v.xid);
            std::string state = commit != committed_.end() ? "commit " + std::to_string(commit->second)
                                : v.xid == xid_           ? "uncommitted"
                                                          : "aborted";
            std::string values;
            for (const auto& value : v.values) values += (values.empty() ? "" : ", ") + value;
            result.rows.push_back({std::to_string(rid >> 16) + ":" + std::to_string(rid & 0xFFFF),
                                   std::to_string(v.xid), state, v.deleted ? "yes" : "no", values});
            rid = v.prev;
        }
    } else if (name == ".checkpoint") {
        Checkpoint();
        result.message = "Checkpoint complete";
    } else if (name == ".help") {
        result.lines = {
            "CREATE TABLE t (id INT, name TEXT);      first column is the primary key",
            "INSERT INTO t VALUES (1, 'a');",
            "SELECT * FROM t [WHERE col = v] [AS OF n];",
            "UPDATE t SET col = v WHERE id = n;",
            "DELETE FROM t WHERE id = n;",
            "BEGIN;  COMMIT;  ROLLBACK;",
            "HISTORY t WHERE id = n;                  every version of a row",
            "TAIL t [FROM n];                         changes after commit n, as JSON",
            "EXPLAIN SELECT ...;",
            ".tables  .pages  .page N  .buffer  .wal  .versions t key  .checkpoint  .help",
            "EXIT;"};
    } else {
        throw DbError("Unknown command: " + name + " (try .help)");
    }
    return result;
}

} // namespace codeydb
