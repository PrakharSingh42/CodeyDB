#pragma once
#include <iostream>
#include <vector>
#include <functional>
#include <string>

class TestRunner {
private:
    struct TestCase {
        std::string name;
        std::function<bool()> test_func;
    };
    std::vector<TestCase> tests;
    int passed = 0;
    int failed = 0;

public:
    void add_test(const std::string& name, std::function<bool()> func) {
        tests.push_back({name, func});
    }
    
    void run_all() {
        std::cout << "\n╔══════════════════════════════════════╗\n";
        std::cout << "║      PrakharDB Test Suite            ║\n";
        std::cout << "╚══════════════════════════════════════╝\n\n";
        
        for (auto& test : tests) {
            std::cout << "Testing: " << test.name << "... ";
            if (test.test_func()) {
                std::cout << "✅ PASSED\n";
                passed++;
            } else {
                std::cout << "❌ FAILED\n";
                failed++;
            }
        }
        
        std::cout << "\n═══════════════════════════════════════\n";
        std::cout << "Results: " << passed << " passed, " 
                  << failed << " failed\n";
        std::cout << "═══════════════════════════════════════\n";
    }
};