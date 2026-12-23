#include "btree.h"
#include <algorithm>
#include "common.h"

namespace codeydb {

// Layout: [16] u16 count, [24] u64 link, [32] entries of (u64 key, u64 value)
BPlusTree::Node BPlusTree::Load(uint32_t id) {
    PageRef page = storage_.Read(id);
    const char* p = page->data.data();
    Node node;
    PageType type = static_cast<PageType>(p[PAGE_TYPE_AT]);
    Require(type == PageType::LEAF || type == PageType::INTERNAL);
    node.leaf = type == PageType::LEAF;
    node.link = codeydb::Load<uint64_t>(p + 24);
    uint16_t count = codeydb::Load<uint16_t>(p + 16);
    Require(count <= NODE_CAPACITY);
    for (uint16_t i = 0; i < count; i++) {
        node.entries.push_back({codeydb::Load<uint64_t>(p + 32 + i * 16),
                                codeydb::Load<uint64_t>(p + 40 + i * 16)});
    }
    return node;
}

void BPlusTree::Save(uint32_t id, const Node& node) {
    char* p = storage_.Write(id);
    p[PAGE_TYPE_AT] = static_cast<char>(node.leaf ? PageType::LEAF : PageType::INTERNAL);
    Store<uint16_t>(p + 16, static_cast<uint16_t>(node.entries.size()));
    Store<uint64_t>(p + 24, node.link);
    for (size_t i = 0; i < node.entries.size(); i++) {
        Store<uint64_t>(p + 32 + i * 16, node.entries[i].first);
        Store<uint64_t>(p + 40 + i * 16, node.entries[i].second);
    }
}

void BPlusTree::Init(Storage& storage, uint32_t root) {
    char* p = storage.Write(root);
    p[PAGE_TYPE_AT] = static_cast<char>(PageType::LEAF);
    Store<uint16_t>(p + 16, 0);
    Store<uint64_t>(p + 24, 0);
}

static bool KeyLess(const std::pair<uint64_t, uint64_t>& e, uint64_t key) { return e.first < key; }

uint32_t BPlusTree::Child(const Node& node, uint64_t key) {
    // The last entry whose separator is <= key, else the leftmost child
    auto it = std::upper_bound(node.entries.begin(), node.entries.end(), key,
                               [](uint64_t k, const auto& e) { return k < e.first; });
    return static_cast<uint32_t>(it == node.entries.begin() ? node.link : std::prev(it)->second);
}

uint32_t BPlusTree::FindLeaf(uint64_t key) {
    uint32_t id = root_;
    int depth = 0;
    for (Node node = Load(id); !node.leaf; node = Load(id)) {
        Require(++depth < 64);  // a loop between pages
        id = Child(node, key);
    }
    return id;
}

std::optional<uint64_t> BPlusTree::Find(uint64_t key) {
    Node leaf = Load(FindLeaf(key));
    auto it = std::lower_bound(leaf.entries.begin(), leaf.entries.end(), key, KeyLess);
    if (it == leaf.entries.end() || it->first != key) return std::nullopt;
    return it->second;
}

void BPlusTree::Scan(uint64_t from, const std::function<bool(uint64_t, uint64_t)>& fn) {
    uint32_t id = FindLeaf(from);
    std::set<uint32_t> visited;
    while (true) {
        Require(visited.insert(id).second);
        Node leaf = Load(id);
        for (const auto& [key, value] : leaf.entries) {
            if (key >= from && !fn(key, value)) return;
        }
        if (leaf.link == 0) return;  // page 0 is the meta page, never a leaf
        id = static_cast<uint32_t>(leaf.link);
    }
}

std::optional<BPlusTree::Split> BPlusTree::Insert(uint32_t id, uint64_t key, uint64_t value,
                                                  const std::function<uint32_t()>& allocate,
                                                  int depth) {
    Require(depth < 64);
    Node node = Load(id);
    if (node.leaf) {
        auto it = std::lower_bound(node.entries.begin(), node.entries.end(), key, KeyLess);
        if (it != node.entries.end() && it->first == key) {
            it->second = value;
        } else {
            node.entries.insert(it, {key, value});
        }
    } else {
        auto split = Insert(Child(node, key), key, value, allocate, depth + 1);
        if (!split) return std::nullopt;
        auto it = std::lower_bound(node.entries.begin(), node.entries.end(), split->separator, KeyLess);
        node.entries.insert(it, {split->separator, split->right});
    }

    if (node.entries.size() <= max_keys_) {
        Save(id, node);
        return std::nullopt;
    }

    size_t mid = node.entries.size() / 2;
    uint32_t right_id = allocate();
    Node right;
    right.leaf = node.leaf;
    uint64_t separator = node.entries[mid].first;
    if (node.leaf) {
        right.entries.assign(node.entries.begin() + mid, node.entries.end());
        right.link = node.link;
        node.link = right_id;
    } else {
        // The middle key moves up; its child becomes the right node's leftmost
        right.entries.assign(node.entries.begin() + mid + 1, node.entries.end());
        right.link = node.entries[mid].second;
    }
    node.entries.resize(mid);
    Save(id, node);
    Save(right_id, right);
    return Split{separator, right_id};
}

void BPlusTree::Put(uint64_t key, uint64_t value, const std::function<uint32_t()>& allocate) {
    auto split = Insert(root_, key, value, allocate, 0);
    if (!split) return;
    // Keep the root where it is: move its contents into a new left child
    uint32_t left_id = allocate();
    Save(left_id, Load(root_));
    Node root;
    root.leaf = false;
    root.link = left_id;
    root.entries = {{split->separator, split->right}};
    Save(root_, root);
}

} // namespace codeydb
