#pragma once

#include "canvas.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace inkcanvas {

enum class ImportKind { Unknown, Image, Page, Notebook };

inline ImportKind classifyImport(std::string_view path) {
    auto dot = path.rfind('.');
    if (dot == std::string_view::npos || path.find('/', dot) != std::string_view::npos)
        return ImportKind::Unknown;
    std::string extension(path.substr(dot + 1));
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "bmp")
        return ImportKind::Image;
    if (extension == "inkc") return ImportKind::Page;
    if (extension == "indb") return ImportKind::Notebook;
    return ImportKind::Unknown;
}

struct NotebookPage {
    uint32_t id = 1;
    std::string name = "Page 1";
    Canvas canvas;
    // The workspace can retain validated, unopened pages in their on-disk form.
    std::shared_ptr<const std::string> encoded{};
};

class NotebookDocument {
public:
    std::vector<NotebookPage> pages{{}};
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
        active = index;
        return true;
    }

    NotebookPage* addPage(const std::string& name = "") {
        Canvas blank;
        if (auto* page = activePage()) {
            blank.bg_template = page->canvas.bg_template;
        }
        return addPage(std::move(blank), name);
    }

    NotebookPage* addPage(Canvas canvas, const std::string& name = "") {
        if (pages.size() >= 512 || name.size() > 512) return nullptr;
        uint32_t id = 1;
        while (std::any_of(pages.begin(), pages.end(), [id](const auto& p) { return p.id == id; }))
            ++id;
        record(Change::Page, pages.size());
        std::string pageName = name;
        if (pageName.empty()) {
            size_t suffix = pages.size() + 1;
            auto exists = [&](const std::string& candidate) {
                return std::any_of(pages.begin(), pages.end(), [&](const auto& p) {
                    return p.name == candidate;
                });
            };
            do { pageName = "Page " + std::to_string(suffix++); } while (exists(pageName));
        }
        pages.push_back({id, std::move(pageName), std::move(canvas)});
        active = pages.size()-1;
        return &pages.back();
    }

    bool removeActive() {
        if (pages.size() <= 1 || active >= pages.size()) return false;
        auto& edit = record(Change::Page, active);
        edit.page.emplace(std::move(pages[active]));
        pages.erase(pages.begin() + active);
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

    bool canRestorePage() const {
        return !undo_.empty() && undo_.back().page.has_value();
    }

    bool undo() { return replay(undo_, redo_); }
    bool redo() { return replay(redo_, undo_); }
    bool dirty = false;

private:
    // Only a removed page owns a canvas in history. Navigation never copies ink.
    enum class Change { Page, Rename };
    struct Edit {
        Change change;
        size_t active, index;
        std::optional<NotebookPage> page;
        std::string name;
    };
    std::vector<Edit> undo_, redo_;

    Edit& record(Change change, size_t index = 0) {
        if (undo_.size() == 200) undo_.erase(undo_.begin());
        redo_.clear();
        undo_.push_back({change, active, index, {}, {}});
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
        if (edit.change == Change::Rename) pages[edit.index].name.swap(edit.name);
        std::swap(active, edit.active);
        to.push_back(std::move(edit));
        from.pop_back();
        dirty = true;
        return true;
    }
};

} // namespace inkcanvas
