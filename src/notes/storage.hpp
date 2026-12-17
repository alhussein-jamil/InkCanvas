#pragma once

#include "canvas.hpp"
#include "document.hpp"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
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

// Note files and standalone PDF, SVG and PNG exports.
class Storage {
public:
    static constexpr uint32_t kMagic = 0x434B4E49u; // "INKC"
    static constexpr uint32_t kVersion = 3;
    static constexpr uint32_t kDocumentMagic = 0x42444E49u; // "INDB"
    static constexpr uint32_t kDocumentVersion = 1;
    static constexpr uint32_t kThumbMagic = 0x544B4E49u; // "INKT"
    static constexpr uint32_t kMaxStrokePoints = 1000000;
    static constexpr uint32_t kMaxStrokes = 2000000;
    // Wider than Camera::kWorldLimit so notes saved by older builds still load.
    static constexpr float kMaxCoord = 1e8f;
    static constexpr int kThumbW = 180;
    static constexpr int kThumbH = 240;

    static bool saneCoord(float v) { return std::isfinite(v) && std::abs(v) < kMaxCoord; }

    // Sync before replacing the old file so a power cut can't leave a partial write.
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
            int sync = ::fsync(fd_);
            bool fsyncSupported = sync == 0;
            if (sync != 0) {
                fsyncSupported = (errno == EINVAL || errno == ENOTSUP || errno == EOPNOTSUPP || errno == EROFS);
            }
            bool good = ok_ && fsyncSupported;
            good = (::close(fd_) == 0) && good;
            fd_ = -1;
            if (!good || ::rename(tmp_.c_str(), path_.c_str()) != 0) {
                ::unlink(tmp_.c_str());
                return false;
            }
            // Sync the rename too, if the filesystem supports directory fsync.
            std::string dir = std::filesystem::path(path_).parent_path().string();
            int dfd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (dfd >= 0) {
                ::fsync(dfd);
                ::close(dfd);
            }
            return true;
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
            if (!canvas.layerVisible(item.layer_id)) continue;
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
        uint32_t validStrokes = 0;
        for (uint32_t id : ordered_ids) {
            const Stroke* s = canvas.findStroke(id);
            if (!s) continue;
            if (s->id == 0 || s->points.size() > kMaxStrokePoints ||
                !std::isfinite(s->base_width) || s->base_width <= 0.0f || s->base_width > Stroke::maxWidth ||
                !canvas.findLayer(s->layer_id)) {
                snap.valid = false;
                return snap;
            }
            for (const auto& pt : s->points) {
                if (!saneCoord(pt.x) || !saneCoord(pt.y) ||
                    pt.pressure > 4095 ||
                    pt.tilt_x < -9000 || pt.tilt_x > 9000 ||
                    pt.tilt_y < -9000 || pt.tilt_y > 9000 ||
                    pt.timestamp_us < 0) {
                    snap.valid = false;
                    return snap;
                }
            }
            points += s->points.size();
            ++validStrokes;
        }

        std::string& out = snap.head;
        out.reserve(64 + size_t(validStrokes) * 14 + points * sizeof(StrokePoint));
        auto put = [&](const auto& v) { out.append(reinterpret_cast<const char*>(&v), sizeof(v)); };

        bool needsV3 = canvas.layers.size() != 1 || canvas.activeLayerId != 1;
        if (canvas.layers.size() == 1) {
            const auto& layer = canvas.layers.front();
            if (layer.id != 1 || layer.name != "Ink" || !layer.visible || layer.locked)
                needsV3 = true;
        }
        for (const auto& item : canvas.items)
            if (item.layer_id != 1) needsV3 = true;
        for (uint32_t id : ordered_ids) {
            const Stroke* s = canvas.findStroke(id);
            if (!s) continue;
            if (s->layer_id != 1) needsV3 = true;
            for (const auto& pt : s->points)
                if (pt.tilt_x != 0 || pt.tilt_y != 0 || pt.timestamp_us != 0)
                    needsV3 = true;
        }
        uint32_t outVersion = needsV3 ? 3u : (canvas.items.empty() ? 1u : 2u);

        put(kMagic);
        put(outVersion);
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
        if (outVersion == 3) {
            put(canvas.activeLayerId);
            put(static_cast<uint32_t>(canvas.layers.size()));
            for (const auto& layer : canvas.layers) {
                put(layer.id);
                put(static_cast<uint32_t>(layer.name.size()));
                out += layer.name;
                put(static_cast<uint8_t>(layer.visible ? 1 : 0));
                put(static_cast<uint8_t>(layer.locked ? 1 : 0));
            }
        }

        put(validStrokes);
        for (uint32_t id : ordered_ids) {
            const Stroke* s = canvas.findStroke(id);
            if (!s) continue;
            put(s->id);
            put(static_cast<uint8_t>(s->tool));
            put(s->gray);
            put(s->base_width);
            if (outVersion == 3) put(s->layer_id);
            put(static_cast<uint32_t>(s->points.size()));
            if (outVersion == 3) {
                out.append(reinterpret_cast<const char*>(s->points.data()), s->points.size() * sizeof(StrokePoint));
            } else {
                struct LegacyStrokePoint {
                    float x, y;
                    uint16_t pressure, dt_ms;
                };
                static_assert(sizeof(LegacyStrokePoint) == 12);
                for (const auto& pt : s->points) {
                    LegacyStrokePoint legacy{pt.x, pt.y, pt.pressure, pt.dt_ms};
                    out.append(reinterpret_cast<const char*>(&legacy), sizeof(legacy));
                }
            }
        }
        return snap;
    }

    static std::string serializeSnapshot(const NotebookSnapshot& snap) {
        if (!snap.valid) return {};
        std::string bytes = snap.head;
        // Keep ink-only notes in the old format. Embed image pixels so the source file can go away.
        uint32_t headVersion = 0;
        if (snap.head.size() >= 8)
            std::memcpy(&headVersion, snap.head.data() + 4, sizeof(headVersion));
        if (!snap.items.empty() || headVersion == 3) {
            std::string meta;
            auto put = [&](const auto& v) { meta.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
            put(uint32_t(snap.items.size()));
            for (const auto& item : snap.items) {
                put(item.origin.x);
                put(item.origin.y);
                put(item.scale);
                if (headVersion == 3) put(item.layer_id);
                put(uint32_t(item.text.size()));
                if (!item.text.empty()) {
                    meta += item.text;
                    continue;
                }
                put(uint32_t(item.bitmap->width));
                put(uint32_t(item.bitmap->height));
                bytes += meta;
                meta.clear();
                bytes.append(reinterpret_cast<const char*>(item.bitmap->pixels.data()),
                             item.bitmap->pixels.size());
            }
            bytes += meta;
        }
        return bytes;
    }

    static bool writeSnapshot(const std::string& path, const NotebookSnapshot& snap) {
        std::string bytes = serializeSnapshot(snap);
        if (bytes.empty()) return false;
        AtomicFile out(path);
        if (!out.write(bytes) ) return false;
        return out.commit();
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
            out.resize(got);
        }
        ::close(fd);
        return ok;
    }

    static bool loadNotebook(const std::string& path, Canvas& canvas) {
        std::string bytes;
        // Bounded by the format limits below: 64 images of <= 12 MiB pixels plus ink.
        if (!readFile(path, bytes, size_t(1) << 30)) return false;
        return parseNotebook(bytes, canvas, true);
    }

    static bool saveDocument(const std::string& path, const NotebookDocument& document) {
        if (document.pages.empty() || document.pages.size() > 512 ||
            document.active >= document.pages.size() ||
            document.pdfAnnotations.size() > 256)
            return false;
        AtomicFile out(path);
        auto put = [&](const auto& v) { return out.write(&v, sizeof(v)); };
        if (!put(kDocumentMagic) || !put(kDocumentVersion)) return false;
        if (!put(static_cast<uint32_t>(document.pages.size())) ||
            !put(static_cast<uint32_t>(document.active))) return false;

        for (const auto& page : document.pages) {
            if (page.id == 0 || page.name.empty() || page.name.size() > 512) return false;
            if (!put(page.id) ||
                !put(static_cast<uint32_t>(page.name.size())) ||
                !out.write(page.name)) return false;
            NotebookSnapshot snap = snapshot(page.canvas);
            std::string pageBytes = serializeSnapshot(snap);
            if (pageBytes.empty()) return false;
            if (pageBytes.size() > size_t(1) << 30 ||
                !put(static_cast<uint32_t>(pageBytes.size())) ||
                !out.write(pageBytes)) return false;
        }
        if (!put(static_cast<uint32_t>(document.pdfAnnotations.size()))) return false;
        for (const auto& link : document.pdfAnnotations) {
            if (link.sourcePath.empty() || link.sourcePath.size() > 4096 ||
                link.annotationPage == 0) return false;
            if (!put(static_cast<uint32_t>(link.sourcePath.size())) ||
                !out.write(link.sourcePath) ||
                !put(link.sourcePage) || !put(link.annotationPage) ||
                !put(link.layerId)) return false;
        }
        return out.commit();
    }

    static bool loadDocument(const std::string& path, NotebookDocument& document) {
        std::string bytes;
        if (!readFile(path, bytes, size_t(1) << 30)) return false;
        size_t pos = 0;
        auto read = [&](void* dst, size_t n) {
            if (n > bytes.size() - pos) return false;
            std::memcpy(dst, bytes.data() + pos, n);
            pos += n;
            return true;
        };
        auto readPod = [&](auto& v) { return read(&v, sizeof(v)); };
        auto left = [&] { return bytes.size() - pos; };

        uint32_t magic = 0, version = 0, pageCount = 0, active = 0;
        if (!readPod(magic) || magic != kDocumentMagic ||
            !readPod(version) || version != kDocumentVersion ||
            !readPod(pageCount) || pageCount == 0 || pageCount > 512 ||
            !readPod(active) || active >= pageCount) return false;

        NotebookDocument loaded;
        loaded.pages.clear();
        loaded.pdfAnnotations.clear();
        loaded.active = active;
        for (uint32_t i = 0; i < pageCount; ++i) {
            NotebookPage page;
            uint32_t nameLen = 0, pageBytesLen = 0;
            if (!readPod(page.id) || page.id == 0 ||
                !readPod(nameLen) || nameLen == 0 || nameLen > 512 || nameLen > left())
                return false;
            page.name.assign(bytes.data() + pos, nameLen);
            pos += nameLen;
            if (!readPod(pageBytesLen) || pageBytesLen == 0 ||
                pageBytesLen > left() || pageBytesLen > size_t(1) << 30)
                return false;
            std::string_view pageBytes(bytes.data() + pos, pageBytesLen);
            pos += pageBytesLen;
            if (!parseNotebook(pageBytes, page.canvas, true)) return false;
            loaded.pages.push_back(std::move(page));
        }

        uint32_t linkCount = 0;
        if (!readPod(linkCount) || linkCount > 256) return false;
        for (uint32_t i = 0; i < linkCount; ++i) {
            PDFAnnotationLink link;
            uint32_t sourceLen = 0;
            if (!readPod(sourceLen) || sourceLen == 0 || sourceLen > 4096 || sourceLen > left())
                return false;
            link.sourcePath.assign(bytes.data() + pos, sourceLen);
            pos += sourceLen;
            if (!readPod(link.sourcePage) || !readPod(link.annotationPage) ||
                !readPod(link.layerId) || link.annotationPage == 0)
                return false;
            loaded.pdfAnnotations.push_back(std::move(link));
        }
        if (pos != bytes.size()) return false;
        document = std::move(loaded);
        document.dirty = false;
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
        if (!readPod(version) || (version != 1 && version != 2 && version != 3)) return false;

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
        if (version == 3) {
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
        seen_ids.reserve(scount);
        for (uint32_t i = 0; i < scount; ++i) {
            Stroke s;
            uint8_t tool = 0;
            uint32_t pcount = 0;
            if (!readPod(s.id) || !readPod(tool) || !readPod(s.gray) ||
                !readPod(s.base_width)) return false;
            if (version == 3 && !readPod(s.layer_id)) return false;
            if (!readPod(pcount) || pcount > kMaxStrokePoints ||
                tool > static_cast<uint8_t>(ToolType::Marker) ||
                !std::isfinite(s.base_width) || s.base_width <= 0.0f) {
                return false;
            }
            if (version == 3) {
                if (size_t(pcount) * sizeof(StrokePoint) > left()) return false;
                if (!canvas.findLayer(s.layer_id)) return false;
            } else {
                struct LegacyStrokePoint {
                    float x, y;
                    uint16_t pressure, dt_ms;
                };
                static_assert(sizeof(LegacyStrokePoint) == 12);
                if (size_t(pcount) * sizeof(LegacyStrokePoint) > left()) return false;
            }
            s.base_width = std::clamp(s.base_width, Stroke::minWidth, Stroke::maxWidth);
            s.tool = static_cast<ToolType>(tool);
            if (s.id == 0 || !seen_ids.insert(s.id).second) return false;
            s.points.resize(pcount);
            if (version == 3) {
                read(s.points.data(), size_t(pcount) * sizeof(StrokePoint));
            } else {
                struct LegacyStrokePoint {
                    float x, y;
                    uint16_t pressure, dt_ms;
                };
                for (uint32_t j = 0; j < pcount; ++j) {
                    LegacyStrokePoint legacy{};
                    if (!read(&legacy, sizeof(legacy))) return false;
                    s.points[j] = {legacy.x, legacy.y, legacy.pressure, legacy.dt_ms};
                }
            }
            for (const auto& pt : s.points) {
                if (!sane(pt.x) || !sane(pt.y) ||
                    pt.pressure > 4095 ||
                    pt.tilt_x < -9000 || pt.tilt_x > 9000 ||
                    pt.tilt_y < -9000 || pt.tilt_y > 9000 ||
                    pt.timestamp_us < 0) return false;
            }
            canvas.addStroke(std::move(s), false);
        }
        if ((version == 2 || version == 3) && withItems) {
            uint32_t count;
            if (!readPod(count) || count > Canvas::maxItems) return false;
            size_t pixels = 0;
            for (uint32_t i = 0; i < count; ++i) {
                BoardItem item;
                uint32_t nbytes;
                if (!readPod(item.origin.x) || !readPod(item.origin.y) || !readPod(item.scale) ||
                    (version == 3 && !readPod(item.layer_id)) ||
                    !readPod(nbytes) || nbytes > 512 || !sane(item.origin.x) || !sane(item.origin.y) ||
                    !(item.scale > 0.0f && item.scale <= BoardItem::kMaxScale)) return false;
                if (version == 3 && !canvas.findLayer(item.layer_id)) return false;
                if (nbytes) {
                    if (nbytes > left()) return false;
                    item.text.assign(bytes.data() + pos, nbytes);
                    pos += nbytes;
                    if (item.text.rfind("[S]", 0) == 0) item.text = item.text.substr(3);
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
        canvas.dirty_flag = false;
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

        std::vector<uint32_t> ordered_ids = canvas.strokeOrder();
        if (!std::is_sorted(ordered_ids.begin(), ordered_ids.end())) {
            std::sort(ordered_ids.begin(), ordered_ids.end());
        }

        auto emitPass = [&](bool highlighters) {
            for (uint32_t id : ordered_ids) {
                const Stroke* s = canvas.findStroke(id);
                if (!s || s->points.empty() || !canvas.layerVisible(s->layer_id)) continue;
                bool is_hl = (s->tool == ToolType::Highlighter);
                if (is_hl != highlighters) continue;
                int g = is_hl ? 195 : static_cast<int>(s->gray);
                float w = is_hl ? (s->base_width * 4.5f) : s->base_width;
                out << "<path fill=\"none\" stroke=\"rgb(" << g << "," << g << "," << g << ")\" "
                    << "stroke-width=\"" << w << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\"";
                if (is_hl) out << " stroke-opacity=\"0.45\"";
                out << " d=\"M " << s->points[0].x << " " << s->points[0].y;
                for (size_t i = 1; i < s->points.size(); ++i) {
                    out << " L " << s->points[i].x << " " << s->points[i].y;
                }
                if (s->points.size() == 1) {
                    out << " L " << (s->points[0].x + 0.1f) << " " << s->points[0].y;
                }
                out << "\"/>\n";
            }
        };

        emitPass(true);
        emitPass(false);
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

    static std::vector<std::string> listNotebooks(const std::string& dir) {
        namespace fs = std::filesystem;
        struct Entry {
            std::string id;
            fs::file_time_type mtime;
        };
        std::vector<Entry> entries;
        std::error_code ec;
        if (!fs::exists(dir, ec)) return {};
        // Use error codes: throwing from this loop would abort a -fno-exceptions build.
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code tec;
            if (it->path().extension() == ".inkc" && it->is_regular_file(tec)) {
                auto mt = it->last_write_time(tec);
                entries.push_back({it->path().stem().string(), tec ? fs::file_time_type::min() : mt});
            }
        }
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.mtime != b.mtime) return a.mtime > b.mtime;
            return a.id > b.id;
        });
        std::vector<std::string> res;
        res.reserve(entries.size());
        for (auto& e : entries) res.push_back(std::move(e.id));
        return res;
    }

    static bool deleteNotebook(const std::string& dir, const std::string& id) {
        namespace fs = std::filesystem;
        std::error_code ec;
        bool removed = fs::remove(dir + "/" + id + ".inkc", ec);
        fs::remove(dir + "/" + id + ".title", ec);
        fs::remove(dir + "/" + id + ".thumb", ec);
        fs::remove(dir + "/" + id + ".indb", ec);
        return removed;
    }

    // Fit all content into a 180 by 240 thumbnail.
    static bool saveFittedThumbnail(const std::string& path, Canvas& canvas) {
        Surface8 thumb;
        thumb.resize(kThumbW, kThumbH);

        Camera savedCam = canvas.camera;
        RectF bb = canvas.contentBounds();
        if (!bb.empty()) {
            float availW = static_cast<float>(kThumbW - 20);
            float availH = static_cast<float>(kThumbH - 20);
            float zx = availW / std::max(32.0f, bb.width());
            float zy = availH / std::max(32.0f, bb.height());
            canvas.camera.zoom = std::clamp(std::min(zx, zy), 0.005f, 1.5f);
            float cx = (bb.x0 + bb.x1) * 0.5f;
            float cy = (bb.y0 + bb.y1) * 0.5f;
            canvas.camera.x = cx - static_cast<float>(kThumbW) * 0.5f / canvas.camera.zoom;
            canvas.camera.y = cy - static_cast<float>(kThumbH) * 0.5f / canvas.camera.zoom;
        } else {
            canvas.camera = Camera{};
            canvas.camera.zoom = static_cast<float>(kThumbW) / 1404.0f;
        }
        canvas.render(thumb, {0, 0, kThumbW, kThumbH});
        canvas.camera = savedCam;

        AtomicFile out(path);
        uint32_t hdr[3] = {kThumbMagic, static_cast<uint32_t>(kThumbW), static_cast<uint32_t>(kThumbH)};
        out.write(hdr, sizeof(hdr));
        out.write(thumb.pixels.data(), thumb.pixels.size());
        return out.commit();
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

    // PDF 1.4 keeps ink as vectors and embeds BoardItem bitmaps as DeviceGray images.
    static bool exportPDF(const std::string& path, const Canvas& canvas) {
        RectF bb = canvas.contentBounds();
        if (bb.empty()) {
            bb = {0.0f, 0.0f, 1404.0f, 1872.0f};
        } else {
            bb.x0 -= 32.0f;
            bb.y0 -= 32.0f;
            bb.x1 += 32.0f;
            bb.y1 += 32.0f;
        }

        float scale = 0.5f;
        float maxDim = std::max(bb.width(), bb.height());
        if (maxDim * scale > 4000.0f && maxDim > 0.0f) {
            scale = 4000.0f / maxDim;
        }
        const float pageW = std::max(72.0f, bb.width() * scale);
        const float pageH = std::max(72.0f, bb.height() * scale);

        auto toPdfX = [&](float wx) { return (wx - bb.x0) * scale; };
        auto toPdfY = [&](float wy) { return pageH - (wy - bb.y0) * scale; };

        struct ImgRef {
            const BoardItem* item;
            int objId;
            int idx;
        };
        std::vector<ImgRef> imgRefs;
        imgRefs.reserve(canvas.items.size());
        for (const auto& item : canvas.items) {
            if (canvas.layerVisible(item.layer_id) &&
                item.bitmap && item.bitmap->width > 0 && item.bitmap->height > 0 &&
                item.bitmap->pixels.size() >= static_cast<size_t>(item.bitmap->width) * static_cast<size_t>(item.bitmap->height)) {
                int idx = static_cast<int>(imgRefs.size());
                imgRefs.push_back({&item, 5 + idx, idx});
            }
        }

        std::ostringstream content;
        content << std::fixed << std::setprecision(2);
        content << "1 g 0 0 " << pageW << " " << pageH << " re f\n";

        // Draw images first so the ink stays on top.
        for (const auto& ref : imgRefs) {
            RectF ib = ref.item->bounds();
            float x = toPdfX(ib.x0);
            float y = toPdfY(ib.y1);
            float w = ib.width() * scale;
            float h = ib.height() * scale;
            content << "q " << w << " 0 0 " << h << " " << x << " " << y << " cm /Im" << ref.idx << " Do Q\n";
        }

        // Match the canvas's round ink caps and joins.
        content << "1 J 1 j\n";

        std::vector<uint32_t> ordered_ids = canvas.strokeOrder();
        if (!std::is_sorted(ordered_ids.begin(), ordered_ids.end())) {
            std::sort(ordered_ids.begin(), ordered_ids.end());
        }

        auto emitPass = [&](bool highlighters) {
            for (uint32_t id : ordered_ids) {
                const Stroke* s = canvas.findStroke(id);
                if (!s || s->points.empty() || !canvas.layerVisible(s->layer_id)) continue;
                bool is_hl = (s->tool == ToolType::Highlighter);
                if (is_hl != highlighters) continue;
                float g = (is_hl ? 195.0f : static_cast<float>(s->gray)) / 255.0f;
                float rawW = is_hl ? (s->base_width * 4.5f)
                           : (s->tool == ToolType::Marker ? (s->base_width * 2.2f) : s->base_width);
                float w = std::max(0.25f, rawW * scale);
                content << g << " G " << w << " w\n";
                float x0 = toPdfX(s->points[0].x);
                float y0 = toPdfY(s->points[0].y);
                content << x0 << " " << y0 << " m\n";
                for (size_t i = 1; i < s->points.size(); ++i) {
                    content << toPdfX(s->points[i].x) << " " << toPdfY(s->points[i].y) << " l\n";
                }
                if (s->points.size() == 1) {
                    content << (x0 + 0.1f) << " " << y0 << " l\n";
                }
                content << "S\n";
            }
        };

        emitPass(true);
        emitPass(false);
        std::string contentStr = content.str();

        std::ostringstream out(std::ios::binary);
        out << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";

        const int totalObjs = 4 + static_cast<int>(imgRefs.size());
        std::vector<uint64_t> offsets(static_cast<size_t>(totalObjs + 1), 0);
        auto beginObj = [&](int objNum) {
            offsets[static_cast<size_t>(objNum)] = static_cast<uint64_t>(out.tellp());
            out << objNum << " 0 obj\n";
        };

        // 1: Catalog
        beginObj(1);
        out << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";

        // 2: Pages
        beginObj(2);
        out << "<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n";

        // 3: Page
        beginObj(3);
        out << std::fixed << std::setprecision(2);
        out << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << pageW << " " << pageH << "] ";
        if (imgRefs.empty()) {
            out << "/Resources << >> ";
        } else {
            out << "/Resources << /XObject << ";
            for (const auto& ref : imgRefs) {
                out << "/Im" << ref.idx << " " << ref.objId << " 0 R ";
            }
            out << ">> >> ";
        }
        out << "/Contents 4 0 R >>\nendobj\n";

        // 4: Content stream
        beginObj(4);
        out << "<< /Length " << contentStr.size() << " >>\nstream\n";
        out.write(contentStr.data(), static_cast<std::streamsize>(contentStr.size()));
        out << "\nendstream\nendobj\n";

        // 5..: DeviceGray Image XObjects
        for (const auto& ref : imgRefs) {
            const Surface8& bm = *ref.item->bitmap;
            const size_t nbytes = static_cast<size_t>(bm.width) * static_cast<size_t>(bm.height);
            beginObj(ref.objId);
            out << "<< /Type /XObject /Subtype /Image /Width " << bm.width
                << " /Height " << bm.height
                << " /ColorSpace /DeviceGray /BitsPerComponent 8 /Length " << nbytes
                << " >>\nstream\n";
            out.write(reinterpret_cast<const char*>(bm.pixels.data()), static_cast<std::streamsize>(nbytes));
            out << "\nendstream\nendobj\n";
        }

        uint64_t xrefPos = static_cast<uint64_t>(out.tellp());
        out << "xref\n0 " << (totalObjs + 1) << "\n";
        out << "0000000000 65535 f \n";
        for (int i = 1; i <= totalObjs; ++i) {
            char line[32];
            std::snprintf(line, sizeof(line), "%010llu 00000 n \n",
                          static_cast<unsigned long long>(offsets[static_cast<size_t>(i)]));
            out.write(line, 20);
        }
        out << "trailer\n<< /Size " << (totalObjs + 1) << " /Root 1 0 R >>\n"
            << "startxref\n" << xrefPos << "\n%%EOF\n";

        if (!out.good()) return false;
        AtomicFile file(path);
        return file.write(out.view()) && file.commit();
    }

    // A bounded multi-page PDF is intentionally layout-independent: it exports
    // each notebook page as a 1404 x 1872 annotation page. PDF sources linked
    // through NotebookDocument remain provenance only; this format does not
    // claim to parse arbitrary third-party PDF layout or encryption.
    static bool exportPDFPages(const std::string& path,
                               const std::vector<const Canvas*>& canvases) {
        if (canvases.empty() || canvases.size() > 512) return false;
        const int pageCount = static_cast<int>(canvases.size());
        const float pageW = 1404.0f;
        const float pageH = 1872.0f;

        std::ostringstream out(std::ios::binary);
        out << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
        const int firstPageObj = 3;
        const int firstContentObj = firstPageObj + pageCount;
        const int totalObjs = 2 + pageCount * 2;
        std::vector<uint64_t> offsets(static_cast<size_t>(totalObjs + 1), 0);
        auto beginObj = [&](int objNum) {
            offsets[static_cast<size_t>(objNum)] = static_cast<uint64_t>(out.tellp());
            out << objNum << " 0 obj\n";
        };

        beginObj(1);
        out << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";

        beginObj(2);
        out << "<< /Type /Pages /Kids [";
        for (int i = 0; i < pageCount; ++i)
            out << (firstPageObj + i) << " 0 R ";
        out << "] /Count " << pageCount << " >>\nendobj\n";

        for (int i = 0; i < pageCount; ++i) {
            beginObj(firstPageObj + i);
            out << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "
                << pageW << " " << pageH << "] /Resources << >> "
                << "/Contents " << (firstContentObj + i) << " 0 R >>\nendobj\n";
        }

        for (int i = 0; i < pageCount; ++i) {
            const Canvas& canvas = *canvases[static_cast<size_t>(i)];
            std::ostringstream content;
            content << std::fixed << std::setprecision(2);
            content << "1 g 0 0 " << pageW << " " << pageH << " re f\n";
            content << "1 J 1 j\n";

            std::vector<uint32_t> ordered = canvas.strokeOrder();
            if (!std::is_sorted(ordered.begin(), ordered.end()))
                std::sort(ordered.begin(), ordered.end());
            auto emitPass = [&](bool highlighters) {
                for (uint32_t id : ordered) {
                    const Stroke* s = canvas.findStroke(id);
                    if (!s || s->points.empty() || !canvas.layerVisible(s->layer_id))
                        continue;
                    bool isHighlighter = s->tool == ToolType::Highlighter;
                    if (isHighlighter != highlighters) continue;
                    float gray = (isHighlighter ? 195.0f : float(s->gray)) / 255.0f;
                    float width = isHighlighter ? s->base_width * 4.5f : s->base_width;
                    content << gray << " G " << std::max(0.25f, width) << " w\n";
                    content << s->points[0].x << " " << (pageH - s->points[0].y) << " m\n";
                    for (size_t n = 1; n < s->points.size(); ++n)
                        content << s->points[n].x << " " << (pageH - s->points[n].y) << " l\n";
                    content << "S\n";
                }
            };
            emitPass(true);
            emitPass(false);
            std::string contentStr = content.str();

            beginObj(firstContentObj + i);
            out << "<< /Length " << contentStr.size() << " >>\nstream\n";
            out.write(contentStr.data(), static_cast<std::streamsize>(contentStr.size()));
            out << "\nendstream\nendobj\n";
        }

        uint64_t xrefPos = static_cast<uint64_t>(out.tellp());
        out << "xref\n0 " << (totalObjs + 1) << "\n";
        out << "0000000000 65535 f \n";
        for (int i = 1; i <= totalObjs; ++i) {
            char line[32];
            std::snprintf(line, sizeof(line), "%010llu 00000 n \n",
                          static_cast<unsigned long long>(offsets[static_cast<size_t>(i)]));
            out.write(line, 20);
        }
        out << "trailer\n<< /Size " << (totalObjs + 1)
            << " /Root 1 0 R >>\nstartxref\n" << xrefPos << "\n%%EOF\n";

        if (!out.good()) return false;
        AtomicFile file(path);
        return file.write(out.view()) && file.commit();
    }

    static bool exportDocumentPDF(const std::string& path,
                                  const NotebookDocument& document) {
        if (document.pages.empty() || document.pages.size() > 512) return false;
        std::vector<const Canvas*> pages;
        pages.reserve(document.pages.size());
        for (const auto& page : document.pages) pages.push_back(&page.canvas);
        return exportPDFPages(path, pages);
    }
};

// ############################################
// ##  Save it off the pen path              ##
// ############################################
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

    // Write metadata after the note. For each path, keep the newest value.
    void enqueue(std::string inkcPath, Storage::NotebookSnapshot snapshot, std::string thumbPath = "",
                 TextFiles texts = {}) {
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
        Job old = std::move(pending_);
        pending_.inkcPath = std::move(inkcPath);
        pending_.snapshot = std::move(snapshot);
        pending_.thumbPath = std::move(thumbPath);
        pending_.texts = std::move(texts);
        has_pending_ = true;
        lk.unlock();
        cv_.notify_one();
    }

    void flush() {
        std::unique_lock<std::mutex> lk(mu_);
        done_cv_.wait(lk, [&] { return !has_pending_ && !in_flight_; });
    }

    bool takeFailure() {
        std::lock_guard<std::mutex> lk(mu_);
        bool failed = failed_;
        failed_ = false;
        return failed;
    }

private:
    struct Job {
        std::string inkcPath;
        Storage::NotebookSnapshot snapshot;
        std::string thumbPath;
        TextFiles texts;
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
                in_flight_ = true;
            }
            bool failed = !job.snapshot.valid ||
                          (!job.inkcPath.empty() && !Storage::writeSnapshot(job.inkcPath, job.snapshot));
            if (failed) {
                std::fprintf(stderr, "InkCanvas: background note save failed: %s\n", job.inkcPath.c_str());
            } else {
                if (!job.thumbPath.empty()) {
                    Canvas view;
                    bool ok = Storage::parseNotebook(job.snapshot.head, view, false);
                    view.items = std::move(job.snapshot.items);
                    if (!ok || !Storage::saveFittedThumbnail(job.thumbPath, view))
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
    bool has_pending_ = false;
    bool in_flight_ = false;
    bool failed_ = false;
    bool stop_ = false;
};

} // namespace inkcanvas
