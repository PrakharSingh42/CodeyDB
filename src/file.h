#pragma once
#include <cstdint>
#include <string>

namespace codeydb {

// Thrown by the fault injector to simulate the process dying during a write
struct SimulatedCrash {};

// Test hook: after `writes_left` more writes, the next one is torn in half and
// every later one fails. A negative value disables it.
struct FaultInjector {
    static long writes_left;
};

// Thin wrapper over a POSIX file descriptor
class File {
public:
    File(const std::string& path, bool sync);
    ~File();
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    size_t Read(uint64_t offset, char* out, size_t n) const;  // returns bytes read
    void Write(uint64_t offset, const char* data, size_t n);
    void Sync();
    uint64_t Size() const;
    void Truncate(uint64_t size);
    bool TryLock();  // exclusive advisory lock, released when the file closes

private:
    int fd_;
    bool sync_;
};

// Atomically replace `path` with `contents` (write temp file, sync, rename)
void ReplaceFile(const std::string& path, const std::string& contents, bool sync);

} // namespace codeydb
