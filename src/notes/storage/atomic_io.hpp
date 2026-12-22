#pragma once

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace inkcanvas::storage_detail {

// Sync before replacing the old file so a power cut can't leave a partial write.
inline bool syncFile(int fd) {
    while (::fsync(fd) != 0) {
        if (errno == EINTR) continue;
        return errno == EINVAL || errno == ENOTSUP || errno == EOPNOTSUPP;
    }
    return true;
}

inline bool syncDirectory(const std::string& dir) {
    int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    bool synced = syncFile(fd);
    return ::close(fd) == 0 && synced;
}

class AtomicFile {
public:
    explicit AtomicFile(const std::string& path) : path_(path), tmp_(path + ".tmp") {
        std::error_code ec;
        std::filesystem::path p(path);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
        ::unlink(tmp_.c_str());
        fd_ = ::open(tmp_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC
#ifdef O_NOFOLLOW
                               | O_NOFOLLOW
#endif
                               , 0644);
    }
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;
    ~AtomicFile() {
        if (fd_ >= 0) {
            ::close(fd_);
            ::unlink(tmp_.c_str());
        }
    }

    bool write(const void* data, size_t n) {
        auto* p = static_cast<const char*>(data);
        while (fd_ >= 0 && n > 0) {
            ssize_t w = ::write(fd_, p, n);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) return ok_ = false;
            p += w;
            n -= size_t(w);
        }
        return ok_ = ok_ && fd_ >= 0;
    }
    bool write(std::string_view s) { return write(s.data(), s.size()); }

    bool commit() {
        if (fd_ < 0) return false;
        bool good = ok_ && syncFile(fd_);
        good = (::close(fd_) == 0) && good;
        fd_ = -1;
        if (!good || ::rename(tmp_.c_str(), path_.c_str()) != 0) {
            ::unlink(tmp_.c_str());
            return false;
        }
        // Sync the rename too, if the filesystem supports directory fsync.
        std::string dir = std::filesystem::path(path_).parent_path().string();
        return syncDirectory(dir);
    }

private:
    std::string path_, tmp_;
    int fd_ = -1;
    bool ok_ = true;
};

inline bool writeTextAtomic(const std::string& path, const std::string& content) {
    AtomicFile out(path);
    return out.write(content) && out.commit();
}

inline bool readFile(const std::string& path, std::string& out, size_t maxBytes) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_size >= 0 && uint64_t(st.st_size) <= maxBytes;
    if (ok) {
        out.resize(size_t(st.st_size));
        size_t got = 0;
        while (got < out.size()) {
            ssize_t r = ::read(fd, out.data() + got, out.size() - got);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            got += size_t(r);
        }
        ok = got == out.size();
        out.resize(got);
    }
    ::close(fd);
    return ok;
}

inline std::string cleanName(std::string value) {
    for (char& ch : value)
        if (static_cast<unsigned char>(ch) < 32) ch = ' ';
    size_t start = value.find_first_not_of(' ');
    if (start == std::string::npos) return {};
    size_t end = value.find_last_not_of(' ');
    value = value.substr(start, end - start + 1);
    if (value.size() > 48) {
        size_t len = 48;
        while (len > 0 && (static_cast<uint8_t>(value[len]) & 0xC0u) == 0x80u) --len;
        value.resize(len);
        while (!value.empty() && value.back() == ' ') value.pop_back();
    }
    return value;
}

} // namespace inkcanvas::storage_detail
