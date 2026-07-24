#pragma once
#include <string>
#include <vector>
#include <fstream>
#include <cstdint>
#include <cstring>
namespace PrakharDB {

constexpr uint32_t NODE_SIZE = 512;
constexpr uint32_t MAX_KEYS = 31;    // Maximum keys per node
constexpr uint32_t MIN_KEYS = 15;    // Minimum keys (for deletion, not enforced)

// Order of B+Tree: MAX_KEYS keys, MAX_KEYS+1 children for internal nodes
constexpr uint32_t MAX_CHILDREN = MAX_KEYS + 1;

struct BTreeNode {
    bool is_leaf;
    uint32_t num_keys;
    uint32_t next_leaf;  // Only used in leaf nodes
    
    // For leaf nodes: keys and values (file offsets)
    // For internal nodes: keys and child node indices
    int32_t keys[MAX_KEYS];
    uint64_t values[MAX_CHILDREN];  // One extra slot for children
    
    BTreeNode() : is_leaf(true), num_keys(0), next_leaf(0) {
        memset(keys, 0, sizeof(keys));
        memset(values, 0, sizeof(values));
    }
    
    void Serialize(char* buffer) const;
    void Deserialize(const char* buffer);
};

class BPlusTree {
public:
    BPlusTree(const std::string& filename);
    ~BPlusTree();
    
    bool Insert(int32_t key, uint64_t value);
    bool Search(int32_t key, uint64_t& value);
    bool Remove(int32_t key);
    std::vector<std::pair<int32_t, uint64_t>> RangeSearch(int32_t start, int32_t end);
    
    void Print();

private:
    std::fstream file_;
    std::string filename_;
    uint32_t root_index_;
    uint32_t num_nodes_;
    
    // File header for persistence
    struct FileHeader {
        uint32_t magic = 0x42544C45;  // "BTLE"
        uint32_t root_index = 0;
        uint32_t num_nodes = 0;
    };
    
    uint32_t AllocateNode();
    void WriteNode(uint32_t index, const BTreeNode& node);
    void ReadNode(uint32_t index, BTreeNode& node);
    void SaveHeader();
    void LoadHeader();
    
    // Core B+Tree operations
    bool InsertNonFull(uint32_t node_index, int32_t key, uint64_t value);
    void SplitChild(uint32_t parent_index, uint32_t child_index);
    bool SearchInternal(uint32_t node_index, int32_t key, uint64_t& value);
    
    // Helper to find insertion position in a node
    int FindKeyPosition(const BTreeNode& node, int32_t key);
};

} // namespace PrakharDB