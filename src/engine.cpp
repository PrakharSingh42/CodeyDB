#include "engine.h"
#include <charconv>
#include <ctime>
#include "common.h"

namespace codeydb {

namespace {

constexpr uint32_t MAGIC = 0x59444F43;  // "CODY"
// Offsets of 64-bit fields on the meta page (page 0)
constexpr uint32_t M_MAGIC = 16, M_NEXT_XID = 32, M_LAST_SEQ = 40,
                   M_CATALOG = 48, M_COMMITS = 56, M_HEAP = 64, M_NEXT_TABLE = 72;
// Heap page: [16] u16 slot count, [18] u16 start of record data, [20] slots of (u16 at, u16 len)
constexpr uint32_t SLOTS_AT = 20;
constexpr uint32_t MAX_RECORD = PAGE_SIZE - SLOTS_AT - 4;
constexpr int CHUNK_BITS = 20;       // commit key = commit number << 20 | chunk
constexpr size_t CHUNK_CHANGES = 150;

int64_t ParseInt(const std::string& text) {
    int64_t n = 0;
    auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (text.empty() || ec != std::errc() || ptr != text.data() + text.size()) {
        throw DbError("Expected an integer, got '" + text + "'");
    }
    return n;
}

std::string Typed(const ColumnDef& column, const Literal& value) {
    return column.type == "INT" ? std::to_string(ParseInt(value.text)) : value.text;
}

void PutString(std::string& out, const std::string& s) {
    Append<uint32_t>(out, static_cast<uint32_t>(s.size()));
    out += s;
}

std::string JsonRow(const std::vector<ColumnDef>& columns, const std::vector<std::string>& values) {
    std::string out = "{";
    for (size_t i = 0; i < columns.size(); i++) {
        if (i) out += ",";
        out += JsonString(columns[i].name) + ":" + (columns[i].type == "INT" ? values[i] : JsonString(values[i]));
    }
    return out + "}";
}

size_t ColumnIndex(const std::vector<ColumnDef>& columns, const std::string& name) {
    for (size_t i = 0; i < columns.size(); i++) {
        if (columns[i].name == name) return i;
    }
    throw DbError("Unknown column: " + name);
}

} // namespace

std::string JsonString(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

uint64_t EncodeKey(const std::string& text) {
    return static_cast<uint64_t>(ParseInt(text)) ^ (1ULL << 63);
}

Engine::Engine(const std::string& dir, const EngineOptions& options)
    : options_(options), storage_(dir, options) {
    if (Meta(M_MAGIC) != MAGIC) {
        // Only an empty database may be initialised; never overwrite a damaged one
        Require(storage_.DataBytes() == 0);
        Initialize();
    }
    LoadCatalog();
    LoadCommits();
}

uint64_t Engine::Meta(uint32_t at) { return Load<uint64_t>(storage_.Read(0)->data.data() + at); }

void Engine::SetMeta(uint32_t at, uint64_t value) { Store<uint64_t>(storage_.Write(0) + at, value); }

uint32_t Engine::AllocatePage() {
    uint64_t id = Meta(M_PAGE_COUNT);
    SetMeta(M_PAGE_COUNT, id + 1);
    return static_cast<uint32_t>(id);
}

// Run fn as one atomic, logged change
template <typename Fn> void Engine::Mutate(Fn fn) {
    storage_.Begin();
    try {
        fn();
        storage_.Finish();
    } catch (const DbError&) {
        storage_.Cancel();
        throw;
    } catch (...) {
        poisoned_ = true;  // memory and disk may disagree: only recovery can fix that
        throw;
    }
}

void Engine::Initialize() {
    Mutate([&] {
        storage_.Write(0)[PAGE_TYPE_AT] = static_cast<char>(PageType::META);
        SetMeta(M_MAGIC, MAGIC);
        SetMeta(M_PAGE_COUNT, 3);
        SetMeta(M_NEXT_XID, 1);
        SetMeta(M_LAST_SEQ, 0);
        SetMeta(M_CATALOG, 1);
        SetMeta(M_COMMITS, 2);
        SetMeta(M_HEAP, 0);
        SetMeta(M_NEXT_TABLE, 1);
        BPlusTree::Init(storage_, 1);
        BPlusTree::Init(storage_, 2);
    });
    storage_.SyncLog();
}

uint64_t Engine::HeapInsert(const std::string& record) {
    if (record.size() > MAX_RECORD) throw DbError("Row is too large (limit is about 4000 bytes)");
    uint32_t page_id = static_cast<uint32_t>(Meta(M_HEAP));
    if (page_id != 0) {
        PageRef page = storage_.Read(page_id);
        uint16_t count = Load<uint16_t>(page->data.data() + 16);
        uint16_t data_start = Load<uint16_t>(page->data.data() + 18);
        if (SLOTS_AT + (count + 1u) * 4 + record.size() > data_start) page_id = 0;  // full
    }
    bool fresh = page_id == 0;
    if (fresh) {
        page_id = AllocatePage();
        SetMeta(M_HEAP, page_id);
    }
    char* p = storage_.Write(page_id);
    if (fresh) {
        p[PAGE_TYPE_AT] = static_cast<char>(PageType::HEAP);
        Store<uint16_t>(p + 16, 0);
        Store<uint16_t>(p + 18, PAGE_SIZE);
    }
    uint16_t slot = Load<uint16_t>(p + 16);
    uint16_t at = static_cast<uint16_t>(Load<uint16_t>(p + 18) - record.size());
    std::memcpy(p + at, record.data(), record.size());
    Store<uint16_t>(p + SLOTS_AT + slot * 4, at);
    Store<uint16_t>(p + SLOTS_AT + slot * 4 + 2, static_cast<uint16_t>(record.size()));
    Store<uint16_t>(p + 16, static_cast<uint16_t>(slot + 1));
    Store<uint16_t>(p + 18, at);
    return (static_cast<uint64_t>(page_id) << 16) | slot;
}

std::string Engine::HeapRead(uint64_t rid) {
    PageRef page = storage_.Read(static_cast<uint32_t>(rid >> 16));
    return HeapRecord(page->data.data(), rid & 0xFFFF);
}

std::string HeapRecord(const char* p, uint32_t slot) {
    Require(static_cast<PageType>(p[PAGE_TYPE_AT]) == PageType::HEAP);
    uint32_t count = Load<uint16_t>(p + 16);
    Require(count <= (PAGE_SIZE - SLOTS_AT) / 4 && slot < count);
    uint32_t at = Load<uint16_t>(p + SLOTS_AT + slot * 4);
    uint32_t length = Load<uint16_t>(p + SLOTS_AT + slot * 4 + 2);
    Require(at + length <= PAGE_SIZE);
    return std::string(p + at, length);
}

Version DecodeVersion(uint64_t rid, const std::string& record) {
    Cursor c(record);
    Version v;
    v.xid = c.Get<uint64_t>();
    v.prev = c.Get<uint64_t>();
    Require(v.prev < rid);  // versions only point back, so a chain cannot loop
    v.deleted = c.Get<uint8_t>() != 0;
    uint16_t count = c.Get<uint16_t>();
    for (uint16_t i = 0; i < count; i++) v.values.push_back(c.String());
    return v;
}

Version Engine::ReadVersion(uint64_t rid, size_t columns) {
    versions_read_++;
    Version v = DecodeVersion(rid, HeapRead(rid));
    Require(v.values.size() == columns);
    return v;
}

// The newest version in the chain that this reader may see. Deleted rows return nothing.
std::optional<Version> Engine::Visible(uint64_t head, size_t columns,
                                       std::optional<uint64_t> as_of) {
    for (uint64_t rid = head; rid != 0;) {
        Version v = ReadVersion(rid, columns);
        auto commit = committed_.find(v.xid);
        bool visible = commit != committed_.end() ? (!as_of || commit->second <= *as_of)
                                                  : (!as_of && xid_ != 0 && v.xid == xid_);
        if (visible) {
            if (v.deleted) return std::nullopt;
            return v;
        }
        rid = v.prev;
    }
    return std::nullopt;
}

// Append a new row version and point the index at it
void Engine::WriteRow(Table& table, uint64_t key, const Version& version) {
    uint64_t xid = xid_, rid = 0;
    Mutate([&] {
        if (xid == 0) {
            // Persisted with the first write, so an id is never reused after a crash
            xid = Meta(M_NEXT_XID);
            SetMeta(M_NEXT_XID, xid + 1);
        }
        std::string record;
        Append<uint64_t>(record, xid);
        Append<uint64_t>(record, version.prev);
        record.push_back(version.deleted ? 1 : 0);
        Append<uint16_t>(record, static_cast<uint16_t>(version.values.size()));
        for (const auto& value : version.values) PutString(record, value);
        rid = HeapInsert(record);
        Tree(table.root).Put(key, rid, [&] { return AllocatePage(); });
    });
    xid_ = xid;
    changes_.push_back({table.id, key, rid});
}

// One atomic log record makes the whole transaction visible
void Engine::Commit() {
    if (changes_.empty()) return;
    uint64_t seq = last_seq_ + 1;
    Mutate([&] {
        BPlusTree commits = Tree(static_cast<uint32_t>(Meta(M_COMMITS)));
        uint64_t now = static_cast<uint64_t>(std::time(nullptr));
        for (size_t first = 0, chunk = 0; first < changes_.size(); first += CHUNK_CHANGES, chunk++) {
            size_t n = std::min(CHUNK_CHANGES, changes_.size() - first);
            std::string record;
            Append<uint64_t>(record, xid_);
            Append<uint64_t>(record, now);
            Append<uint16_t>(record, static_cast<uint16_t>(n));
            for (size_t i = first; i < first + n; i++) {
                Append<uint32_t>(record, changes_[i].table);
                Append<uint64_t>(record, changes_[i].key);
                Append<uint64_t>(record, changes_[i].rid);
            }
            uint64_t rid = HeapInsert(record);
            commits.Put((seq << CHUNK_BITS) | chunk, rid, [&] { return AllocatePage(); });
        }
        SetMeta(M_LAST_SEQ, seq);
    });
    try {
        storage_.SyncLog();
    } catch (...) {
        poisoned_ = true;
        throw;
    }
    committed_[xid_] = seq;
    last_seq_ = seq;
}

void Engine::EndTransaction() {
    explicit_txn_ = false;
    xid_ = 0;
    changes_.clear();
}

void Engine::LoadCommits() {
    last_seq_ = Meta(M_LAST_SEQ);
    Tree(static_cast<uint32_t>(Meta(M_COMMITS))).Scan(0, [&](uint64_t key, uint64_t rid) {
        std::string record = HeapRead(rid);
        committed_[Cursor(record).Get<uint64_t>()] = key >> CHUNK_BITS;
        return true;
    });
}

void Engine::LoadCatalog() {
    tables_.clear();
    Tree(static_cast<uint32_t>(Meta(M_CATALOG))).Scan(0, [&](uint64_t id, uint64_t rid) {
        std::string record = HeapRead(rid);
        Cursor cursor(record);
        Table t;
        t.id = static_cast<uint32_t>(id);
        t.root = cursor.Get<uint32_t>();
        uint16_t count = cursor.Get<uint16_t>();
        std::string name = cursor.String();
        for (uint16_t i = 0; i < count; i++) {
            ColumnDef c;
            c.name = cursor.String();
            c.type = cursor.String();
            t.columns.push_back(c);
        }
        Require(!t.columns.empty());
        tables_[name] = t;
        return true;
    });
}

Engine::Table& Engine::Find(const std::string& name) {
    auto it = tables_.find(name);
    if (it == tables_.end()) throw DbError("Table not found: " + name);
    return it->second;
}

QueryResult Engine::CreateTable(const Statement& s) {
    if (explicit_txn_) throw DbError("CREATE TABLE is not allowed inside a transaction");
    if (tables_.count(s.table)) throw DbError("Table already exists: " + s.table);
    if (s.columns[0].type != "INT") throw DbError("The first column is the primary key and must be INT");
    for (size_t i = 0; i < s.columns.size(); i++) {
        if (ColumnIndex(s.columns, s.columns[i].name) != i) {
            throw DbError("Duplicate column: " + s.columns[i].name);
        }
    }
    Mutate([&] {
        uint64_t id = Meta(M_NEXT_TABLE);
        SetMeta(M_NEXT_TABLE, id + 1);
        uint32_t root = AllocatePage();
        BPlusTree::Init(storage_, root);
        std::string record;
        Append<uint32_t>(record, root);
        Append<uint16_t>(record, static_cast<uint16_t>(s.columns.size()));
        PutString(record, s.table);
        for (const auto& c : s.columns) {
            PutString(record, c.name);
            PutString(record, c.type);
        }
        uint64_t rid = HeapInsert(record);
        Tree(static_cast<uint32_t>(Meta(M_CATALOG))).Put(id, rid, [&] { return AllocatePage(); });
    });
    storage_.SyncLog();
    LoadCatalog();
    QueryResult result;
    result.message = "Table created";
    return result;
}

QueryResult Engine::Insert(const Statement& s) {
    Table& t = Find(s.table);
    if (s.values.size() != t.columns.size()) {
        throw DbError("Expected " + std::to_string(t.columns.size()) + " values, got " +
                      std::to_string(s.values.size()));
    }
    Version v;
    for (size_t i = 0; i < s.values.size(); i++) v.values.push_back(Typed(t.columns[i], s.values[i]));
    uint64_t key = EncodeKey(v.values[0]);
    auto head = Tree(t.root).Find(key);
    if (head && Visible(*head, t.columns.size(), std::nullopt)) throw DbError("Duplicate primary key: " + v.values[0]);
    v.prev = head.value_or(0);
    WriteRow(t, key, v);
    QueryResult result;
    result.rows_affected = 1;
    return result;
}

// UPDATE and DELETE, by primary key
QueryResult Engine::Modify(const Statement& s) {
    Table& t = Find(s.table);
    if (s.where->column != t.columns[0].name) {
        throw DbError("UPDATE and DELETE need WHERE on the primary key (" + t.columns[0].name + ")");
    }
    // Validate assignments even when no row matches
    std::vector<std::pair<size_t, std::string>> sets;
    for (const auto& [column, value] : s.assignments) {
        size_t i = ColumnIndex(t.columns, column);
        if (i == 0) throw DbError("The primary key cannot be updated");
        sets.push_back({i, Typed(t.columns[i], value)});
    }
    uint64_t key = EncodeKey(s.where->value.text);
    auto head = Tree(t.root).Find(key);
    QueryResult result;
    if (!head) return result;
    auto current = Visible(*head, t.columns.size(), std::nullopt);
    if (!current) return result;
    Version v = *current;
    v.prev = *head;
    v.deleted = s.command == Command::DELETE;
    for (const auto& [i, value] : sets) v.values[i] = value;
    WriteRow(t, key, v);
    result.rows_affected = 1;
    return result;
}

QueryResult Engine::Select(const Statement& s) {
    Table& t = Find(s.table);
    QueryResult result;
    for (const auto& c : t.columns) result.columns.push_back(c.name);

    size_t filter = 0;
    std::string wanted;
    if (s.where) {
        filter = ColumnIndex(t.columns, s.where->column);
        wanted = Typed(t.columns[filter], s.where->value);
    }

    BufferStats before = storage_.Stats();
    versions_read_ = 0;
    BPlusTree tree = Tree(t.root);
    bool by_key = s.where && filter == 0;
    if (by_key) {
        if (auto head = tree.Find(EncodeKey(wanted))) {
            if (auto v = Visible(*head, t.columns.size(), s.as_of)) result.rows.push_back(v->values);
        }
    } else {
        tree.Scan(0, [&](uint64_t, uint64_t head) {
            auto v = Visible(head, t.columns.size(), s.as_of);
            if (v && (!s.where || v->values[filter] == wanted)) result.rows.push_back(v->values);
            return true;
        });
    }

    if (s.explain) {
        BufferStats after = storage_.Stats();
        uint64_t hits = after.hits - before.hits, misses = after.misses - before.misses;
        result.lines = {
            std::string("plan:          ") + (by_key ? "B+Tree index lookup on " + t.columns[0].name
                                                     : "full scan in primary key order"),
            "rows returned: " + std::to_string(result.rows.size()),
            "versions read: " + std::to_string(versions_read_),
            "page accesses: " + std::to_string(hits + misses) + " (" + std::to_string(hits) +
                " from buffer pool, " + std::to_string(misses) + " from disk)"};
        result.columns.clear();
        result.rows.clear();
    }
    return result;
}

QueryResult Engine::History(const Statement& s) {
    Table& t = Find(s.table);
    if (s.where->column != t.columns[0].name) throw DbError("HISTORY needs WHERE on the primary key");
    QueryResult result;
    result.columns = {"commit", "op"};
    for (const auto& c : t.columns) result.columns.push_back(c.name);

    // Newest first, one entry per committed transaction
    std::vector<std::pair<uint64_t, Version>> versions;
    auto head = Tree(t.root).Find(EncodeKey(s.where->value.text));
    for (uint64_t rid = head.value_or(0); rid != 0;) {
        Version v = ReadVersion(rid, t.columns.size());
        auto commit = committed_.find(v.xid);
        if (commit != committed_.end() &&
            (versions.empty() || versions.back().first != commit->second)) {
            versions.push_back({commit->second, v});
        }
        rid = v.prev;
    }
    bool exists = false;
    for (auto it = versions.rbegin(); it != versions.rend(); ++it) {
        const auto& [seq, v] = *it;
        if (v.deleted && !exists) continue;  // created and deleted in one transaction
        std::vector<std::string> row{std::to_string(seq),
                                     v.deleted ? "delete" : exists ? "update" : "insert"};
        row.insert(row.end(), v.values.begin(), v.values.end());
        result.rows.push_back(row);
        exists = !v.deleted;
    }
    return result;
}

// Changes committed after commit `from`, one JSON event per changed row per commit
QueryResult Engine::Tail(const Statement& s) {
    Table& t = Find(s.table);
    QueryResult result;
    if (s.from >= last_seq_) return result;

    uint64_t seq = 0, ts = 0;
    std::vector<std::pair<uint64_t, uint64_t>> rows;  // key, final version, in first-change order
    std::unordered_map<uint64_t, size_t> index;

    auto flush = [&] {
        for (const auto& [key, rid] : rows) {
            Version after = ReadVersion(rid, t.columns.size());
            std::optional<Version> before = Visible(after.prev, t.columns.size(), seq - 1);
            if (!before && after.deleted) continue;
            const char* op = !before ? "insert" : after.deleted ? "delete" : "update";
            result.lines.push_back(
                "{\"seq\":" + std::to_string(seq) + ",\"ts\":" + std::to_string(ts) +
                ",\"table\":" + JsonString(s.table) + ",\"op\":\"" + op + "\",\"before\":" +
                (before ? JsonRow(t.columns, before->values) : "null") + ",\"after\":" +
                (after.deleted ? "null" : JsonRow(t.columns, after.values)) + "}");
        }
        rows.clear();
        index.clear();
    };

    Tree(static_cast<uint32_t>(Meta(M_COMMITS))).Scan((s.from + 1) << CHUNK_BITS,
        [&](uint64_t key, uint64_t rid) {
            if ((key >> CHUNK_BITS) != seq) {
                flush();
                seq = key >> CHUNK_BITS;
            }
            std::string record = HeapRead(rid);
            Cursor c(record);
            c.Get<uint64_t>();  // transaction id
            ts = c.Get<uint64_t>();
            uint16_t count = c.Get<uint16_t>();
            for (uint16_t i = 0; i < count; i++) {
                uint32_t table = c.Get<uint32_t>();
                uint64_t row = c.Get<uint64_t>(), version = c.Get<uint64_t>();
                if (table != t.id) continue;
                auto [it, added] = index.emplace(row, rows.size());
                if (added) rows.push_back({row, version});
                else rows[it->second].second = version;
            }
            return true;
        });
    flush();
    return result;
}

QueryResult Engine::Execute(const Statement& s) {
    if (poisoned_) throw DbError("A write failed; restart so recovery can run");
    QueryResult result;
    switch (s.command) {
        case Command::BEGIN:
            if (explicit_txn_) throw DbError("Already in a transaction");
            explicit_txn_ = true;
            result.message = "Transaction started";
            return result;
        case Command::COMMIT:
            if (!explicit_txn_) throw DbError("No transaction to commit");
            Commit();
            result.message = changes_.empty() ? "Nothing to commit"
                                              : "Committed (commit " + std::to_string(last_seq_) + ")";
            EndTransaction();
            break;
        case Command::ROLLBACK:
            if (!explicit_txn_) throw DbError("No transaction to roll back");
            EndTransaction();  // its versions are never marked committed, so stay invisible
            result.message = "Rolled back";
            break;
        case Command::CREATE_TABLE: result = CreateTable(s); break;
        case Command::SELECT: return Select(s);
        case Command::HISTORY: return History(s);
        case Command::TAIL: return Tail(s);
        case Command::EXIT: return result;
        case Command::INSERT:
        case Command::UPDATE:
        case Command::DELETE: {
            result = s.command == Command::INSERT ? Insert(s) : Modify(s);
            result.message = std::to_string(result.rows_affected) + " row(s) affected";
            if (!explicit_txn_) {
                if (!changes_.empty()) {
                    try {
                        Commit();
                    } catch (const DbError&) {
                        EndTransaction();
                        throw;
                    }
                    result.message += " (commit " + std::to_string(last_seq_) + ")";
                }
                EndTransaction();
            }
            break;
        }
    }
    storage_.CheckpointIfNeeded();
    return result;
}

QueryResult Engine::Execute(const std::string& sql) {
    QueryResult result;
    for (const Statement& s : Parse(sql)) result = Execute(s);
    return result;
}

void Engine::Checkpoint() {
    if (!poisoned_) storage_.Checkpoint();
}

} // namespace codeydb
