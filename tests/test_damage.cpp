#include <fstream>
#include <random>
#include "test.h"

using namespace codeydb;

namespace {
std::string ReadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void WriteFile(const std::string& path, const std::string& data) {
    std::ofstream(path, std::ios::binary | std::ios::trunc) << data;
}

// Build a database, then checkpoint so everything is in the data file
void Build(const std::string& dir) {
    EngineOptions options = TestOptions();
    options.max_keys = 4;
    Engine db(dir, options);
    db.Execute("CREATE TABLE t (id INT, v TEXT)");
    for (int i = 0; i < 40; i++) db.Execute("INSERT INTO t VALUES (" + std::to_string(i) + ", 'value')");
    db.Execute("UPDATE t SET v = 'new' WHERE id = 3");
    db.Checkpoint();
}

void UseEverything(const std::string& dir) {
    Engine db(dir, TestOptions());
    db.Execute("SELECT * FROM t");
    db.Execute("HISTORY t WHERE id = 3");
    db.Execute("TAIL t");
    db.StateJson("t");
    db.Execute("INSERT INTO t VALUES (99, 'x')");
}
} // namespace

// Damage that keeps a valid checksum must give an error or a result, never a crash.
// Run under sanitizers this also catches out-of-bounds reads.
TEST(RandomDamageNeverCrashes) {
    TempDir dir;
    Build(dir.path);
    const std::string original = ReadFile(dir.path + "/codey.db");
    const std::string log = ReadFile(dir.path + "/codey.wal");
    std::mt19937 random(3);
    int detected = 0;
    for (int round = 0; round < 400; round++) {
        std::string damaged = original;
        size_t page = random() % (damaged.size() / PAGE_SIZE) * PAGE_SIZE;
        for (int i = 0, n = 1 + random() % 16; i < n; i++) {
            size_t at = 12 + random() % (random() % 2 ? 48 : PAGE_SIZE - 12);
            damaged[page + at] = static_cast<char>(random());
        }
        Store<uint32_t>(&damaged[page], Crc32(damaged.data() + page + 4, PAGE_SIZE - 4));
        WriteFile(dir.path + "/codey.db", damaged);
        WriteFile(dir.path + "/codey.wal", log);
        try {
            UseEverything(dir.path);
        } catch (const DbError&) {
            detected++;
        }
    }
    CHECK(detected > 0);
}

TEST(WipedMetaPageIsNotReinitialised) {
    TempDir dir;
    Build(dir.path);
    std::string data = ReadFile(dir.path + "/codey.db");
    data.replace(0, PAGE_SIZE, PAGE_SIZE, '\0');
    WriteFile(dir.path + "/codey.db", data);
    CHECK_ERROR(Engine(dir.path, TestOptions()));
    CHECK(ReadFile(dir.path + "/codey.db") == data);
}
