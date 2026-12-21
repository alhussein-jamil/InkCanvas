#pragma once

#include "canvas.hpp"
#include "document.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <memory>
#include <unordered_map>
#include <sstream>
#include <string>
#include <thread>
#include <string_view>
#include <vector>
#include <unordered_set>

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#endif

namespace inkcanvas {

// Note files and standalone SVG and PNG exports.
class Storage {
    struct LegacyStrokePoint {
        float x, y;
        uint16_t pressure, dt_ms;
    };
    static_assert(sizeof(LegacyStrokePoint) == 12);
    static_assert(sizeof(StrokePoint) == 24);

    static bool validPoint(const StrokePoint& p) {
        return saneCoord(p.x) && saneCoord(p.y) && p.pressure <= 4095 &&
               p.tilt_x >= -9000 && p.tilt_x <= 9000 &&
               p.tilt_y >= -9000 && p.tilt_y <= 9000 && p.timestamp_us >= 0;
    }

    static std::string foldAscii(std::string value) {
        for (char& ch : value)
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        return value;
    }

    static std::vector<std::string> normalizeFolders(const std::vector<std::string>& input) {
        std::vector<std::string> out;
        std::unordered_set<std::string> seen;
        out.reserve(input.size());
        for (const auto& raw : input) {
            std::string name = cleanName(raw);
            if (!name.empty() && seen.insert(name).second)
                out.push_back(std::move(name));
        }
        std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
            std::string fa = foldAscii(a);
            std::string fb = foldAscii(b);
            if (fa != fb) return fa < fb;
            return a < b;
        });
        return out;
    }

public:
    static constexpr uint32_t kMagic = 0x434B4E49u; // "INKC"
    static constexpr uint32_t kVersion = 5;
    static constexpr uint32_t kDocumentMagic = 0x42444E49u; // "INDB"
    static constexpr uint32_t kDocumentVersion = 1;
    static constexpr uint32_t kThumbMagic = 0x544B4E49u; // "INKT"
    static constexpr uint32_t kMaxStrokePoints = Canvas::maxStrokePoints;
    static constexpr uint32_t kMaxStrokes = Canvas::maxStrokes;
    static constexpr size_t kMaxFileBytes = size_t(1) << 30;
    // Wider than Camera::kWorldLimit so notes saved by older builds still load.
    static constexpr float kMaxCoord = Stroke::coordinateLimit;
    static constexpr int kThumbW = 180;
    static constexpr int kThumbH = 240;

    static bool saneCoord(float v) { return std::isfinite(v) && std::abs(v) < kMaxCoord; }

    // Sync before replacing the old file so a power cut can't leave a partial write.
    static bool syncFile(int fd) {
        while (::fsync(fd) != 0) {
            if (errno == EINTR) continue;
            return errno == EINVAL || errno == ENOTSUP || errno == EOPNOTSUPP;
        }
        return true;
    }

    static bool syncDirectory(const std::string& dir) {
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

    static bool writeTextAtomic(const std::string& path, const std::string& content) {
        AtomicFile out(path);
        return out.write(content) && out.commit();
    }

    static std::string cleanName(std::string value) {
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

    static constexpr size_t folderRegistryLimit = 1024 * 1024;

private:
    static bool readFolderRegistry(const std::string& dir, std::string& bytes) {
        const auto path = dir + "/folders";
        if (readFile(path, bytes, folderRegistryLimit)) return true;
        struct stat st {};
        bytes.clear();
        return ::lstat(path.c_str(), &st) < 0 && errno == ENOENT;
    }

public:
    static std::vector<std::string> loadFolders(const std::string& dir, bool* ok = nullptr) {
        std::string bytes;
        const bool readable = readFolderRegistry(dir, bytes);
        if (ok) *ok = readable;
        if (!readable || bytes.empty()) return {};
        std::vector<std::string> raw;
        size_t pos = 0;
        while (pos <= bytes.size()) {
            size_t nl = bytes.find('\n', pos);
            size_t end = (nl == std::string::npos) ? bytes.size() : nl;
            std::string line = bytes.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            raw.push_back(std::move(line));
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        return normalizeFolders(raw);
    }

    static bool saveFolders(const std::string& dir, const std::vector<std::string>& folders) {
        // Never overwrite an unreadable registry with a partial list from sidecars.
        std::string body;
        if (!readFolderRegistry(dir, body)) return false;
        body.clear();
        auto clean = normalizeFolders(folders);
        for (const auto& name : clean) {
            if (name.size() + 1 > folderRegistryLimit - body.size()) return false;
            body += name;
            body.push_back('\n');
        }
        return writeTextAtomic(dir + "/folders", body);
    }

    // Copy bytes through the stroke table on the UI thread. Share item payloads and write on the worker.
    struct NotebookSnapshot {
        std::string head;
        std::vector<BoardItem> items;
        bool valid = true;
    };

    static NotebookSnapshot snapshot(const Canvas& canvas) {
        NotebookSnapshot snap;
        snap.items = canvas.items;
        if (canvas.bookmarks.size() > 1024 || canvas.strokeCount() > kMaxStrokes ||
            !saneCoord(canvas.camera.x) || !saneCoord(canvas.camera.y) ||
            !std::isfinite(canvas.camera.zoom) ||
            canvas.camera.zoom < Camera::kMinZoom || canvas.camera.zoom > Camera::kMaxZoom ||
            canvas.items.size() > Canvas::maxItems) {
            snap.valid = false;
            return snap;
        }
        for (const auto& bm : canvas.bookmarks) {
            if (bm.name.size() > 512 || !saneCoord(bm.cam_x) || !saneCoord(bm.cam_y) ||
                !std::isfinite(bm.zoom)) {
                snap.valid = false;
                return snap;
            }
        }
        if (canvas.layers.empty() || canvas.layers.size() > 64 ||
            !canvas.findLayer(canvas.activeLayerId)) {
            snap.valid = false;
            return snap;
        }
        for (size_t i = 0; i < canvas.layers.size(); ++i) {
            const auto& layer = canvas.layers[i];
            if (layer.id == 0 || layer.name.empty() || layer.name.size() > 64) {
                snap.valid = false;
                return snap;
            }
            for (size_t j = i + 1; j < canvas.layers.size(); ++j)
                if (canvas.layers[j].id == layer.id) {
                    snap.valid = false;
                    return snap;
                }
        }
        size_t itemPixels = 0;
        for (const auto& item : canvas.items) {
            if (!item.bitmap || item.text.size() > 512 ||
                !saneCoord(item.origin.x) || !saneCoord(item.origin.y) ||
                !(item.scale > 0.0f && item.scale <= BoardItem::kMaxScale) ||
                !canvas.findLayer(item.layer_id)) {
                snap.valid = false;
                return snap;
            }
            itemPixels += item.bitmap->pixels.size();
            if (itemPixels > Canvas::maxPixels) {
                snap.valid = false;
                return snap;
            }
        }

        // Validate and count points in draw order (ascending ID).
        std::vector<uint32_t> ordered_ids = canvas.strokeOrder();
        if (!std::is_sorted(ordered_ids.begin(), ordered_ids.end()))
            std::sort(ordered_ids.begin(), ordered_ids.end());

        size_t points = 0;
        std::vector<const Stroke*> strokes;
        strokes.reserve(ordered_ids.size());
        for (uint32_t id : ordered_ids) {
            const Stroke* s = canvas.findStroke(id);
            if (!s) continue;
            if (!s->id || s->id == UINT32_MAX || !s->order || s->order > s->id ||
                s->tool > ToolType::Marker || s->points.empty() || s->points.size() > kMaxStrokePoints ||
                !std::isfinite(s->base_width) || s->base_width < Stroke::minWidth || s->base_width > Stroke::maxWidth ||
                !canvas.findLayer(s->layer_id)) {
                snap.valid = false;
                return snap;
            }
            if (s->points.size() > kMaxFileBytes / sizeof(StrokePoint) - points ||
                !std::all_of(s->points.begin(), s->points.end(), validPoint)) {
                snap.valid = false;
                return snap;
            }
            points += s->points.size();
            strokes.push_back(s);
        }

        std::string& out = snap.head;
        out.reserve(64 + strokes.size() * 23 + points * sizeof(StrokePoint));
        auto put = [&](const auto& v) { out.append(reinterpret_cast<const char*>(&v), sizeof(v)); };

        put(kMagic);
        put(kVersion);
        put(canvas.camera.x);
        put(canvas.camera.y);
        put(canvas.camera.zoom);
        put(static_cast<uint8_t>(canvas.bg_template));
        put(static_cast<uint32_t>(canvas.bookmarks.size()));
        for (const auto& bm : canvas.bookmarks) {
            put(static_cast<uint32_t>(bm.name.size()));
            out += bm.name;
            put(bm.cam_x);
            put(bm.cam_y);
            put(bm.zoom);
        }
        put(canvas.activeLayerId);
        put(static_cast<uint32_t>(canvas.layers.size()));
        for (const auto& layer : canvas.layers) {
            put(layer.id);
            put(static_cast<uint32_t>(layer.name.size()));
            out += layer.name;
            put(uint8_t(layer.visible));
            put(uint8_t(layer.locked));
        }

        put(static_cast<uint32_t>(strokes.size()));
        for (const Stroke* s : strokes) {
            put(s->id);
            put(static_cast<uint8_t>(s->tool));
            put(s->gray);
            put(s->base_width);
            put(s->layer_id);
            put(uint8_t(s->polyline));
            put(s->order);
            put(static_cast<uint32_t>(s->points.size()));
            out.append(reinterpret_cast<const char*>(s->points.data()), s->points.size() * sizeof(StrokePoint));
        }
        return snap;
    }

    // One wire layout for sizing, fingerprinting and streaming. Large bitmaps
    // stay in their shared buffers throughout the save.
    template<class Write>
    static bool emitSnapshot(const NotebookSnapshot& snap, Write write) {
        if (!snap.valid || snap.head.empty() || !write(snap.head.data(), snap.head.size())) return false;
        auto put = [&](const auto& v) { return write(&v, sizeof(v)); };
        if (!put(uint32_t(snap.items.size()))) return false;
        for (const auto& item : snap.items) {
            if (!put(item.origin.x) || !put(item.origin.y) || !put(item.scale) ||
                !put(item.layer_id) || !put(uint32_t(item.text.size()))) return false;
            if (!item.text.empty()) {
                if (!write(item.text.data(), item.text.size())) return false;
            } else if (!item.bitmap || !put(uint32_t(item.bitmap->width)) ||
                       !put(uint32_t(item.bitmap->height)) ||
                       !write(item.bitmap->pixels.data(), item.bitmap->pixels.size())) return false;
        }
        return true;
    }

    static size_t snapshotSize(const NotebookSnapshot& snap, size_t limit = kMaxFileBytes) {
        size_t size = 0;
        bool valid = emitSnapshot(snap, [&](const void*, size_t n) {
            if (n > limit - size) return false;
            size += n;
            return true;
        });
        return valid ? size : 0;
    }

    static std::string serializeSnapshot(const NotebookSnapshot& snap) {
        std::string bytes;
        if (auto size = snapshotSize(snap)) {
            bytes.reserve(size);
            emitSnapshot(snap, [&](const void* ptr, size_t n) {
                bytes.append(static_cast<const char*>(ptr), n);
                return true;
            });
        }
        return bytes;
    }

    static bool writeSnapshot(const std::string& path, const NotebookSnapshot& snap) {
        if (!snapshotSize(snap)) return false;
        AtomicFile out(path);
        return emitSnapshot(snap, [&](const void* p, size_t n) { return out.write(p, n); }) && out.commit();
    }

    static bool saveNotebook(const std::string& path, const Canvas& canvas) {
        return writeSnapshot(path, snapshot(canvas));
    }

    static bool readFile(const std::string& path, std::string& out, size_t maxBytes) {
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

    static bool loadNotebook(const std::string& path, Canvas& canvas) {
        std::string bytes;
        // Bounded by the format limits below: 64 images of <= 12 MiB pixels plus ink.
        if (!readFile(path, bytes, kMaxFileBytes)) return false;
        return parseNotebook(bytes, canvas, true);
    }

    struct PageSnapshot {
        uint32_t id;
        std::string name;
        std::shared_ptr<const NotebookSnapshot> note;
        std::shared_ptr<const std::string> encoded;

        PageSnapshot(uint32_t id, std::string name, NotebookSnapshot value)
            : id(id), name(std::move(name)),
              note(std::make_shared<const NotebookSnapshot>(std::move(value))) {}
    };

    struct DocumentSnapshot {
        std::vector<PageSnapshot> pages;
        size_t active = 0;
    };

    static PageSnapshot capturePage(const NotebookPage& page) {
        PageSnapshot copy(page.id, page.name, page.encoded ? NotebookSnapshot{} : snapshot(page.canvas));
        copy.encoded = page.encoded;
        return copy;
    }

    static DocumentSnapshot snapshotDocument(const NotebookDocument& document) {
        DocumentSnapshot result;
        result.active = document.active;
        result.pages.reserve(document.pages.size());
        for (const auto& page : document.pages)
            result.pages.push_back(capturePage(page));
        return result;
    }

    // Only the checked-out page can change. Drop its reference before editing.
    // The writer owns its own references, including when a job is superseded.
    class InactivePages {
        std::unordered_map<uint32_t, PageSnapshot> cached;
        size_t used = 0;
        size_t limit;
    public:
        explicit InactivePages(size_t bytes = 40 * 1024 * 1024) : limit(bytes) {}
        void clear() { cached.clear(); used = 0; }
        void checkout(uint32_t id) {
            auto it = cached.find(id);
            if (it == cached.end()) return;
            used -= it->second.note->head.capacity();
            cached.erase(it);
        }
        DocumentSnapshot capture(const NotebookDocument& doc) {
            DocumentSnapshot result;
            result.active = doc.active;
            result.pages.reserve(doc.pages.size());
            for (const auto& page : doc.pages) {
                if (page.encoded) {
                    result.pages.push_back(capturePage(page));
                    continue;
                }
                bool active = &page == doc.activePage();
                if (active) checkout(page.id);
                auto it = cached.find(page.id);
                if (it != cached.end()) {
                    auto& copy = result.pages.emplace_back(it->second);
                    copy.name = page.name;
                    continue;
                }
                auto& copy = result.pages.emplace_back(page.id, page.name, snapshot(page.canvas));
                // Avoid keeping deleted bitmaps alive after crossing the cache budget.
                size_t bytes = copy.note->head.capacity();
                if (!active && copy.note->valid && copy.note->items.empty() && bytes <= limit - used) {
                    cached.emplace(page.id, copy);
                    used += bytes;
                }
            }
            return result;
        }
    };

    static bool saveDocument(const std::string& path, const NotebookDocument& document) {
        return writeDocument(path, snapshotDocument(document));
    }

    static bool writeDocument(const std::string& path, const DocumentSnapshot& document) {
        if (document.pages.empty() || document.pages.size() > 512 ||
            document.active >= document.pages.size())
            return false;
        std::unordered_set<uint32_t> ids;
        AtomicFile out(path);
        size_t remaining = kMaxFileBytes;
        auto write = [&](const void* bytes, size_t size) {
            if (size > remaining) return false;
            remaining -= size;
            return out.write(bytes, size);
        };
        auto put = [&](const auto& v) { return write(&v, sizeof(v)); };
        if (!put(kDocumentMagic) || !put(kDocumentVersion)) return false;
        if (!put(static_cast<uint32_t>(document.pages.size())) ||
            !put(static_cast<uint32_t>(document.active))) return false;
        for (const auto& page : document.pages) {
            if (!page.id || !ids.insert(page.id).second || page.name.empty() || page.name.size() > 512) return false;
            if (!put(page.id) ||
                !put(static_cast<uint32_t>(page.name.size())) ||
                !write(page.name.data(), page.name.size())) return false;
            if (page.encoded) {
                const auto& bytes = *page.encoded;
                if (bytes.empty() || bytes.size() > kMaxFileBytes ||
                    !put(static_cast<uint32_t>(bytes.size())) || !write(bytes.data(), bytes.size())) return false;
                continue;
            }
            const auto size = snapshotSize(*page.note, remaining);
            if (!size || !put(uint32_t(size)) || !emitSnapshot(*page.note, write)) return false;
        }
        // Version 1 ends with a reserved section count.
        if (!put(uint32_t{0})) return false;
        return out.commit();
    }

    // A checkpoint contains just the edited page. Bind it to the precise
    // document bytes so a replaced or newer notebook cannot inherit old ink.
    static constexpr size_t checkpointLimit = 32 * 1024 * 1024;

    static uint64_t fingerprint(std::string_view bytes, uint64_t hash = 14695981039346656037ULL) {
        for (unsigned char c : bytes) hash = (hash ^ c) * 1099511628211ULL;
        return hash;
    }

    static bool baseFingerprint(const std::string& path, uint64_t& hash) {
        std::ifstream input(path, std::ios::binary);
        if (!input) return false;
        std::array<char, 32768> chunk;
        size_t remaining = kMaxFileBytes;
        hash = fingerprint({});
        while (input) {
            input.read(chunk.data(), chunk.size());
            size_t count = input.gcount();
            if (count > remaining) return false;
            remaining -= count;
            hash = fingerprint({chunk.data(), count}, hash);
        }
        return input.eof() && !input.bad() && remaining < kMaxFileBytes;
    }

    static bool writeCheckpoint(const std::string& path, const PageSnapshot& page) {
        uint64_t identity;
        if (page.encoded || !snapshotSize(*page.note, checkpointLimit) ||
            !baseFingerprint(path, identity)) return false;
        uint64_t hash = fingerprint({});
        emitSnapshot(*page.note, [&](const void* p, size_t n) {
            hash = fingerprint({static_cast<const char*>(p), n}, hash);
            return true;
        });
        uint64_t header[] = {identity, page.id, hash};
        AtomicFile out(path + ".journal");
        return out.write(header, sizeof header) &&
               emitSnapshot(*page.note, [&](const void* p, size_t n) { return out.write(p, n); }) &&
               out.commit();
    }

    static bool recoverCheckpoint(const std::string& path, NotebookDocument& doc) {
        uint64_t header[3];
        std::string bytes;
        if (!readFile(path + ".journal", bytes, checkpointLimit + sizeof header) ||
            bytes.size() <= sizeof header || !doc.activePage()) return false;
        std::memcpy(header, bytes.data(), sizeof header);
        auto payload = std::string_view(bytes).substr(sizeof header);
        auto target = std::find_if(doc.pages.begin(), doc.pages.end(),
                                   [&](const auto& page) { return header[1] == page.id; });
        if (target == doc.pages.end() || header[2] != fingerprint(payload)) return false;
        uint64_t identity;
        if (!baseFingerprint(path, identity) || identity != header[0]) return false;
        Canvas recovered;
        if (!parseNotebook(payload, recovered, true)) return false;
        doc.active = size_t(target - doc.pages.begin());
        target->encoded.reset();
        target->canvas = std::move(recovered);
        doc.dirty = true;
        return true;
    }

    // An older standalone page must never replace a damaged notebook.
    static bool openBoard(const std::string& base, NotebookDocument& result, bool compact = false) {
        std::error_code ec;
        if (std::filesystem::exists(base + ".indb", ec))
            return loadDocument(base + ".indb", result, compact);
        NotebookDocument standalone;
        if (ec || !loadNotebook(base + ".inkc", standalone.pages.front().canvas)) return false;
        result = std::move(standalone);
        return true;
    }

    // Validate the envelope as we go. Reuse a single page buffer.
    template<class Visit>
    static bool readPages(const std::string& path, size_t& activeIndex, Visit visit) {
        std::error_code ec;
        auto left = std::filesystem::file_size(path, ec);
        if (ec || left > kMaxFileBytes) return false;
        std::ifstream input(path, std::ios::binary);
        auto read = [&](char* dst, size_t n) {
            if (n > left || !input.read(dst, n)) return false;
            left -= n;
            return true;
        };
        auto word = [&](uint32_t& v) { return read(reinterpret_cast<char*>(&v), sizeof(v)); };
        uint32_t magic, version, count, active;
        if (!word(magic) || magic != kDocumentMagic || !word(version) || version != kDocumentVersion ||
            !word(count) || count == 0 || count > 512 || !word(active) || active >= count) return false;
        activeIndex = active;
        std::unordered_set<uint32_t> ids;
        std::string payload;
        for (size_t i = 0; i < count; ++i) {
            uint32_t id, n;
            if (!word(id) || !id || !ids.insert(id).second || !word(n) || !n || n > 512) return false;
            std::string name(n, '\0');
            if (!read(name.data(), n) || !word(n) || !n || n > left) return false;
            payload.resize(n);
            if (!read(payload.data(), n) || !visit(i, id, std::move(name), payload)) return false;
        }
        uint32_t sections;
        return word(sections) && !sections && !left && input.peek() == EOF;
    }

    static bool loadDocument(const std::string& path, NotebookDocument& document, bool compact = false) {
        NotebookDocument loaded;
        loaded.pages.clear();
        if (!readPages(path, loaded.active, [&](size_t index, uint32_t id, std::string name, std::string& bytes) {
            auto& page = loaded.pages.emplace_back();
            page.id = id;
            page.name = std::move(name);
            // Reject damaged pages before allowing an edit to replace the book.
            if (!parseNotebook(bytes, page.canvas, true)) return false;
            if (compact && index != loaded.active && bytes.size() >= 4096) {
                page.encoded = std::make_shared<const std::string>(std::move(bytes));
                page.canvas = {};
            }
            return true;
        })) return false;
        document = std::move(loaded);
        return true;
    }

    static bool unpack(NotebookPage& page) {
        if (!page.encoded) return true;
        Canvas decoded;
        if (!parseNotebook(*page.encoded, decoded, true)) return false;
        page.canvas = std::move(decoded);
        page.encoded.reset();
        return true;
    }

    // Check counts against the remaining input before allocating.
    static bool parseNotebook(std::string_view bytes, Canvas& canvas, bool withItems) {
        size_t pos = 0;
        auto read = [&](void* dst, size_t n) {
            if (n > bytes.size() - pos) return false;
            std::memcpy(dst, bytes.data() + pos, n);
            pos += n;
            return true;
        };
        auto readPod = [&](auto& v) { return read(&v, sizeof(v)); };
        auto left = [&] { return bytes.size() - pos; };
        auto sane = [](float v) { return saneCoord(v); };

        uint32_t magic = 0, version = 0;
        if (!readPod(magic) || magic != kMagic) return false;
        if (!readPod(version) || (version < 1 || version > kVersion)) return false;

        canvas.resetEmpty();
        if (!readPod(canvas.camera.x) || !readPod(canvas.camera.y) || !readPod(canvas.camera.zoom)) {
            return false;
        }
        if (!sane(canvas.camera.x) || !sane(canvas.camera.y) || !std::isfinite(canvas.camera.zoom)) {
            return false;
        }
        canvas.camera.zoom = std::clamp(canvas.camera.zoom, Camera::kMinZoom, Camera::kMaxZoom);

        uint8_t tpl = 0;
        if (!readPod(tpl) || tpl > static_cast<uint8_t>(TemplateType::Isometric)) return false;
        canvas.bg_template = static_cast<TemplateType>(tpl);

        uint32_t bm_count = 0;
        if (!readPod(bm_count) || bm_count > 1024) return false;
        for (uint32_t i = 0; i < bm_count; ++i) {
            Bookmark bm;
            uint32_t nlen = 0;
            if (!readPod(nlen) || nlen > 512 || nlen > left()) return false;
            bm.name.assign(bytes.data() + pos, nlen);
            pos += nlen;
            if (!readPod(bm.cam_x) || !readPod(bm.cam_y) || !readPod(bm.zoom)) return false;
            if (!sane(bm.cam_x) || !sane(bm.cam_y) || !std::isfinite(bm.zoom)) return false;
            bm.zoom = std::clamp(bm.zoom, Camera::kMinZoom, Camera::kMaxZoom);
            canvas.bookmarks.push_back(std::move(bm));
        }
        if (version >= 3) {
            uint32_t activeLayer = 1, layerCount = 0;
            if (!readPod(activeLayer) || !readPod(layerCount) ||
                layerCount == 0 || layerCount > 64) return false;
            canvas.layers.clear();
            for (uint32_t i = 0; i < layerCount; ++i) {
                LayerInfo layer;
                uint32_t nameLen = 0;
                uint8_t visible = 1, locked = 0;
                if (!readPod(layer.id) || !readPod(nameLen) || nameLen > 64 || nameLen > left())
                    return false;
                layer.name.assign(bytes.data() + pos, nameLen);
                pos += nameLen;
                if (!readPod(visible) || !readPod(locked) ||
                    visible > 1 || locked > 1) return false;
                layer.visible = visible != 0;
                layer.locked = locked != 0;
                if (layer.id == 0) return false;
                for (const auto& existing : canvas.layers)
                    if (existing.id == layer.id) return false;
                canvas.layers.push_back(std::move(layer));
            }
            if (std::find_if(canvas.layers.begin(), canvas.layers.end(),
                             [activeLayer](const LayerInfo& l) { return l.id == activeLayer; }) ==
                canvas.layers.end()) return false;
            canvas.activeLayerId = activeLayer;
        }

        uint32_t scount = 0;
        if (!readPod(scount) || scount > kMaxStrokes) return false;
        std::unordered_set<uint32_t> seen_ids;
        if (scount > left() / 14) return false;
        seen_ids.reserve(scount);
        for (uint32_t i = 0; i < scount; ++i) {
            Stroke s;
            uint8_t tool = 0;
            uint32_t pcount = 0;
            if (!readPod(s.id) || !readPod(tool) || !readPod(s.gray) ||
                !readPod(s.base_width)) return false;
            if (version >= 3 && !readPod(s.layer_id)) return false;
            s.polyline = false;
            if (version >= 4) {
                uint8_t mode;
                if (!readPod(mode) || mode > 1) return false;
                // V4 stores the stroke geometry only. Earlier strokes stack by ID.
                if (version >= 5 && (!readPod(s.order) || !s.order || s.order > s.id)) return false;
                s.polyline = mode != 0;
            }
            if (version >= 4 && (s.base_width < Stroke::minWidth || s.base_width > Stroke::maxWidth))
                return false;
            if (!readPod(pcount) || !pcount || pcount > kMaxStrokePoints ||
                tool > static_cast<uint8_t>(ToolType::Marker) ||
                !std::isfinite(s.base_width) || s.base_width <= 0.0f) {
                return false;
            }
            if (version >= 3) {
                if (size_t(pcount) * sizeof(StrokePoint) > left()) return false;
                if (!canvas.findLayer(s.layer_id)) return false;
            } else if (pcount > left() / sizeof(LegacyStrokePoint)) return false;
            s.base_width = std::clamp(s.base_width, Stroke::minWidth, Stroke::maxWidth);
            s.tool = static_cast<ToolType>(tool);
            if (s.id == 0 || s.id == UINT32_MAX || !seen_ids.insert(s.id).second) return false;
            s.points.resize(pcount);
            if (version >= 3) {
                if (!read(s.points.data(), size_t(pcount) * sizeof(StrokePoint))) return false;
            } else {
                for (auto& point : s.points) {
                    LegacyStrokePoint legacy{};
                    if (!readPod(legacy)) return false;
                    point = {legacy.x, legacy.y, legacy.pressure, legacy.dt_ms};
                }
            }
            if (!std::all_of(s.points.begin(), s.points.end(), validPoint)) return false;
            canvas.addStroke(std::move(s), false);
        }
        if (version >= 2 && withItems) {
            uint32_t count;
            if (!readPod(count) || count > Canvas::maxItems) return false;
            size_t pixels = 0;
            for (uint32_t i = 0; i < count; ++i) {
                BoardItem item;
                uint32_t nbytes;
                if (!readPod(item.origin.x) || !readPod(item.origin.y) || !readPod(item.scale) ||
                    (version >= 3 && !readPod(item.layer_id)) ||
                    !readPod(nbytes) || nbytes > 512 || !sane(item.origin.x) || !sane(item.origin.y) ||
                    !(item.scale > 0.0f && item.scale <= BoardItem::kMaxScale)) return false;
                if (version >= 3 && !canvas.findLayer(item.layer_id)) return false;
                if (nbytes) {
                    if (nbytes > left()) return false;
                    item.text.assign(bytes.data() + pos, nbytes);
                    pos += nbytes;
                    if (version == 2 && item.text.starts_with("[S]")) item.text.erase(0, 3);
                    item.bitmap = labelBitmap(item.text);
                    if (!item.bitmap) return false;
                    pixels += item.bitmap->pixels.size();
                } else {
                    uint32_t w, h;
                    if (!readPod(w) || !readPod(h) || !w || !h || w > 1792 || h > 1792) return false;
                    pixels += size_t(w) * h;
                    if (pixels > Canvas::maxPixels || size_t(w) * h > left()) return false;
                    auto image = std::make_shared<Surface8>();
                    image->resize(int(w), int(h));
                    read(image->pixels.data(), size_t(w) * h);
                    item.bitmap = image;
                }
                if (!item.text.empty() && pixels > Canvas::maxPixels) return false;
                canvas.items.push_back(std::move(item));
            }
        }
        if (withItems && left()) return false;
        canvas.dirty_flag = false;
        canvas.revision = 0;
        return true;
    }

    // The SVG covers all content, including ink outside the current view.
    static bool exportSVG(const std::string& path, const Canvas& canvas) {
        RectF bb = canvas.contentBounds();
        if (bb.empty()) {
            bb = {0, 0, 1000, 1000};
        } else {
            bb.x0 -= 32.0f; bb.y0 -= 32.0f;
            bb.x1 += 32.0f; bb.y1 += 32.0f;
        }
        std::ostringstream out;
        out << std::fixed << std::setprecision(1);
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
            << bb.x0 << " " << bb.y0 << " " << bb.width() << " " << bb.height()
            << "\" width=\"" << bb.width() << "\" height=\"" << bb.height() << "\">\n";
        out << "<rect x=\"" << bb.x0 << "\" y=\"" << bb.y0 << "\" width=\""
            << bb.width() << "\" height=\"" << bb.height() << "\" fill=\"#ffffff\"/>\n";

        for (const auto& item : canvas.items) {
            if (!canvas.layerVisible(item.layer_id)) continue;
            auto b = item.bounds();
            if (!item.text.empty()) {
                out << "<text xml:space=\"preserve\" x=\"" << b.x0 << "\" y=\"" << b.y0 + 26*item.scale
                    << "\" font-family=\"sans-serif\" font-weight=\"bold\" font-size=\"" << 28*item.scale
                    << "\" textLength=\"" << b.width() << "\" lengthAdjust=\"spacingAndGlyphs\">";
                for (char c : item.text) {
                    if (c == '&') out << "&amp;";
                    else if (c == '<') out << "&lt;";
                    else if (c == '>') out << "&gt;";
                    else out << c;
                }
                out << "</text>\n";
                continue;
            }
            std::ostringstream png;
            if (!writePNG(png, *item.bitmap)) return false;
            out << "<image x=\"" << b.x0 << "\" y=\"" << b.y0 << "\" width=\"" << b.width()
                << "\" height=\"" << b.height() << "\" href=\"data:image/png;base64,";
            static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            uint32_t bits = 0;
            int n = 0;
            for (unsigned char c : png.view()) {
                bits = (bits << 8) | c;
                n += 8;
                while (n >= 6) {
                    n -= 6;
                    out.put(alphabet[(bits >> n) & 63]);
                }
            }
            if (n) {
                out.put(alphabet[(bits << (6-n)) & 63]);
                out << (n == 2 ? "==" : "=");
            }
            out << "\"/>\n";
        }

        for (const Stroke* s : canvas.visibleInk()) {
            const bool is_hl = s->tool == ToolType::Highlighter;
            int g = is_hl ? 195 : static_cast<int>(s->gray);
            float w = is_hl ? (s->base_width * 4.5f) : s->base_width;
            out << "<path fill=\"none\" stroke=\"rgb(" << g << "," << g << "," << g << ")\" "
                << "stroke-width=\"" << w << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\"";
            out << " d=\"M " << s->points[0].x << " " << s->points[0].y;
            for (size_t i = 1; i < s->points.size(); ++i) {
                out << " L " << s->points[i].x << " " << s->points[i].y;
            }
            if (s->points.size() == 1) {
                out << " L " << (s->points[0].x + 0.1f) << " " << s->points[0].y;
            }
            out << "\"/>\n";
        }
        out << "</svg>\n";
        if (!out.good()) return false;
        AtomicFile file(path);
        return file.write(out.view()) && file.commit();
    }

    // Write an 8-bit grayscale PNG with no encoder dependency.
    static bool exportPNG(const std::string& path, const Surface8& surf) {
        if (surf.width <= 0 || surf.height <= 0 || surf.pixels.empty()) return false;
        std::ostringstream out;
        if (!writePNG(out, surf)) return false;
        AtomicFile file(path);
        return file.write(out.view()) && file.commit();
    }

    static bool writePNG(std::ostream& out, const Surface8& surf) {
        static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        out.write(reinterpret_cast<const char*>(kSig), 8);

        auto writeBE32 = [](std::vector<uint8_t>& buf, uint32_t v) {
            buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
        };

        static constexpr auto table = [] {
            std::array<uint32_t,256> entries{};
            for (uint32_t i=0; i<entries.size(); ++i) {
                uint32_t v = i;
                for (int k=0; k<8; ++k)
                    v = (v >> 1) ^ (0xEDB88320u & (-(v & 1u)));
                entries[i] = v;
            }
            return entries;
        }();

        auto writeChunk = [&](const char type[4], const std::vector<uint8_t>& data) {
            std::vector<uint8_t> hdr;
            writeBE32(hdr, static_cast<uint32_t>(data.size()));
            out.write(reinterpret_cast<const char*>(hdr.data()), 4);
            out.write(type, 4);
            if (!data.empty()) {
                out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            }
            uint32_t crc = 0xffffffffu;
            auto update = [&](uint8_t b) { crc = (crc >> 8) ^ table[(crc ^ b) & 255]; };
            for (int i = 0; i < 4; ++i) update(type[i]);
            for (auto b : data) update(b);
            crc = ~crc;
            std::vector<uint8_t> cbytes;
            writeBE32(cbytes, crc);
            out.write(reinterpret_cast<const char*>(cbytes.data()), 4);
        };

        // IHDR: width, height, bit_depth=8, color_type=0 (grayscale)
        std::vector<uint8_t> ihdr;
        writeBE32(ihdr, static_cast<uint32_t>(surf.width));
        writeBE32(ihdr, static_cast<uint32_t>(surf.height));
        ihdr.push_back(8); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
        writeChunk("IHDR", ihdr);

        // Each scanline starts with filter byte 0 (unfiltered).
        size_t row_bytes = static_cast<size_t>(surf.width) + 1;
        std::vector<uint8_t> raw(row_bytes * static_cast<size_t>(surf.height));
        for (int y = 0; y < surf.height; ++y) {
            uint8_t* dst = raw.data() + static_cast<size_t>(y) * row_bytes;
            dst[0] = 0;
            std::memcpy(dst + 1, surf.pixels.data() + static_cast<size_t>(y) * surf.width,
                        static_cast<size_t>(surf.width));
        }

        // Wrap in zlib with uncompressed DEFLATE blocks of at most 65,535 bytes.
        std::vector<uint8_t> idat;
        idat.reserve(raw.size() + 6 + 5*((raw.size()+65534)/65535));
        idat.push_back(0x78); // CMF
        idat.push_back(0x01); // FLG (no dict, fastest)

        uint64_t adler_a = 1, adler_b = 0;
        // Reduce between blocks to stay within 32 bits.
        for (size_t i = 0; i < raw.size();) {
            size_t end = std::min(raw.size(), i + 5552);
            while (i < end) {
                adler_a += raw[i++];
                adler_b += adler_a;
            }
            adler_a %= 65521u;
            adler_b %= 65521u;
        }

        size_t offset = 0;
        while (offset < raw.size()) {
            size_t chunk = std::min<size_t>(65535, raw.size() - offset);
            bool last = (offset + chunk >= raw.size());
            idat.push_back(last ? 0x01 : 0x00);
            uint16_t len = static_cast<uint16_t>(chunk);
            uint16_t nlen = static_cast<uint16_t>(~len);
            idat.push_back(static_cast<uint8_t>(len & 0xFF));
            idat.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
            idat.push_back(static_cast<uint8_t>(nlen & 0xFF));
            idat.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
            idat.insert(idat.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                        raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
            offset += chunk;
        }
        writeBE32(idat, (static_cast<uint32_t>(adler_b & 65535u) << 16) |
                       static_cast<uint32_t>(adler_a & 65535u));
        writeChunk("IDAT", idat);
        writeChunk("IEND", {});
        return out.good();
    }

    struct LibraryFiles {
        std::unordered_set<std::string> titles, folders;
        size_t firstUnused = 1;
        bool incomplete = false;
    };

    static std::vector<std::string> listNotebooks(const std::string& dir, LibraryFiles* files = nullptr) {
        namespace fs = std::filesystem;
        struct Entry {
            std::string id;
            fs::file_time_type mtime;
        };
        std::vector<Entry> entries;
        std::unordered_set<std::string> seen;
        std::error_code ec;
        if (files) *files = {};
        // Use error codes: throwing from this loop would abort a -fno-exceptions build.
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code tec;
            auto ext = it->path().extension();
            if (files && (ext == ".title" || ext == ".folder")) {
                if (!it->is_regular_file(tec)) continue;
                if (ext == ".title")
                    files->titles.insert(it->path().stem().string());
                else
                    files->folders.insert(it->path().stem().string());
            } else if ((ext == ".inkc" || ext == ".indb") && it->is_regular_file(tec)) {
                auto mt = it->last_write_time(tec);
                entries.push_back({it->path().stem().string(), tec ? fs::file_time_type::min() : mt});
            }
        }
        if (files) files->incomplete = bool(ec);
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.mtime != b.mtime) return a.mtime > b.mtime;
            return a.id > b.id;
        });
        std::vector<std::string> res;
        res.reserve(entries.size());
        for (auto& e : entries)
            if (seen.insert(e.id).second) res.push_back(std::move(e.id));
        if (files) {
            while (seen.contains("notebook_" + std::to_string(files->firstUnused)))
                ++files->firstUnused;
        }
        return res;
    }

    static bool deleteNotebook(const std::string& dir, const std::string& id) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto base = dir + "/" + id;
        // Remove the old page first so deleting a notebook cannot expose a stale copy.
        fs::remove(base + ".inkc", ec);
        if (ec) return false;
        fs::remove(base + ".indb", ec);
        if (ec) return false;
        for (auto extension : {".title", ".thumb", ".pin", ".page", ".folder", ".indb.journal"}) {
            const auto path = base + extension;
            fs::remove(path, ec);
            if (ec) std::fprintf(stderr, "InkCanvas: could not delete %s: %s\n", path.c_str(), ec.message().c_str());
        }
        return true;
    }

    // Fit all content into a 180 by 240 thumbnail.
    static bool saveFittedThumbnail(const std::string& path, const Canvas& canvas,
                                    const std::atomic<bool>* cancelled = nullptr) {
        Surface8 thumb;
        thumb.resize(kThumbW, kThumbH);

        if (cancelled && cancelled->load()) return true;
        renderFitted(canvas, thumb);
        if (cancelled && cancelled->load()) return true;
        AtomicFile out(path);
        uint32_t hdr[3] = {kThumbMagic, static_cast<uint32_t>(kThumbW), static_cast<uint32_t>(kThumbH)};
        out.write(hdr, sizeof(hdr));
        out.write(thumb.pixels.data(), thumb.pixels.size());
        return out.commit();
    }

    static void renderFitted(const Canvas& canvas, Surface8& thumb) {
        const int width = thumb.width, height = thumb.height;
        Camera view;
        RectF bb = canvas.contentBounds();
        if (!bb.empty()) {
            float availW = static_cast<float>(width - 20);
            float availH = static_cast<float>(height - 20);
            float zx = availW / std::max(32.0f, bb.width());
            float zy = availH / std::max(32.0f, bb.height());
            view.zoom = std::clamp(std::min(zx, zy), 1.0f / Stroke::coordinateLimit, 1.5f);
            float cx = (bb.x0 + bb.x1) * 0.5f;
            float cy = (bb.y0 + bb.y1) * 0.5f;
            view.x = cx - static_cast<float>(width) * 0.5f / view.zoom;
            view.y = cy - static_cast<float>(height) * 0.5f / view.zoom;
        } else {
            view.zoom = static_cast<float>(width) / 1404.0f;
        }
        canvas.renderAt(thumb, {0, 0, width, height}, view);
    }

    static std::shared_ptr<Surface8> loadThumbnail(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return {};
        uint32_t hdr[3] = {0, 0, 0};
        in.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
        if (!in.good() || hdr[0] != kThumbMagic ||
            hdr[1] == 0 || hdr[2] == 0 || hdr[1] > 1024 || hdr[2] > 1024) {
            return {};
        }
        auto surf = std::make_shared<Surface8>();
        surf->resize(static_cast<int>(hdr[1]), static_cast<int>(hdr[2]));
        std::streamsize nbytes = static_cast<std::streamsize>(surf->pixels.size());
        in.read(reinterpret_cast<char*>(surf->pixels.data()), nbytes);
        if (!in.good() || in.gcount() != nbytes) {
            return {};
        }
        return surf;
    }

};

// Background notebook and thumbnail writer.
class AsyncSaver {
public:
    using TextFiles = std::vector<std::pair<std::string, std::string>>;

    AsyncSaver() = default;
    AsyncSaver(const AsyncSaver&) = delete;
    AsyncSaver& operator=(const AsyncSaver&) = delete;

    ~AsyncSaver() {
        flush();
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    // Checkpoints are optional. Never replace a pending full save.
    void checkpoint(const std::string& path, uint32_t pageId, const Canvas& canvas) {
        std::unique_lock<std::mutex> lk(mu_);
        if (has_pending_ || in_flight_ || failed_) return;
        if (!worker_.joinable()) worker_ = std::thread(&AsyncSaver::workerLoop, this);
        pending_.documentPath = path;
        pending_.document.pages.push_back({pageId, {}, Storage::snapshot(canvas)});
        pending_.checkpoint = true;
        has_pending_ = true;
        lk.unlock();
        cv_.notify_one();
    }

    // Write metadata after the note. For each path, keep the newest value.
    void enqueue(std::string documentPath, Storage::DocumentSnapshot document,
                 std::string thumbPath, TextFiles texts) {
        std::unique_lock<std::mutex> lk(mu_);
        if (!worker_.joinable()) {
            stop_ = false;
            worker_ = std::thread(&AsyncSaver::workerLoop, this);
        }
        if (has_pending_) {
            for (auto& t : pending_.texts) {
                bool replaced = std::any_of(texts.begin(), texts.end(),
                                            [&](const auto& n) { return n.first == t.first; });
                if (!replaced) texts.push_back(std::move(t));
            }
        }
        // Release the lock before freeing old payloads.
        if (in_flight_ && documentPath == activePath_) cancelThumbnail_ = true;
        Job old = std::move(pending_);
        pending_ = {std::move(documentPath), std::move(document), std::move(thumbPath), std::move(texts)};
        has_pending_ = true;
        lk.unlock();
        cv_.notify_one();
    }

    bool busy() {
        std::lock_guard<std::mutex> lk(mu_);
        return in_flight_ || has_pending_;
    }

    void flush() {
        std::unique_lock<std::mutex> lk(mu_);
        done_cv_.wait(lk, [&] { return !has_pending_ && !in_flight_; });
    }

    // Only the writer acknowledges persistence. A checkpoint never acknowledges
    // a full save. New edits keep their own dirty flags while a job runs.
    bool takeCommit() { return committed_.exchange(false); }

    bool takeFailure() {
        std::lock_guard<std::mutex> lk(mu_);
        bool failed = failed_;
        failed_ = false;
        return failed;
    }

private:
    struct Job {
        std::string documentPath;
        Storage::DocumentSnapshot document;
        std::string thumbPath;
        TextFiles texts;
        bool checkpoint = false;
    };

    void workerLoop() {
#if defined(__linux__)
        // Keep disk work and thumbnail rendering from preempting pen input on a shared core.
        setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 10);
#endif
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [&] { return has_pending_ || stop_; });
                if (!has_pending_ && stop_) {
                    return;
                }
                job = std::move(pending_);
                pending_ = {};
                has_pending_ = false;
                activePath_ = job.documentPath;
                cancelThumbnail_ = false;
                in_flight_ = true;
            }
            auto& doc = job.document;
            bool failed = false;
            if (job.checkpoint) {
                if (!Storage::writeCheckpoint(job.documentPath, doc.pages.front()))
                    std::fprintf(stderr, "InkCanvas: checkpoint skipped: %s\n", job.documentPath.c_str());
            } else if (!Storage::writeDocument(job.documentPath, doc)) {
                failed = true;
                std::fprintf(stderr, "InkCanvas: background note save failed: %s\n", job.documentPath.c_str());
            } else {
                committed_ = true;
                ::unlink((job.documentPath + ".journal").c_str());
                if (!job.thumbPath.empty() && !cancelThumbnail_) {
                    Canvas view;
                    const auto& note = *doc.pages[doc.active].note;
                    bool ok = Storage::parseNotebook(note.head, view, false);
                    view.items = note.items;
                    if (!ok || !Storage::saveFittedThumbnail(job.thumbPath, view, &cancelThumbnail_))
                        std::fprintf(stderr, "InkCanvas: thumbnail save failed: %s\n", job.thumbPath.c_str());
                }
                for (const auto& [path, text] : job.texts)
                    if (!Storage::writeTextAtomic(path, text))
                        std::fprintf(stderr, "InkCanvas: metadata save failed: %s\n", path.c_str());
            }
            job = {};
            {
                std::lock_guard<std::mutex> lk(mu_);
                failed_ = failed_ || failed;
                in_flight_ = false;
            }
            done_cv_.notify_all();
        }
    }

    std::mutex mu_;
    std::condition_variable cv_;
    std::condition_variable done_cv_;
    std::thread worker_;
    Job pending_;
    std::string activePath_;
    std::atomic<bool> cancelThumbnail_{false}, committed_{false};
    bool has_pending_ = false;
    bool in_flight_ = false;
    bool failed_ = false;
    bool stop_ = false;
};

} // namespace inkcanvas
