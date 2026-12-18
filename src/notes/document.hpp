#pragma once

#include "canvas.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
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
        if (index >= pages.size()) return false;
        if (index != active) {
            record(Change::Navigate);
            active = index;
        }
        return true;
    }

    NotebookPage* addPage(const std::string& name = "") {
        Canvas blank;
        if (auto* page = activePage()) blank.bg_template = page->canvas.bg_template;
        return addPage(std::move(blank), name);
    }

    NotebookPage* addPage(Canvas canvas, const std::string& name = "") {
        if (pages.size() >= 512 || name.size() > 512) return nullptr;
        uint32_t id = 1;
        while (std::any_of(pages.begin(), pages.end(), [id](const auto& p) { return p.id == id; }))
            ++id;
        record(Change::Page, pages.size());
        pages.push_back({id, name.empty() ? "Page " + std::to_string(pages.size()+1) : name,
                         std::move(canvas)});
        active = pages.size()-1;
        return &pages.back();
    }

    bool removeActive() {
        if (pages.size() <= 1 || active >= pages.size()) return false;
        auto& edit = record(Change::Page, active);
        edit.page.emplace(std::move(pages[active]));
        pages.erase(pages.begin() + active);
        std::erase_if(pdfAnnotations, [&](auto& link) {
            if (link.annotationPage == active+1) return true;
            if (link.annotationPage > active+1) --link.annotationPage;
            return false;
        });
        active = std::min(active, pages.size()-1);
        return true;
    }

    bool renameActive(const std::string& name) {
        auto* page = activePage();
        if (!page || name.empty() || name.size() > 512) return false;
        if (page->name != name) {
            record(Change::Rename, active).name = std::move(page->name);
            page->name = name;
        }
        return true;
    }

    bool addPDFAnnotation(const std::string& sourcePath, uint32_t sourcePage,
                          uint32_t annotationPage = 1) {
        if (sourcePath.empty() || sourcePath.size() > 4096 || pdfAnnotations.size() >= 256 ||
            !annotationPage || annotationPage > pages.size()) return false;
        record(Change::Links);
        pdfAnnotations.push_back({sourcePath, sourcePage, annotationPage,
                                  pages[annotationPage-1].canvas.activeLayerId});
        return true;
    }

    bool undo() { return replay(undo_, redo_); }
    bool redo() { return replay(redo_, undo_); }
    bool dirty = false;

private:
    // Only a removed page owns a canvas in history. Navigation never copies ink.
    enum class Change { Navigate, Page, Rename, Links };
    struct Edit {
        Change change;
        size_t active, index;
        std::optional<NotebookPage> page;
        std::string name;
        std::vector<PDFAnnotationLink> links;
    };
    std::vector<Edit> undo_, redo_;

    Edit& record(Change change, size_t index = 0) {
        if (undo_.size() == 200) undo_.erase(undo_.begin());
        redo_.clear();
        undo_.push_back({change, active, index, {}, {}, {}});
        if (change == Change::Page || change == Change::Links)
            undo_.back().links = pdfAnnotations;
        dirty = true;
        return undo_.back();
    }

    bool replay(std::vector<Edit>& from, std::vector<Edit>& to) {
        if (from.empty()) return false;
        auto& edit = from.back();
        if (edit.change == Change::Page) {
            if (edit.page) {
                pages.insert(pages.begin()+edit.index, std::move(*edit.page));
                edit.page.reset();
            } else {
                edit.page.emplace(std::move(pages[edit.index]));
                pages.erase(pages.begin()+edit.index);
            }
        }
        if (edit.change == Change::Page || edit.change == Change::Links)
            pdfAnnotations.swap(edit.links);
        if (edit.change == Change::Rename) pages[edit.index].name.swap(edit.name);
        std::swap(active, edit.active);
        to.push_back(std::move(edit));
        from.pop_back();
        dirty = true;
        return true;
    }
};

} // namespace inkcanvas
