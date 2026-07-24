#include "btree.h"
#include <iostream>
#include <cstring>
#include <algorithm>

namespace PrakharDB {

// ============ Serialization ============

void BTreeNode::Serialize(char* buffer) const {
    size_t offset = 0;
    
    // Serialize field by field with proper offsets
    memcpy(buffer + offset, &is_leaf, sizeof(is_leaf));
    offset += sizeof(is_leaf);
    
    memcpy(buffer + offset, &num_keys, sizeof(num_keys));
    offset += sizeof(num_keys);
    
    memcpy(buffer + offset, &next_leaf, sizeof(next_leaf));
    offset += sizeof(next_leaf);
    
    memcpy(buffer + offset, keys, sizeof(keys));
    offset += sizeof(keys);
    
    memcpy(buffer + offset, values, sizeof(values));
}

void BTreeNode::Deserialize(const char* buffer) {
    size_t offset = 0;
    
    memcpy(&is_leaf, buffer + offset, sizeof(is_leaf));
    offset += sizeof(is_leaf);
    
    memcpy(&num_keys, buffer + offset, sizeof(num_keys));
    offset += sizeof(num_keys);
    
    memcpy(&next_leaf, buffer + offset, sizeof(next_leaf));
    offset += sizeof(next_leaf);
    
    memcpy(keys, buffer + offset, sizeof(keys));
    offset += sizeof(keys);
    
    memcpy(values, buffer + offset, sizeof(values));
}

// ============ Constructor/Destructor ============

BPlusTree::BPlusTree(const std::string& filename) 
    : filename_(filename), root_index_(0), num_nodes_(0) {
    
    bool file_exists = false;
    {
        std::ifstream test(filename_);
        file_exists = test.good();
    }
    
    file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
    
    if (!file_exists || !file_.is_open()) {
        // Create new file
        file_.open(filename_, std::ios::out | std::ios::binary);
        file_.close();
        file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
        
        // Create root node
        BTreeNode root;
        root.is_leaf = true;
        root_index_ = AllocateNode();
        WriteNode(root_index_, root);
        
        // Save header
        SaveHeader();
    } else {
        // Load existing tree
        LoadHeader();
    }
}

BPlusTree::~BPlusTree() {
    SaveHeader();
    if (file_.is_open()) {
        file_.close();
    }
}

// ============ Header Management ============

void BPlusTree::SaveHeader() {
    FileHeader header;
    header.root_index = root_index_;
    header.num_nodes = num_nodes_;
    
    file_.seekp(0);
    file_.write(reinterpret_cast<const char*>(&header), sizeof(FileHeader));
    file_.flush();
}

void BPlusTree::LoadHeader() {
    file_.seekg(0);
    FileHeader header;
    file_.read(reinterpret_cast<char*>(&header), sizeof(FileHeader));
    
    if (header.magic == 0x42544C45) {
        root_index_ = header.root_index;
        num_nodes_ = header.num_nodes;
    } else {
        // Corrupted or old format, reinitialize
        file_.close();
        file_.open(filename_, std::ios::out | std::ios::binary);
        file_.close();
        file_.open(filename_, std::ios::in | std::ios::out | std::ios::binary);
        
        BTreeNode root;
        root.is_leaf = true;
        root_index_ = AllocateNode();
        WriteNode(root_index_, root);
        SaveHeader();
    }
}

// ============ Node Management ============

uint32_t BPlusTree::AllocateNode() {
    // Nodes are stored after the header
    uint32_t index = num_nodes_++;
    
    // Extend file if needed
    uint32_t file_pos = sizeof(FileHeader) + (index * NODE_SIZE);
    
    file_.seekp(0, std::ios::end);
    uint32_t file_size = file_.tellp();
    
    if (file_pos + NODE_SIZE > file_size) {
        char buffer[NODE_SIZE] = {0};
        file_.seekp(file_pos);
        file_.write(buffer, NODE_SIZE);
        file_.flush();
    }
    
    SaveHeader();
    return index;
}

void BPlusTree::WriteNode(uint32_t index, const BTreeNode& node) {
    uint32_t file_pos = sizeof(FileHeader) + (index * NODE_SIZE);
    
    char buffer[NODE_SIZE];
    memset(buffer, 0, NODE_SIZE);
    node.Serialize(buffer);
    
    file_.seekp(file_pos);
    file_.write(buffer, NODE_SIZE);
    file_.flush();
}

void BPlusTree::ReadNode(uint32_t index, BTreeNode& node) {
    uint32_t file_pos = sizeof(FileHeader) + (index * NODE_SIZE);
    
    char buffer[NODE_SIZE];
    memset(buffer, 0, NODE_SIZE);
    
    file_.seekg(file_pos);
    file_.read(buffer, NODE_SIZE);
    node.Deserialize(buffer);
}

// ============ Search Operations ============

bool BPlusTree::Search(int32_t key, uint64_t& value) {
    if (num_nodes_ == 0) return false;
    return SearchInternal(root_index_, key, value);
}

bool BPlusTree::SearchInternal(uint32_t node_index, int32_t key, uint64_t& value) {
    BTreeNode node;
    ReadNode(node_index, node);
    
    // Binary search for key
    int pos = FindKeyPosition(node, key);
    
    if (pos < node.num_keys && node.keys[pos] == key) {
        if (node.is_leaf) {
            value = node.values[pos];
            return true;
        } else {
            // In internal nodes, key means "go to right child"
            // Search in child pointer at pos+1
            return SearchInternal(node.values[pos + 1], key, value);
        }
    }
    
    if (node.is_leaf) {
        return false;
    }
    
    // Search in appropriate child
    return SearchInternal(node.values[pos], key, value);
}

// ============ Insert Operations ============

bool BPlusTree::Insert(int32_t key, uint64_t value) {
    // Check if tree is empty
    if (num_nodes_ == 0) {
        BTreeNode root;
        root.is_leaf = true;
        root_index_ = AllocateNode();
        WriteNode(root_index_, root);
    }
    
    BTreeNode root;
    ReadNode(root_index_, root);
    
    // If root is full, split it
    if (root.num_keys == MAX_KEYS) {
        // Create new root
        uint32_t new_root_index = AllocateNode();
        BTreeNode new_root;
        new_root.is_leaf = false;
        new_root.num_keys = 0;
        new_root.values[0] = root_index_;  // Left child is old root
        WriteNode(new_root_index, new_root);
        
        // Split the old root
        root_index_ = new_root_index;
        SplitChild(root_index_, 0);  // Split first child (old root)
        
        // Save updated header
        SaveHeader();
    }
    
    return InsertNonFull(root_index_, key, value);
}

int BPlusTree::FindKeyPosition(const BTreeNode& node, int32_t key) {
    int left = 0, right = node.num_keys - 1;
    
    // Binary search
    while (left <= right) {
        int mid = (left + right) / 2;
        if (node.keys[mid] == key) {
            return mid;
        } else if (node.keys[mid] < key) {
            left = mid + 1;
        } else {
            right = mid - 1;
        }
    }
    
    // Return insertion position
    return left;
}

bool BPlusTree::InsertNonFull(uint32_t node_index, int32_t key, uint64_t value) {
    BTreeNode node;
    ReadNode(node_index, node);
    
    int pos = FindKeyPosition(node, key);
    
    if (node.is_leaf) {
        // Check for duplicate
        if (pos < node.num_keys && node.keys[pos] == key) {
            return false;  // Duplicate key
        }
        
        // Shift keys and values to make room
        // Safe: we know node.num_keys < MAX_KEYS
        for (int i = node.num_keys; i > pos; i--) {
            node.keys[i] = node.keys[i - 1];
            node.values[i] = node.values[i - 1];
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
    
    // If child is full, split it first
    if (child.num_keys == MAX_KEYS) {
        SplitChild(node_index, pos);
        
        // Re-read node after split
        ReadNode(node_index, node);
        
        // Determine which child to descend into
        if (key > node.keys[pos]) {
            pos++;
        }
    }
    
    // Re-read the correct child (might have changed after split)
    child_index = node.values[pos];
    
    return InsertNonFull(child_index, key, value);
}

void BPlusTree::SplitChild(uint32_t parent_index, uint32_t child_pos) {
    BTreeNode parent;
    ReadNode(parent_index, parent);
    
    uint32_t child_index = parent.values[child_pos];
    BTreeNode child;
    ReadNode(child_index, child);
    
    // Create new node for the right half
    uint32_t new_child_index = AllocateNode();
    BTreeNode new_child;
    new_child.is_leaf = child.is_leaf;
    
    // Calculate split point
    uint32_t mid = MAX_KEYS / 2;
    
    if (child.is_leaf) {
        // For leaf nodes: keep 'mid' keys in left, rest in right
        // Promote the first key of right node
        new_child.num_keys = child.num_keys - mid;
        
        memcpy(new_child.keys, child.keys + mid, new_child.num_keys * sizeof(int32_t));
        memcpy(new_child.values, child.values + mid, new_child.num_keys * sizeof(uint64_t));
        
        // Update leaf links
        new_child.next_leaf = child.next_leaf;
        child.next_leaf = new_child_index;
        
        // Reduce left child size
        child.num_keys = mid;
        
        // Key to promote is first key of right child
        int32_t promoted_key = new_child.keys[0];
        
        // Insert promoted key and new child into parent
        // Shift parent keys and children to make room
        for (int i = parent.num_keys; i > child_pos; i--) {
            parent.keys[i] = parent.keys[i - 1];
            parent.values[i + 1] = parent.values[i];
        }
        
        parent.keys[child_pos] = promoted_key;
        parent.values[child_pos + 1] = new_child_index;
        parent.num_keys++;
        
    } else {
        // For internal nodes: skip the middle key (it gets promoted)
        int32_t promoted_key = child.keys[mid];
        
        new_child.num_keys = child.num_keys - mid - 1;
        
        // Copy keys after the middle key
        memcpy(new_child.keys, child.keys + mid + 1, new_child.num_keys * sizeof(int32_t));
        
        // Copy children after the split
        memcpy(new_child.values, child.values + mid + 1, 
               (new_child.num_keys + 1) * sizeof(uint64_t));
        
        // Reduce left child
        child.num_keys = mid;
        
        // Insert promoted key and new child into parent
        for (int i = parent.num_keys; i > child_pos; i--) {
            parent.keys[i] = parent.keys[i - 1];
            parent.values[i + 1] = parent.values[i];
        }
        
        parent.keys[child_pos] = promoted_key;
        parent.values[child_pos + 1] = new_child_index;
        parent.num_keys++;
    }
    
    // Write all modified nodes
    WriteNode(child_index, child);
    WriteNode(new_child_index, new_child);
    WriteNode(parent_index, parent);
}

// ============ Delete Operations (Simplified) ============

bool BPlusTree::Remove(int32_t key) {
    uint64_t value;
    if (!Search(key, value)) {
        return false;
    }
    
    // Find leaf containing the key
    uint32_t current_index = root_index_;
    BTreeNode node;
    
    while (true) {
        ReadNode(current_index, node);
        
        int pos = FindKeyPosition(node, key);
        
        if (node.is_leaf) {
            if (pos < node.num_keys && node.keys[pos] == key) {
                // Remove key by shifting
                for (uint32_t i = pos; i < node.num_keys - 1; i++) {
                    node.keys[i] = node.keys[i + 1];
                    node.values[i] = node.values[i + 1];
                }
                node.num_keys--;
                WriteNode(current_index, node);
                return true;
            }
            return false;
        }
        
        // Navigate to child
        if (pos < node.num_keys && node.keys[pos] == key) {
            current_index = node.values[pos + 1];
        } else {
            current_index = node.values[pos];
        }
    }
}

// ============ Range Search ============

std::vector<std::pair<int32_t, uint64_t>> BPlusTree::RangeSearch(int32_t start, int32_t end) {
    std::vector<std::pair<int32_t, uint64_t>> results;
    
    if (num_nodes_ == 0) return results;
    
    // Find the leaf containing start key
    uint32_t current_index = root_index_;
    BTreeNode node;
    
    while (true) {
        ReadNode(current_index, node);
        
        if (node.is_leaf) break;
        
        int pos = 0;
        while (pos < node.num_keys && node.keys[pos] < start) {
            pos++;
        }
        current_index = node.values[pos];
    }
    
    // Traverse leaves sequentially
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

// ============ Debug ============

void BPlusTree::Print() {
    if (num_nodes_ == 0) {
        std::cout << "Empty tree\n";
        return;
    }
    
    std::cout << "B+Tree (root=" << root_index_ << "):\n";
    
    // Find leftmost leaf
    uint32_t current_index = root_index_;
    BTreeNode node;
    
    while (true) {
        ReadNode(current_index, node);
        if (node.is_leaf) break;
        current_index = node.values[0];
    }
    
    // Print all leaves
    int leaf_count = 0;
    while (true) {
        std::cout << "  Leaf " << leaf_count++ << " [" << current_index << "]: ";
        for (uint32_t i = 0; i < node.num_keys; i++) {
            std::cout << node.keys[i] << "→" << node.values[i] << " ";
        }
        std::cout << "\n";
        
        if (node.next_leaf == 0) break;
        current_index = node.next_leaf;
        ReadNode(current_index, node);
    }
}

} // namespace PrakharDB