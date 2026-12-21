#pragma once

#include "storage.hpp"
#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace inkcanvas {

// Keep the directory snapshot separate from the current search and sort order.
// A page turn only loads the thumbnails for the new page.
class NoteLibrary {
public:
    struct FolderInfo {
        std::string name;
        size_t count = 0;
    };

private:
    struct Entry {
        std::string id, title, key, folder;
    };
    std::vector<Entry> entries;

public:
    static std::string fold(std::string value) {
        for (size_t i = 0; i < value.size(); ++i) {
            auto ch = static_cast<unsigned char>(value[i]);
            if (ch >= 'A' && ch <= 'Z') value[i] += 'a' - 'A';
            // Latin-1 capitals in UTF-8, excluding the multiplication sign.
            if (ch == 0xc3 && i+1 < value.size()) {
                auto next = static_cast<unsigned char>(value[i+1]);
                if (next >= 0x80 && next <= 0x9e && next != 0x97) value[i+1] = char(next+32);
            }
        }
        return value;
    }

private:
    static std::string defaultTitle(const std::string& id) {
        return id.starts_with("notebook_") ? "Note " + id.substr(9) : id;
    }

public:
    size_t firstUnused = 1;

    static std::string title(const std::string& dir, const std::string& id) {
        std::string text;
        if (Storage::readFile(dir + "/" + id + ".title", text, 256) && !text.empty()) return text;
        return defaultTitle(id);
    }

    bool scan(const std::string& dir, std::vector<FolderInfo>& outFolders) {
        Storage::LibraryFiles files;
        auto names = Storage::listNotebooks(dir, &files);
        bool registryOk;
        auto registered = Storage::loadFolders(dir, &registryOk);
        firstUnused = files.firstUnused;
        outFolders.clear();
        entries.clear();
        entries.reserve(names.size());
        std::unordered_map<std::string, size_t> counts;
        counts.reserve(registered.size());
        for (const auto& name : registered)
            counts.emplace(name, 0);
        for (auto& id : names) {
            std::string folder;
            if (files.folders.contains(id)) {
                std::string raw;
                if (Storage::readFile(dir + "/" + id + ".folder", raw, 48)) {
                    folder = Storage::cleanName(std::move(raw));
                    if (!folder.empty()) ++counts[folder];
                }
            }
            auto text = files.titles.contains(id) ? title(dir, id) : defaultTitle(id);
            auto key = fold(text);
            entries.push_back({std::move(id), std::move(text), std::move(key), std::move(folder)});
        }
        outFolders.reserve(counts.size());
        for (auto& [name, count] : counts)
            outFolders.push_back({name, count});
        std::sort(outFolders.begin(), outFolders.end(), [](const FolderInfo& a, const FolderInfo& b) {
            auto fa = fold(a.name);
            auto fb = fold(b.name);
            if (fa != fb) return fa < fb;
            return a.name < b.name;
        });
        return registryOk && !files.incomplete;
    }

    bool contains(const std::string& id) const {
        return std::any_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.id == id; });
    }

    size_t size() const { return entries.size(); }

    std::vector<std::string> notesInFolder(const std::string& folder) const {
        std::vector<std::string> ids;
        for (const auto& entry : entries)
            if (entry.folder == folder) ids.push_back(entry.id);
        return ids;
    }

    std::vector<std::string> notesInFolders(const std::unordered_set<std::string>& folders) const {
        std::vector<std::string> ids;
        for (const auto& entry : entries)
            if (folders.contains(entry.folder)) ids.push_back(entry.id);
        return ids;
    }

    template<class Emit>
    void filter(const std::string& currentFolder, const std::string& search, bool alphabetic, Emit emit) const {
        auto query = fold(search);
        std::vector<const Entry*> matches;
        matches.reserve(entries.size());
        for (const auto& entry : entries) {
            if (!query.empty()) {
                if (!currentFolder.empty() && entry.folder != currentFolder) continue;
                if (entry.key.find(query) == std::string::npos) continue;
            } else {
                if (entry.folder != currentFolder) continue;
            }
            matches.push_back(&entry);
        }
        if (alphabetic)
            std::stable_sort(matches.begin(), matches.end(), [](auto a, auto b) { return a->key < b->key; });
        for (auto entry : matches) emit(entry->id, entry->title, entry->folder);
    }
};

} // namespace inkcanvas
