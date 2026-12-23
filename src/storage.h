#pragma once
// Pager, buffer pool, write-ahead log and crash recovery.
//
// Every change happens inside a mini-transaction (Begin ... Finish). Finish writes
// one log record describing all modified pages, so a multi-page change such as a
// B+Tree split is either fully replayed or not at all.
#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "file.h"

namespace codeydb {

constexpr uint32_t PAGE_SIZE = 4096;
// Page header: [0] crc32, [4] page LSN, [12] type. Bytes 16+ belong to the page owner.
constexpr uint32_t PAGE_LSN_AT = 4;
constexpr uint32_t PAGE_TYPE_AT = 12;

enum class PageType : uint8_t { FREE = 0, META = 1, LEAF = 2, INTERNAL = 3, HEAP = 4 };

struct Page {
    uint32_t id = 0;
    bool dirty = false;
    bool referenced = false;  // clock eviction bit
    std::array<char, PAGE_SIZE> data{};
};
using PageRef = std::shared_ptr<Page>;  // a page is pinned while anyone else holds it

struct BufferStats {
    uint64_t hits = 0, misses = 0, evictions = 0, writes = 0;
    size_t capacity = 0, cached = 0, dirty = 0;
};

struct WalEntry {
    uint64_t lsn;
    size_t bytes;
    std::vector<std::pair<uint32_t, bool>> pages;  // page id, is full image
};

struct StorageOptions {
    size_t pool_pages = 256;
    bool sync = true;
    uint64_t checkpoint_bytes = 4 * 1024 * 1024;
};

class Storage {
public:
    Storage(const std::string& dir, const StorageOptions& options);  // runs recovery

    PageRef Read(uint32_t id);
    // A copy of the page that leaves the cache and its statistics untouched
    std::array<char, PAGE_SIZE> Peek(uint32_t id) const;
    // Cached pages: id, dirty
    std::vector<std::pair<uint32_t, bool>> Frames() const;
    uint64_t DataBytes() const { return data_->Size(); }

    void Begin();
    char* Write(uint32_t id);  // page bytes, tracked by the current mini-transaction
    void Finish();             // append the log record (not yet synced)
    void Cancel();             // undo the in-memory changes
    void SyncLog();            // make all finished records durable

    void Checkpoint();
    void CheckpointIfNeeded();

    BufferStats Stats() const;
    std::vector<WalEntry> LogEntries() const;
    uint64_t LogBytes() const { return wal_end_; }
    size_t Recovered() const { return recovered_; }

private:
    struct Tracked {
        PageRef page;
        std::array<char, PAGE_SIZE> before;
    };

    StorageOptions options_;
    std::string wal_path_;
    std::unique_ptr<File> lock_, data_, wal_;
    uint64_t wal_base_ = 0;  // LSN of the first byte after the log header
    uint64_t wal_end_ = 0;   // bytes of valid log, including the header
    uint64_t synced_ = 0;    // LSN up to which the log is durable
    size_t recovered_ = 0;

    std::map<uint32_t, PageRef> frames_;
    uint32_t clock_hand_ = 0;
    BufferStats stats_;

    bool in_mtr_ = false;
    std::map<uint32_t, Tracked> tracked_;
    std::set<uint32_t> imaged_;  // pages with a full image in the log since the last checkpoint

    uint64_t EndLsn() const;
    void ResetLog(uint64_t base);
    void Recover();
    void Evict();
    void WritePage(Page& page);
    bool LoadPage(uint32_t id, char* out) const;  // false if missing or torn
};

} // namespace codeydb
