#pragma once
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace codeydb {

// A user-facing error: the statement failed, the database is still usable.
struct DbError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

template <typename T> T Load(const char* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
template <typename T> void Store(char* p, T v) { std::memcpy(p, &v, sizeof(T)); }
template <typename T> void Append(std::string& out, T v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

// Damaged data must become an error, never an out-of-bounds read
inline void Require(bool condition) {
    if (!condition) throw DbError("Database file is damaged");
}

// Bounds-checked sequential decoding of a stored record
class Cursor {
public:
    explicit Cursor(const std::string& data) : p_(data.data()), end_(data.data() + data.size()) {}
    template <typename T> T Get() {
        Require(static_cast<size_t>(end_ - p_) >= sizeof(T));
        T v = Load<T>(p_);
        p_ += sizeof(T);
        return v;
    }
    std::string String() {
        uint32_t n = Get<uint32_t>();
        Require(static_cast<size_t>(end_ - p_) >= n);
        std::string s(p_, n);
        p_ += n;
        return s;
    }

private:
    const char* p_;
    const char* end_;
};

// CRC-32 (IEEE), used to detect torn or corrupted writes
inline uint32_t Crc32(const char* data, size_t n) {
    static const auto table = [] {
        struct { uint32_t t[256]; } s{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            s.t[i] = c;
        }
        return s;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table.t[(c ^ static_cast<unsigned char>(data[i])) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

} // namespace codeydb
