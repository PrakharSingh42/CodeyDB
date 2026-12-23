#include "storage.h"
#include <filesystem>
#include "common.h"

namespace codeydb {

namespace {

constexpr uint32_t WAL_MAGIC = 0x4C415743;  // "CWAL"
constexpr uint64_t WAL_HEADER = 12;         // magic, base LSN
constexpr uint32_t BODY_START = PAGE_TYPE_AT;

// Record: [u32 body length][u32 crc][body]
// Body:   [u32 page count] then per page [u32 id][u8 full][u16 runs] ([u16 at][u16 len][bytes])*
void AppendRun(std::string& out, const char* page, uint32_t at, uint32_t len) {
    Append<uint16_t>(out, static_cast<uint16_t>(at));
    Append<uint16_t>(out, static_cast<uint16_t>(len));
    out.append(page + at, len);
}

struct PageChange {
    uint32_t id;
    bool full;
    std::vector<std::pair<uint16_t, std::string>> runs;
};

std::vector<PageChange> Decode(const std::string& body) {
    std::vector<PageChange> changes;
    const char* p = body.data();
    uint32_t count = Load<uint32_t>(p);
    p += 4;
    for (uint32_t i = 0; i < count; i++) {
        PageChange c{Load<uint32_t>(p), p[4] != 0, {}};
        uint16_t runs = Load<uint16_t>(p + 5);
        p += 7;
        for (uint16_t r = 0; r < runs; r++) {
            uint16_t at = Load<uint16_t>(p), len = Load<uint16_t>(p + 2);
            c.runs.push_back({at, std::string(p + 4, len)});
            p += 4 + len;
        }
        changes.push_back(std::move(c));
    }
    return changes;
}

// Calls fn(end_offset, body) for every intact record; returns the end of the last one
template <typename Fn> uint64_t ScanLog(const File& wal, Fn fn) {
    uint64_t offset = WAL_HEADER, size = wal.Size();
    while (offset + 8 <= size) {
        char head[8];
        wal.Read(offset, head, 8);
        uint32_t len = Load<uint32_t>(head), crc = Load<uint32_t>(head + 4);
        if (len < 4 || offset + 8 + len > size) break;
        std::string body(len, '\0');
        wal.Read(offset + 8, body.data(), len);
        if (Crc32(body.data(), len) != crc) break;
        offset += 8 + len;
        fn(offset, body);
    }
    return offset;
}

} // namespace

Storage::Storage(const std::string& dir, const StorageOptions& options)
    : options_(options), wal_path_(dir + "/codey.wal") {
    std::filesystem::create_directories(dir);
    lock_ = std::make_unique<File>(dir + "/lock", false);
    if (!lock_->TryLock()) throw DbError("Database is in use by another process: " + dir);
    data_ = std::make_unique<File>(dir + "/codey.db", options_.sync);

    if (!std::filesystem::exists(wal_path_)) {
        ResetLog(0);
    } else {
        wal_ = std::make_unique<File>(wal_path_, options_.sync);
        char head[WAL_HEADER] = {};
        if (wal_->Read(0, head, WAL_HEADER) != WAL_HEADER || Load<uint32_t>(head) != WAL_MAGIC) {
            throw DbError("Write-ahead log header is corrupt: " + wal_path_);
        }
        wal_base_ = Load<uint64_t>(head + 4);
        Recover();
    }
}

uint64_t Storage::EndLsn() const { return wal_base_ + (wal_end_ - WAL_HEADER); }

void Storage::ResetLog(uint64_t base) {
    std::string head;
    Append<uint32_t>(head, WAL_MAGIC);
    Append<uint64_t>(head, base);
    ReplaceFile(wal_path_, head, options_.sync);
    wal_ = std::make_unique<File>(wal_path_, options_.sync);
    wal_base_ = base;
    wal_end_ = WAL_HEADER;
    synced_ = base;
    imaged_.clear();
}

void Storage::Recover() {
    // Replay is idempotent: a page is changed only if it is older than the record
    std::map<uint32_t, std::pair<std::array<char, PAGE_SIZE>, bool>> pages;  // bytes, usable
    wal_end_ = ScanLog(*wal_, [&](uint64_t end, const std::string& body) {
        uint64_t lsn = wal_base_ + (end - WAL_HEADER);
        recovered_++;
        for (const PageChange& change : Decode(body)) {
            auto it = pages.find(change.id);
            if (it == pages.end()) {
                it = pages.emplace(change.id, std::pair<std::array<char, PAGE_SIZE>, bool>{}).first;
                it->second.second = LoadPage(change.id, it->second.first.data());
            }
            auto& [bytes, usable] = it->second;
            // A torn or missing page can only be rebuilt starting from a full image
            if (!usable && !change.full) continue;
            if (usable && Load<uint64_t>(bytes.data() + PAGE_LSN_AT) >= lsn) continue;
            if (change.full) bytes.fill(0);
            for (const auto& [at, run] : change.runs) std::memcpy(bytes.data() + at, run.data(), run.size());
            Store<uint64_t>(bytes.data() + PAGE_LSN_AT, lsn);
            usable = true;
        }
    });
    wal_->Truncate(wal_end_);  // drop a half-written tail
    wal_->Sync();
    synced_ = EndLsn();

    for (auto& [id, page] : pages) {
        if (!page.second) throw DbError("Cannot recover page " + std::to_string(id));
        Page p;
        p.id = id;
        p.data = page.first;
        WritePage(p);
    }
    data_->Sync();
    ResetLog(EndLsn());
}

bool Storage::LoadPage(uint32_t id, char* out) const {
    if (data_->Read(uint64_t(id) * PAGE_SIZE, out, PAGE_SIZE) != PAGE_SIZE) return false;
    return Load<uint32_t>(out) == Crc32(out + 4, PAGE_SIZE - 4);
}

void Storage::WritePage(Page& page) {
    // The WAL rule: the log describing a page must be durable before the page is
    if (Load<uint64_t>(page.data.data() + PAGE_LSN_AT) > synced_) SyncLog();
    Store<uint32_t>(page.data.data(), Crc32(page.data.data() + 4, PAGE_SIZE - 4));
    data_->Write(uint64_t(page.id) * PAGE_SIZE, page.data.data(), PAGE_SIZE);
    page.dirty = false;
    stats_.writes++;
}

// Clock algorithm. The capacity is soft: if every frame is pinned the pool grows.
void Storage::Evict() {
    size_t attempts = frames_.size() * 2;
    while (frames_.size() >= options_.pool_pages && attempts-- > 0) {
        auto it = frames_.lower_bound(clock_hand_);
        if (it == frames_.end()) it = frames_.begin();
        clock_hand_ = it->first + 1;
        PageRef& frame = it->second;
        if (frame.use_count() > 1) continue;  // pinned
        if (frame->referenced) {
            frame->referenced = false;
            continue;
        }
        if (frame->dirty) WritePage(*frame);
        frames_.erase(it);
        stats_.evictions++;
    }
}

PageRef Storage::Read(uint32_t id) {
    auto it = frames_.find(id);
    if (it != frames_.end()) {
        stats_.hits++;
        it->second->referenced = true;
        return it->second;
    }
    stats_.misses++;
    Evict();
    auto page = std::make_shared<Page>();
    page->id = id;
    if (!LoadPage(id, page->data.data())) {
        // Past the end of the file is a brand new page; anything else is damage
        if (uint64_t(id) * PAGE_SIZE < data_->Size()) {
            bool blank = true;
            for (char c : page->data) blank = blank && c == 0;
            if (!blank) throw DbError("Checksum mismatch on page " + std::to_string(id));
        }
        page->data.fill(0);
    }
    page->referenced = true;
    frames_[id] = page;
    return page;
}

std::array<char, PAGE_SIZE> Storage::Peek(uint32_t id) const {
    auto it = frames_.find(id);
    if (it != frames_.end()) return it->second->data;
    std::array<char, PAGE_SIZE> data{};
    if (!LoadPage(id, data.data())) data.fill(0);
    return data;
}

std::vector<std::pair<uint32_t, bool>> Storage::Frames() const {
    std::vector<std::pair<uint32_t, bool>> frames;
    for (const auto& [id, page] : frames_) frames.push_back({id, page->dirty});
    return frames;
}

void Storage::Begin() {
    if (in_mtr_) throw std::logic_error("nested mini-transaction");
    in_mtr_ = true;
}

char* Storage::Write(uint32_t id) {
    if (!in_mtr_) throw std::logic_error("write outside a mini-transaction");
    auto it = tracked_.find(id);
    if (it == tracked_.end()) {
        PageRef page = Read(id);
        it = tracked_.emplace(id, Tracked{page, page->data}).first;
    }
    return it->second.page->data.data();
}

void Storage::Finish() {
    std::string body;
    Append<uint32_t>(body, 0);
    uint32_t count = 0;
    std::vector<uint32_t> changed;
    for (auto& [id, t] : tracked_) {
        const char* now = t.page->data.data();
        const char* was = t.before.data();
        bool full = !imaged_.count(id);
        std::string runs;
        uint16_t n = 0;
        if (std::memcmp(now + BODY_START, was + BODY_START, PAGE_SIZE - BODY_START) == 0) continue;
        if (full) {
            AppendRun(runs, now, BODY_START, PAGE_SIZE - BODY_START);
            n = 1;
        } else {
            for (uint32_t i = BODY_START; i < PAGE_SIZE; i++) {
                if (now[i] == was[i]) continue;
                uint32_t last = i;  // merge differences that are close together
                for (uint32_t j = i + 1; j < PAGE_SIZE && j - last <= 8; j++) {
                    if (now[j] != was[j]) last = j;
                }
                AppendRun(runs, now, i, last - i + 1);
                n++;
                i = last;
            }
        }
        Append<uint32_t>(body, id);
        body.push_back(full ? 1 : 0);
        Append<uint16_t>(body, n);
        body += runs;
        changed.push_back(id);
        count++;
    }
    if (count > 0) {
        Store<uint32_t>(body.data(), count);
        std::string record;
        Append<uint32_t>(record, static_cast<uint32_t>(body.size()));
        Append<uint32_t>(record, Crc32(body.data(), body.size()));
        record += body;
        wal_->Write(wal_end_, record.data(), record.size());
        wal_end_ += record.size();
        for (uint32_t id : changed) {
            Page& page = *tracked_.at(id).page;
            Store<uint64_t>(page.data.data() + PAGE_LSN_AT, EndLsn());
            page.dirty = true;
            imaged_.insert(id);
        }
    }
    tracked_.clear();
    in_mtr_ = false;
}

void Storage::Cancel() {
    for (auto& [id, t] : tracked_) t.page->data = t.before;
    tracked_.clear();
    in_mtr_ = false;
}

void Storage::SyncLog() {
    if (synced_ == EndLsn()) return;
    wal_->Sync();
    synced_ = EndLsn();
}

void Storage::Checkpoint() {
    SyncLog();
    for (auto& [id, page] : frames_) {
        if (page->dirty) WritePage(*page);
    }
    data_->Sync();
    ResetLog(EndLsn());  // every change is in the data file, so the log can be emptied
}

void Storage::CheckpointIfNeeded() {
    if (wal_end_ >= options_.checkpoint_bytes) Checkpoint();
}

BufferStats Storage::Stats() const {
    BufferStats s = stats_;
    s.capacity = options_.pool_pages;
    s.cached = frames_.size();
    for (const auto& [id, page] : frames_) s.dirty += page->dirty;
    return s;
}

std::vector<WalEntry> Storage::LogEntries() const {
    std::vector<WalEntry> entries;
    ScanLog(*wal_, [&](uint64_t end, const std::string& body) {
        WalEntry e{wal_base_ + (end - WAL_HEADER), body.size() + 8, {}};
        for (const PageChange& c : Decode(body)) e.pages.push_back({c.id, c.full});
        entries.push_back(std::move(e));
    });
    return entries;
}

} // namespace codeydb
