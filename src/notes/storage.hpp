#pragma once

#include "storage/atomic_io.hpp"
#include "storage/format.hpp"
#include "storage/svg_export.hpp"
#include "storage/async_saver.hpp"

namespace inkcanvas {

// Note files and standalone SVG and PNG exports.
class Storage {
public:
    static constexpr uint32_t kMagic = storage_detail::kMagic;
    static constexpr uint32_t kVersion = storage_detail::kVersion;
    static constexpr uint32_t kDocumentMagic = storage_detail::kDocumentMagic;
    static constexpr uint32_t kDocumentVersion = storage_detail::kDocumentVersion;
    static constexpr uint32_t kThumbMagic = storage_detail::kThumbMagic;
    static constexpr uint32_t kMaxStrokePoints = storage_detail::kMaxStrokePoints;
    static constexpr uint32_t kMaxStrokes = storage_detail::kMaxStrokes;
    static constexpr size_t kMaxFileBytes = storage_detail::kMaxFileBytes;
    static constexpr float kMaxCoord = storage_detail::kMaxCoord;
    static constexpr int kThumbW = storage_detail::kThumbW;
    static constexpr int kThumbH = storage_detail::kThumbH;
    static constexpr size_t folderRegistryLimit = storage_detail::folderRegistryLimit;
    static constexpr size_t checkpointLimit = storage_detail::checkpointLimit;

    using AtomicFile = storage_detail::AtomicFile;
    using NotebookSnapshot = storage_detail::NotebookSnapshot;
    using PageSnapshot = storage_detail::PageSnapshot;
    using DocumentSnapshot = storage_detail::DocumentSnapshot;
    using InactivePages = storage_detail::InactivePages;
    using LibraryFiles = storage_detail::LibraryFiles;

    static bool saneCoord(float v) { return storage_detail::saneCoord(v); }
    static bool syncFile(int fd) { return storage_detail::syncFile(fd); }
    static bool syncDirectory(const std::string& dir) { return storage_detail::syncDirectory(dir); }

    static bool writeTextAtomic(const std::string& path, const std::string& content) {
        return storage_detail::writeTextAtomic(path, content);
    }
    static std::string cleanName(std::string value) {
        return storage_detail::cleanName(std::move(value));
    }

    static std::vector<std::string> loadFolders(const std::string& dir, bool* ok = nullptr) {
        return storage_detail::loadFolders(dir, ok);
    }
    static bool saveFolders(const std::string& dir, const std::vector<std::string>& folders) {
        return storage_detail::saveFolders(dir, folders);
    }

    static NotebookSnapshot snapshot(const Canvas& canvas) {
        return storage_detail::snapshot(canvas);
    }
    template<class Write>
    static bool emitSnapshot(const NotebookSnapshot& snap, Write write) {
        return storage_detail::emitSnapshot(snap, std::move(write));
    }
    static size_t snapshotSize(const NotebookSnapshot& snap, size_t limit = kMaxFileBytes) {
        return storage_detail::snapshotSize(snap, limit);
    }
    static std::string serializeSnapshot(const NotebookSnapshot& snap) {
        return storage_detail::serializeSnapshot(snap);
    }
    static bool writeSnapshot(const std::string& path, const NotebookSnapshot& snap) {
        return storage_detail::writeSnapshot(path, snap);
    }
    static bool saveNotebook(const std::string& path, const Canvas& canvas) {
        return storage_detail::saveNotebook(path, canvas);
    }
    static bool readFile(const std::string& path, std::string& out, size_t maxBytes) {
        return storage_detail::readFile(path, out, maxBytes);
    }
    static bool loadNotebook(const std::string& path, Canvas& canvas) {
        return storage_detail::loadNotebook(path, canvas);
    }

    static PageSnapshot capturePage(const NotebookPage& page) {
        return storage_detail::capturePage(page);
    }
    static DocumentSnapshot snapshotDocument(const NotebookDocument& document) {
        return storage_detail::snapshotDocument(document);
    }
    static bool saveDocument(const std::string& path, const NotebookDocument& document) {
        return storage_detail::saveDocument(path, document);
    }
    static bool writeDocument(const std::string& path, const DocumentSnapshot& document) {
        return storage_detail::writeDocument(path, document);
    }

    static uint64_t fingerprint(std::string_view bytes, uint64_t hash = 14695981039346656037ULL) {
        return storage_detail::fingerprint(bytes, hash);
    }
    static bool baseFingerprint(const std::string& path, uint64_t& hash) {
        return storage_detail::baseFingerprint(path, hash);
    }
    static bool writeCheckpoint(const std::string& path, const PageSnapshot& page) {
        return storage_detail::writeCheckpoint(path, page);
    }
    static bool recoverCheckpoint(const std::string& path, NotebookDocument& doc) {
        return storage_detail::recoverCheckpoint(path, doc);
    }

    static bool openBoard(const std::string& base, NotebookDocument& result, bool compact = false) {
        return storage_detail::openBoard(base, result, compact);
    }
    template<class Visit>
    static bool readPages(const std::string& path, size_t& activeIndex, Visit visit) {
        return storage_detail::readPages(path, activeIndex, std::move(visit));
    }
    static bool loadDocument(const std::string& path, NotebookDocument& document, bool compact = false) {
        return storage_detail::loadDocument(path, document, compact);
    }
    static bool unpack(NotebookPage& page) {
        return storage_detail::unpack(page);
    }
    static bool parseNotebook(std::string_view bytes, Canvas& canvas, bool withItems) {
        return storage_detail::parseNotebook(bytes, canvas, withItems);
    }

    static bool exportSVG(const std::string& path, const Canvas& canvas) {
        return storage_detail::exportSVG(path, canvas);
    }
    static bool exportPNG(const std::string& path, const Surface8& surf) {
        return storage_detail::exportPNG(path, surf);
    }
    static bool writePNG(std::ostream& out, const Surface8& surf) {
        return storage_detail::writePNG(out, surf);
    }

    static std::vector<std::string> listNotebooks(const std::string& dir, LibraryFiles* files = nullptr) {
        return storage_detail::listNotebooks(dir, files);
    }
    static bool deleteNotebook(const std::string& dir, const std::string& id) {
        return storage_detail::deleteNotebook(dir, id);
    }
    static bool saveFittedThumbnail(const std::string& path, const Canvas& canvas,
                                    const std::atomic<bool>* cancelled = nullptr) {
        return storage_detail::saveFittedThumbnail(path, canvas, cancelled);
    }
    static void renderFitted(const Canvas& canvas, Surface8& thumb) {
        storage_detail::renderFitted(canvas, thumb);
    }
    static std::shared_ptr<Surface8> loadThumbnail(const std::string& path) {
        return storage_detail::loadThumbnail(path);
    }
};

} // namespace inkcanvas
