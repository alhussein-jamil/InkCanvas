#pragma once

#include "canvas.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

namespace inkcanvas {

enum class SupportedImportKind : uint8_t {
    Unknown = 0,
    ImagePng = 1,
    ImageJpeg = 2,
    ImageBmp = 3,
    InkCanvasNote = 4,
    InkCanvasDocument = 5,
    PdfForAnnotation = 6,
};

struct SupportedImportProbe {
    SupportedImportKind kind = SupportedImportKind::Unknown;
    std::string extension;
    bool supported = false;
    bool layoutImport = false;
};

inline SupportedImportProbe probeSupportedImport(const std::string& path) {
    SupportedImportProbe result;
    auto dot = path.rfind('.');
    if (dot == std::string::npos) return result;
    result.extension = path.substr(dot + 1);
    std::transform(result.extension.begin(), result.extension.end(), result.extension.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (result.extension == "png") {
        result.kind = SupportedImportKind::ImagePng;
        result.supported = true;
    } else if (result.extension == "jpg" || result.extension == "jpeg") {
        result.kind = SupportedImportKind::ImageJpeg;
        result.supported = true;
    } else if (result.extension == "bmp") {
        result.kind = SupportedImportKind::ImageBmp;
        result.supported = true;
    } else if (result.extension == "inkc") {
        result.kind = SupportedImportKind::InkCanvasNote;
        result.supported = true;
    } else if (result.extension == "indb") {
        result.kind = SupportedImportKind::InkCanvasDocument;
        result.supported = true;
    } else if (result.extension == "pdf") {
        result.kind = SupportedImportKind::PdfForAnnotation;
        result.supported = true;
        result.layoutImport = false;
    }
    return result;
}

struct PDFAnnotationLink {
    std::string sourcePath;
    uint32_t sourcePage = 0;
    uint32_t annotationPage = 1;
    uint32_t layerId = 1;
};

struct NotebookPage {
    uint32_t id = 1;
    std::string name = "Page 1";
    Canvas canvas;
};

class NotebookDocument {
public:
    std::vector<NotebookPage> pages{{}};
    std::vector<PDFAnnotationLink> pdfAnnotations;
    size_t active = 0;

    size_t pageCount() const { return pages.size(); }

    NotebookPage* activePage() {
        return pages.empty() ? nullptr : &pages[std::min(active, pages.size() - 1)];
    }

    const NotebookPage* activePage() const {
        return pages.empty() ? nullptr : &pages[std::min(active, pages.size() - 1)];
    }

    bool switchTo(size_t index) {
        if (index >= pages.size() || index == active) return index == active;
        record();
        active = index;
        dirty = true;
        return true;
    }

    NotebookPage* addPage(const std::string& name = "") {
        if (pages.size() >= 512) return nullptr;
        record();
        uint32_t id = 1;
        for (const auto& page : pages) id = std::max(id, page.id + 1);
        NotebookPage page;
        page.id = id;
        page.name = name.empty() ? "Page " + std::to_string(pages.size() + 1) : name;
        if (activePage()) page.canvas.bg_template = activePage()->canvas.bg_template;
        pages.push_back(std::move(page));
        active = pages.size() - 1;
        dirty = true;
        return &pages.back();
    }

    NotebookPage* addPage(const Canvas& copy, const std::string& name = "") {
        if (pages.size() >= 512) return nullptr;
        record();
        uint32_t id = 1;
        for (const auto& page : pages) id = std::max(id, page.id + 1);
        NotebookPage page;
        page.id = id;
        page.name = name.empty() ? "Page " + std::to_string(pages.size() + 1) : name;
        page.canvas = copy;
        pages.push_back(std::move(page));
        active = pages.size() - 1;
        dirty = true;
        return &pages.back();
    }

    bool removeActive() {
        if (pages.size() <= 1) return false;
        record();
        pages.erase(pages.begin() + static_cast<std::ptrdiff_t>(active));
        active = std::min(active, pages.size() - 1);
        dirty = true;
        return true;
    }

    bool renameActive(const std::string& name) {
        if (name.empty() || name.size() > 512) return false;
        NotebookPage* page = activePage();
        if (!page || page->name == name) return page != nullptr;
        record();
        page->name = name;
        dirty = true;
        return true;
    }

    bool addPDFAnnotation(const std::string& sourcePath, uint32_t sourcePage,
                          uint32_t annotationPage = 1) {
        if (sourcePath.empty() || sourcePath.size() > 4096 || pdfAnnotations.size() >= 256)
            return false;
        record();
        NotebookPage* page = activePage();
        PDFAnnotationLink link;
        link.sourcePath = sourcePath;
        link.sourcePage = sourcePage;
        link.annotationPage = annotationPage;
        link.layerId = page ? page->canvas.activeLayerId : 1;
        pdfAnnotations.push_back(std::move(link));
        dirty = true;
        return true;
    }

    bool undo() {
        if (undo_.empty()) return false;
        redo_.push_back(capture());
        restore(undo_.back());
        undo_.pop_back();
        dirty = true;
        return true;
    }

    bool redo() {
        if (redo_.empty()) return false;
        undo_.push_back(capture());
        restore(redo_.back());
        redo_.pop_back();
        dirty = true;
        return true;
    }

    bool dirty = false;

private:
    struct Snapshot {
        std::vector<NotebookPage> pages;
        std::vector<PDFAnnotationLink> pdfAnnotations;
        size_t active = 0;
    };
    std::vector<Snapshot> undo_, redo_;

    Snapshot capture() const {
        Snapshot snapshot;
        snapshot.pages = pages;
        snapshot.pdfAnnotations = pdfAnnotations;
        snapshot.active = active;
        return snapshot;
    }

    void restore(const Snapshot& snapshot) {
        pages = snapshot.pages;
        pdfAnnotations = snapshot.pdfAnnotations;
        active = std::min(snapshot.active, pages.empty() ? size_t(0) : pages.size() - 1);
    }

    void record() {
        undo_.push_back(capture());
        if (undo_.size() > 200) undo_.erase(undo_.begin());
        redo_.clear();
    }
};

} // namespace inkcanvas
