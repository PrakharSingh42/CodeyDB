#pragma once
#include <string>
#include <vector>
#include <fstream>
#include <cstdint>

namespace PrakharDB {

constexpr uint32_t NODE_SIZE = 512;  // Fixed node size
constexpr uint32_t MAX_KEYS = 31;    // (512 - 8) / 16 = 31 keys per node
constexpr uint32_t MIN_KEYS = 15;    // Half full for splitting

struct BTreeNode {
    bool is_leaf;
    uint32_t num_keys;
    uint32_t next_leaf;  // Only used in leaf nodes for range scans
    int32_t keys[MAX_KEYS];
    uint64_t values[MAX_KEYS];  // For leaf: file offset, for internal: child node index
    
    BTreeNode() : is_leaf(true), num_keys(0), next_leaf(0) {
        for (uint32_t i = 0; i < MAX_KEYS; i++) {
            keys[i] = 0;
            values[i] = 0;
        }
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
    
    void Print();  // For debugging
    
private:
    std::fstream file_;
    std::string filename_;
    uint32_t root_index_;  // Index of root node in file
    uint32_t num_nodes_;
    
    uint32_t AllocateNode();
    void WriteNode(uint32_t index, const BTreeNode& node);
    void ReadNode(uint32_t index, BTreeNode& node);
    
    bool InsertInternal(BTreeNode& node, uint32_t node_index, 
                       int32_t key, uint64_t value);
    void SplitChild(BTreeNode& parent, uint32_t parent_index,
                   BTreeNode& child, uint32_t child_index);
    bool SearchInternal(uint32_t node_index, int32_t key, uint64_t& value);
};

} // namespace PrakharDB