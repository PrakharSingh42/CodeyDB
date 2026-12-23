#pragma once
#include <filesystem>
#include <unistd.h>
#include <functional>
#include <iostream>
#include <string>
#include <vector>
#include "../src/common.h"
#include "../src/engine.h"

struct TestCase {
    const char* name;
    std::function<void()> run;
};

inline std::vector<TestCase>& Tests() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Register {
    Register(const char* name, std::function<void()> run) { Tests().push_back({name, run}); }
};

#define TEST(name)                                  \
    static void name();                             \
    static Register register_##name(#name, name);   \
    static void name()

#define CHECK(condition)                                                                   \
    do {                                                                                   \
        if (!(condition)) {                                                                \
            throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + \
                                     ": " #condition);                                     \
        }                                                                                  \
    } while (0)

#define CHECK_ERROR(statement)                       \
    do {                                             \
        bool threw = false;                          \
        try {                                        \
            statement;                               \
        } catch (const codeydb::DbError&) {          \
            threw = true;                            \
        }                                            \
        CHECK(threw);                                \
    } while (0)

struct TempDir {
    std::string path;
    TempDir() {
        static int n = 0;
        auto p = std::filesystem::temp_directory_path() /
                 ("codeydb_test_" + std::to_string(getpid()) + "_" + std::to_string(n++));
        std::filesystem::remove_all(p);
        path = p.string();
    }
    ~TempDir() { std::filesystem::remove_all(path); }
};

// Small pool and no fsync keep tests fast and exercise eviction
inline codeydb::EngineOptions TestOptions(size_t pool = 8) {
    codeydb::EngineOptions o;
    o.pool_pages = pool;
    o.sync = false;
    return o;
}

using Rows = std::vector<std::vector<std::string>>;
