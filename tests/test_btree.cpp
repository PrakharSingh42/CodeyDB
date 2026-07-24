#include "test_runner.h"
#include "../src/btree.h"
#include <cassert>
#include <filesystem>

bool test_insert_and_search() {
    PrakharDB::BPlusTree tree("test_tree.idx");
    
    // Insert 1000 key-value pairs
    for (int i = 0; i < 1000; i++) {
        tree.Insert(i, i * 100);
    }
    
    // Verify all can be found
    for (int i = 0; i < 1000; i++) {
        uint64_t value;
        if (!tree.Search(i, value) || value != i * 100) {
            return false;
        }
    }
    
    return true;
}

bool test_range_search() {
    PrakharDB::BPlusTree tree("test_range.idx");
    
    // Insert sorted data
    for (int i = 0; i < 100; i++) {
        tree.Insert(i, i * 10);
    }
    
    // Range search
    auto results = tree.RangeSearch(25, 50);
    if (results.size() != 26) return false;
    if (results[0].first != 25) return false;
    if (results[25].first != 50) return false;
    
    return true;
}

bool test_delete() {
    PrakharDB::BPlusTree tree("test_delete.idx");
    
    tree.Insert(42, 100);
    tree.Remove(42);
    
    uint64_t value;
    return !tree.Search(42, value);  // Should not find deleted key
}

bool test_duplicate_prevention() {
    PrakharDB::BPlusTree tree("test_dup.idx");
    
    tree.Insert(1, 100);
    return !tree.Insert(1, 200);  // Should fail
}

// Register all tests
void register_btree_tests(TestRunner& runner) {
    runner.add_test("B+Tree Insert and Search", test_insert_and_search);
    runner.add_test("B+Tree Range Search", test_range_search);
    runner.add_test("B+Tree Delete", test_delete);
    runner.add_test("B+Tree Duplicate Prevention", test_duplicate_prevention);
}