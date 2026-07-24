#include "btree.h"
#include <iostream>
#include <cstring>
#include <algorithm>

namespace PrakharDB {

void BTreeNode::Serialize(char* buffer) const {
    memcpy(buffer, &is_leaf, sizeof(is_leaf));
    memcpy(buffer + 4, &num_keys, sizeof(num_keys));
    memcpy(buffer + 8, &next_leaf, sizeof(next_leaf));
    memcpy(buffer + 12, keys, sizeof(keys));
    memcpy(buffer + 12 + sizeof(keys), values, sizeof(values));
}

void BTreeNode::Deserialize(const char* buffer) {
    memcpy(&is_leaf, buffer, sizeof(is_leaf));
    memcpy(&num_keys, buffer + 4, sizeof(num_keys));
    memcpy(&next_leaf, buffer + 8, sizeof(next_leaf));
    memcpy(keys, buffer + 12, sizeof(keys));
    memcpy(values, buffer + 12 + sizeof(keys), sizeof(values));
}

BPlusTree::BPlusTree(const std::string& filename) 
    : filename_(filename), root_index_(0), num_nodes_(0) {
    
    file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
    if (!file_.is_open()) {
        // Create new file
        file_.open(filename_, std::ios::out | std::ios::binary);
        file_.close();
        file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
        
        // Create root node
        BTreeNode root;
        root.is_leaf = true;
        root_index_ = AllocateNode();
        WriteNode(root_index_, root);
    } else {
        // Read number of nodes from file size
        file_.seekg(0, std::ios::end);
        num_nodes_ = file_.tellg() / NODE_SIZE;
        root_index_ = 0;  // Root is always at index 0
    }
}

BPlusTree::~BPlusTree() {
    if (file_.is_open()) {
        file_.close();
    }
}

uint32_t BPlusTree::AllocateNode() {
    uint32_t index = num_nodes_++;
    // Extend file
    char buffer[NODE_SIZE] = {0};
    file_.seekp(index * NODE_SIZE);
    file_.write(buffer, NODE_SIZE);
    file_.flush();
    return index;
}

void BPlusTree::WriteNode(uint32_t index, const BTreeNode& node) {
    char buffer[NODE_SIZE];
    memset(buffer, 0, NODE_SIZE);
    node.Serialize(buffer);
    file_.seekp(index * NODE_SIZE);
    file_.write(buffer, NODE_SIZE);
    file_.flush();
}

void BPlusTree::ReadNode(uint32_t index, BTreeNode& node) {
    char buffer[NODE_SIZE];
    file_.seekg(index * NODE_SIZE);
    file_.read(buffer, NODE_SIZE);
    node.Deserialize(buffer);
}

bool BPlusTree::Search(int32_t key, uint64_t& value) {
    return SearchInternal(root_index_, key, value);
}

bool BPlusTree::SearchInternal(uint32_t node_index, int32_t key, uint64_t& value) {
    BTreeNode node;
    ReadNode(node_index, node);
    
    // Binary search in node
    int left = 0, right = node.num_keys - 1;
    while (left <= right) {
        int mid = (left + right) / 2;
        if (node.keys[mid] == key) {
            value = node.values[mid];
            return true;
        } else if (node.keys[mid] < key) {
            left = mid + 1;
        } else {
            right = mid - 1;
        }
    }
    
    if (node.is_leaf) {
        return false;  // Not found
    }
    
    // Search in child
    return SearchInternal(node.values[left], key, value);
}

bool BPlusTree::Insert(int32_t key, uint64_t value) {
    BTreeNode root;
    ReadNode(root_index_, root);
    
    if (root.num_keys == MAX_KEYS) {
        // Split root
        BTreeNode new_root;
        new_root.is_leaf = false;
        new_root.num_keys = 0;
        
        uint32_t new_root_index = AllocateNode();
        uint32_t new_child_index = AllocateNode();
        
        // Copy root to new child
        BTreeNode new_child;
        new_child.is_leaf = root.is_leaf;
        new_child.num_keys = root.num_keys;
        new_child.next_leaf = root.next_leaf;
        memcpy(new_child.keys, root.keys, sizeof(root.keys));
        memcpy(new_child.values, root.values, sizeof(root.values));
        
        WriteNode(new_child_index, new_child);
        
        // Update new root
        new_root.keys[0] = root.keys[root.num_keys / 2];
        new_root.values[0] = root_index_;
        new_root.values[1] = new_child_index;
        new_root.num_keys = 1;
        
        // Split the child
        BTreeNode left_child, right_child;
        ReadNode(root_index_, left_child);
        ReadNode(new_child_index, right_child);
        
        // Redistribute keys
        uint32_t mid = left_child.num_keys / 2;
        right_child.num_keys = left_child.num_keys - mid;
        left_child.num_keys = mid;
        
        memmove(right_child.keys, left_child.keys + mid, right_child.num_keys * sizeof(int32_t));
        memmove(right_child.values, left_child.values + mid, right_child.num_keys * sizeof(uint64_t));
        
        WriteNode(root_index_, left_child);
        WriteNode(new_child_index, right_child);
        
        root_index_ = new_root_index;
        WriteNode(root_index_, new_root);
    }
    
    return InsertInternal(root, root_index_, key, value);
}

bool BPlusTree::InsertInternal(BTreeNode& node, uint32_t node_index,
                               int32_t key, uint64_t value) {
    // Find position to insert
    int pos = 0;
    while (pos < node.num_keys && node.keys[pos] < key) {
        pos++;
    }
    
    if (node.is_leaf) {
        // Check for duplicate
        if (pos < node.num_keys && node.keys[pos] == key) {
            return false;  // Duplicate key
        }
        
        // Shift keys and insert
        for (int i = node.num_keys; i > pos; i--) {
            node.keys[i] = node.keys[i-1];
            node.values[i] = node.values[i-1];
        }
        node.keys[pos] = key;
        node.values[pos] = value;
        node.num_keys++;
        
        WriteNode(node_index, node);
        return true;
    }
    
    // Internal node
    uint32_t child_index = node.values[pos];
    BTreeNode child;
    ReadNode(child_index, child);
    
    if (child.num_keys == MAX_KEYS) {
        // Split child first
        SplitChild(node, node_index, child, child_index);
        WriteNode(node_index, node);
        
        // Re-read updated node and determine correct child
        ReadNode(node_index, node);
        if (key > node.keys[pos]) {
            pos++;
        }
        child_index = node.values[pos];
        ReadNode(child_index, child);
    }
    
    return InsertInternal(child, child_index, key, value);
}

void BPlusTree::SplitChild(BTreeNode& parent, uint32_t parent_index,
                          BTreeNode& child, uint32_t child_index) {
    uint32_t new_child_index = AllocateNode();
    BTreeNode new_child;
    new_child.is_leaf = child.is_leaf;
    new_child.next_leaf = child.next_leaf;
    
    uint32_t mid = child.num_keys / 2;
    new_child.num_keys = child.num_keys - mid;
    child.num_keys = mid;
    
    memcpy(new_child.keys, child.keys + mid, new_child.num_keys * sizeof(int32_t));
    memcpy(new_child.values, child.values + mid, new_child.num_keys * sizeof(uint64_t));
    
    if (child.is_leaf) {
        child.next_leaf = new_child_index;
    }
    
    WriteNode(child_index, child);
    WriteNode(new_child_index, new_child);
    
    // Insert new child into parent
    int insert_pos = 0;
    while (insert_pos < parent.num_keys && parent.values[insert_pos] != child_index) {
        insert_pos++;
    }
    
    for (int i = parent.num_keys; i > insert_pos; i--) {
        parent.keys[i] = parent.keys[i-1];
        parent.values[i+1] = parent.values[i];
    }
    parent.keys[insert_pos] = child.keys[mid];
    parent.values[insert_pos + 1] = new_child_index;
    parent.num_keys++;
}

bool BPlusTree::Remove(int32_t key) {
    // Simplified remove: just search and mark as deleted
    // Real implementation would rebalance
    BTreeNode node;
    ReadNode(root_index_, node);
    
    // Find key in leaf
    uint32_t current_index = root_index_;
    while (!node.is_leaf) {
        int pos = 0;
        while (pos < node.num_keys && node.keys[pos] <= key) {
            pos++;
        }
        current_index = node.values[pos];
        ReadNode(current_index, node);
    }
    
    // Search in leaf
    for (uint32_t i = 0; i < node.num_keys; i++) {
        if (node.keys[i] == key) {
            // Remove by shifting
            for (uint32_t j = i; j < node.num_keys - 1; j++) {
                node.keys[j] = node.keys[j+1];
                node.values[j] = node.values[j+1];
            }
            node.num_keys--;
            WriteNode(current_index, node);
            return true;
        }
    }
    
    return false;
}

std::vector<std::pair<int32_t, uint64_t>> BPlusTree::RangeSearch(int32_t start, int32_t end) {
    std::vector<std::pair<int32_t, uint64_t>> results;
    
    // Find starting leaf
    uint32_t current_index = root_index_;
    BTreeNode node;
    ReadNode(current_index, node);
    
    while (!node.is_leaf) {
        int pos = 0;
        while (pos < node.num_keys && node.keys[pos] < start) {
            pos++;
        }
        current_index = node.values[pos];
        ReadNode(current_index, node);
    }
    
    // Traverse leaves
    while (true) {
        for (uint32_t i = 0; i < node.num_keys; i++) {
            if (node.keys[i] >= start && node.keys[i] <= end) {
                results.push_back({node.keys[i], node.values[i]});
            }
            if (node.keys[i] > end) {
                return results;
            }
        }
        
        if (node.next_leaf == 0) break;
        current_index = node.next_leaf;
        ReadNode(current_index, node);
    }
    
    return results;
}

void BPlusTree::Print() {
    std::cout << "B+Tree contents:\n";
    
    // Find leftmost leaf
    uint32_t current_index = root_index_;
    BTreeNode node;
    ReadNode(current_index, node);
    
    while (!node.is_leaf) {
        current_index = node.values[0];
        ReadNode(current_index, node);
    }
    
    // Print all leaves
    while (true) {
        for (uint32_t i = 0; i < node.num_keys; i++) {
            std::cout << "  Key: " << node.keys[i] 
                     << " -> Offset: " << node.values[i] << "\n";
        }
        
        if (node.next_leaf == 0) break;
        current_index = node.next_leaf;
        ReadNode(current_index, node);
    }
}

} // namespace PrakharDB