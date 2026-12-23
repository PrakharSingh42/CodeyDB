// JSON snapshot of every layer. Uses Storage::Peek so that looking does not
// change what is in the buffer pool.
#include <set>
#include "common.h"
#include "engine.h"

namespace codeydb {

namespace {
constexpr size_t MAX_ITEMS = 400;  // keeps the snapshot small for large tables

const char* Kind(char type) {
    static const char* names[] = {"free", "meta", "leaf", "internal", "heap"};
    unsigned t = static_cast<unsigned char>(type);
    return t < 5 ? names[t] : "damaged";
}

std::string Key(uint64_t stored) {
    return std::to_string(static_cast<int64_t>(stored ^ (1ULL << 63)));
}
} // namespace

std::string Engine::StateJson(const std::string& table) {
    auto meta = storage_.Peek(0);
    uint64_t page_count = Load<uint64_t>(meta.data() + M_PAGE_COUNT);

    std::string out = "{\"lastCommit\":" + std::to_string(last_seq_) +
                      ",\"inTransaction\":" + (explicit_txn_ ? "true" : "false") +
                      ",\"recovered\":" + std::to_string(storage_.Recovered()) + ",\"tables\":[";
    bool first = true;
    for (const auto& [name, t] : tables_) {
        out += (first ? "" : ",") + JsonString(name);
        first = false;
    }

    BufferStats stats = storage_.Stats();
    out += "],\"buffer\":{\"capacity\":" + std::to_string(stats.capacity) +
           ",\"hits\":" + std::to_string(stats.hits) + ",\"misses\":" + std::to_string(stats.misses) +
           ",\"evictions\":" + std::to_string(stats.evictions) + ",\"frames\":[";
    first = true;
    for (const auto& [id, dirty] : storage_.Frames()) {
        out += std::string(first ? "" : ",") + "{\"page\":" + std::to_string(id) + ",\"type\":\"" +
               Kind(storage_.Peek(id)[PAGE_TYPE_AT]) + "\",\"dirty\":" + (dirty ? "true" : "false") + "}";
        first = false;
    }
    out += "]},\"pageCount\":" + std::to_string(page_count) + ",\"wal\":[";

    auto log = storage_.LogEntries();
    size_t start = log.size() > 30 ? log.size() - 30 : 0;
    for (size_t i = start; i < log.size(); i++) {
        out += std::string(i > start ? "," : "") + "{\"lsn\":" + std::to_string(log[i].lsn) +
               ",\"bytes\":" + std::to_string(log[i].bytes) + ",\"pages\":[";
        for (size_t p = 0; p < log[i].pages.size(); p++) {
            out += std::string(p ? "," : "") + "{\"page\":" + std::to_string(log[i].pages[p].first) +
                   ",\"full\":" + (log[i].pages[p].second ? "true" : "false") + "}";
        }
        out += "]}";
    }
    out += "],\"walRecords\":" + std::to_string(log.size());

    auto found = tables_.find(table);
    if (found == tables_.end()) return out + ",\"table\":null}";
    const Table& t = found->second;

    out += ",\"table\":{\"name\":" + JsonString(table) + ",\"columns\":[";
    for (size_t i = 0; i < t.columns.size(); i++) out += (i ? "," : "") + JsonString(t.columns[i].name);
    out += "],\"nodes\":[";

    // Walk the tree level by level, collecting leaf entries for the version chains
    std::vector<uint32_t> queue{t.root};
    std::set<uint32_t> seen;
    std::vector<std::pair<uint64_t, uint64_t>> rows;
    for (size_t q = 0; q < queue.size() && q < MAX_ITEMS; q++) {
        uint32_t id = queue[q];
        Require(seen.insert(id).second);
        auto page = storage_.Peek(id);
        const char* p = page.data();
        bool leaf = static_cast<PageType>(p[PAGE_TYPE_AT]) == PageType::LEAF;
        uint16_t count = Load<uint16_t>(p + 16);
        Require(count <= NODE_CAPACITY);
        std::string keys, children;
        if (!leaf) {
            queue.push_back(static_cast<uint32_t>(Load<uint64_t>(p + 24)));
            children = std::to_string(queue.back());
        }
        for (uint16_t i = 0; i < count; i++) {
            uint64_t key = Load<uint64_t>(p + 32 + i * 16), value = Load<uint64_t>(p + 40 + i * 16);
            keys += (i ? "," : "") + JsonString(Key(key));
            if (leaf) {
                rows.push_back({key, value});
            } else {
                queue.push_back(static_cast<uint32_t>(value));
                children += "," + std::to_string(queue.back());
            }
        }
        out += std::string(q ? "," : "") + "{\"page\":" + std::to_string(id) +
               ",\"leaf\":" + (leaf ? "true" : "false") + ",\"keys\":[" + keys +
               "],\"children\":[" + children + "]}";
    }

    out += "],\"rows\":[";
    size_t versions = 0;
    for (size_t r = 0; r < rows.size() && versions < MAX_ITEMS; r++) {
        out += std::string(r ? "," : "") + "{\"key\":" + JsonString(Key(rows[r].first)) + ",\"versions\":[";
        bool head = true;
        for (uint64_t rid = rows[r].second; rid != 0 && versions < MAX_ITEMS; versions++) {
            auto page = storage_.Peek(static_cast<uint32_t>(rid >> 16));
            Version v = DecodeVersion(rid, HeapRecord(page.data(), rid & 0xFFFF));
            auto commit = committed_.find(v.xid);
            std::string state = commit != committed_.end() ? "commit " + std::to_string(commit->second)
                                : xid_ != 0 && v.xid == xid_ ? "uncommitted"
                                                             : "aborted";
            std::string values;
            for (size_t i = 0; i < v.values.size(); i++) values += (i ? "," : "") + JsonString(v.values[i]);
            out += std::string(head ? "" : ",") + "{\"at\":\"" + std::to_string(rid >> 16) + ":" +
                   std::to_string(rid & 0xFFFF) + "\",\"state\":\"" + state + "\",\"deleted\":" +
                   (v.deleted ? "true" : "false") + ",\"values\":[" + values + "]}";
            head = false;
            rid = v.prev;
        }
        out += "]}";
    }
    return out + "]}}";
}

} // namespace codeydb
