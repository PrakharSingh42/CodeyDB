#include "file.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include "common.h"

namespace codeydb {

long FaultInjector::writes_left = -1;

static std::string Why(const std::string& what) { return what + ": " + std::strerror(errno); }

File::File(const std::string& path, bool sync) : sync_(sync) {
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT, 0644);
    if (fd_ < 0) throw DbError(Why("Cannot open " + path));
}

File::~File() { ::close(fd_); }

size_t File::Read(uint64_t offset, char* out, size_t n) const {
    size_t done = 0;
    while (done < n) {
        ssize_t r = ::pread(fd_, out + done, n - done, static_cast<off_t>(offset + done));
        if (r < 0) throw DbError(Why("Read failed"));
        if (r == 0) break;
        done += static_cast<size_t>(r);
    }
    return done;
}

void File::Write(uint64_t offset, const char* data, size_t n) {
    bool crash = false;
    if (FaultInjector::writes_left == 0) {
        crash = true;
        n /= 2;  // torn write
        FaultInjector::writes_left = -2;
    } else if (FaultInjector::writes_left == -2) {
        throw SimulatedCrash();
    } else if (FaultInjector::writes_left > 0) {
        FaultInjector::writes_left--;
    }
    size_t done = 0;
    while (done < n) {
        ssize_t w = ::pwrite(fd_, data + done, n - done, static_cast<off_t>(offset + done));
        if (w <= 0) throw DbError(Why("Write failed"));
        done += static_cast<size_t>(w);
    }
    if (crash) throw SimulatedCrash();
}

void File::Sync() {
    if (!sync_) return;
#ifdef F_FULLFSYNC
    if (::fcntl(fd_, F_FULLFSYNC) == 0) return;  // macOS: fsync alone does not flush the drive
#endif
    if (::fsync(fd_) != 0) throw DbError(Why("Sync failed"));
}

uint64_t File::Size() const {
    struct stat st;
    if (::fstat(fd_, &st) != 0) throw DbError(Why("Stat failed"));
    return static_cast<uint64_t>(st.st_size);
}

void File::Truncate(uint64_t size) {
    if (::ftruncate(fd_, static_cast<off_t>(size)) != 0) throw DbError(Why("Truncate failed"));
}

bool File::TryLock() { return ::flock(fd_, LOCK_EX | LOCK_NB) == 0; }

void ReplaceFile(const std::string& path, const std::string& contents, bool sync) {
    const std::string temp = path + ".tmp";
    {
        File f(temp, sync);
        f.Truncate(0);
        f.Write(0, contents.data(), contents.size());
        f.Sync();
    }
    std::filesystem::rename(temp, path);
    if (sync) {
        auto dir = std::filesystem::path(path).parent_path();
        int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY);
        if (fd >= 0) {
            ::fsync(fd);  // make the rename itself durable
            ::close(fd);
        }
    }
}

} // namespace codeydb
