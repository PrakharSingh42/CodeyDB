#pragma once
// B+Tree over pages: unique uint64 keys to uint64 values. The root page id never
// changes. Entries are never removed, because deletes are row versions.
#include <functional>
#include <optional>
#include <vector>
#include "storage.h"

namespace codeydb {

constexpr uint32_t NODE_CAPACITY = (PAGE_SIZE - 32) / 16;

class BPlusTree {
public:
    BPlusTree(Storage& storage, uint32_t root, uint32_t max_keys = NODE_CAPACITY)
        : storage_(storage), root_(root), max_keys_(max_keys) {}

    // Turn an empty page into an empty tree (inside a mini-transaction)
    static void Init(Storage& storage, uint32_t root);

    std::optional<uint64_t> Find(uint64_t key);
    // Insert or overwrite, inside a mini-transaction. `allocate` returns a new page id.
    void Put(uint64_t key, uint64_t value, const std::function<uint32_t()>& allocate);
    // Visit entries with key >= from in order, until fn returns false
    void Scan(uint64_t from, const std::function<bool(uint64_t, uint64_t)>& fn);

private:
    struct Node {
        bool leaf = true;
        uint64_t link = 0;  // leaf: next leaf page. internal: leftmost child
        std::vector<std::pair<uint64_t, uint64_t>> entries;
    };
    struct Split {
        uint64_t separator;
        uint32_t right;
    };

    Storage& storage_;
    uint32_t root_;
    uint32_t max_keys_;

    Node Load(uint32_t id);
    void Save(uint32_t id, const Node& node);
    static uint32_t Child(const Node& node, uint64_t key);
    uint32_t FindLeaf(uint64_t key);
    std::optional<Split> Insert(uint32_t id, uint64_t key, uint64_t value,
                                const std::function<uint32_t()>& allocate, int depth);
};

} // namespace codeydb
