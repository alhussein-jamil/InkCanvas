#pragma once

#include "storage.hpp"
#include <chrono>

namespace inkcanvas {

class Trash {
    // Move the primary file last. A failed sidecar move leaves the original
    // notebook accessible. Never replace another note during restoration.
    static constexpr const char* suffixes[] = {
        ".title", ".thumb", ".pin", ".folder", ".indb.journal", ".inkc", ".indb"
    };

    static bool move(const std::string& from, const std::string& to) {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<std::string> files;
        bool primary = false;
        for (auto ext : suffixes) {
            if (fs::symlink_status(to + ext, ec).type() != fs::file_type::not_found) return false;
            auto status = fs::symlink_status(from + ext, ec);
            if (status.type() == fs::file_type::not_found) continue;
            if (ec || !fs::is_regular_file(status)) return false;
            files.emplace_back(ext);
            primary |= files.back() == ".indb" || files.back() == ".inkc";
        }
        if (!primary) return false;
        for (size_t i = 0; i < files.size(); ++i) {
            fs::rename(from + files[i], to + files[i], ec);
            if (!ec) continue;
            while (i) {
                --i;
                fs::rename(to + files[i], from + files[i], ec);
            }
            return false;
        }
        return true;
    }

public:
    static bool put(const std::string& dir, const std::string& id) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto root = dir + "/.trash";
        fs::create_directories(root, ec);
        if (ec || fs::is_symlink(root, ec) || ec) return false;
        auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        return move(dir + "/" + id, root + "/" + std::to_string(stamp) + "-" + id);
    }

    static std::vector<std::string> list(const std::string& dir) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto root = dir + "/.trash";
        if (!fs::is_directory(fs::symlink_status(root, ec))) return {};
        auto files = Storage::listNotebooks(root);
        std::erase_if(files, [](const auto& entry) {
            auto split = entry.find('-');
            return split == 0 || split == std::string::npos || split + 1 == entry.size() ||
                   entry.find_first_not_of("0123456789") != split;
        });
        std::sort(files.begin(), files.end(), std::greater<>{});
        return files;
    }

    static bool restore(const std::string& dir, const std::string& entry, const std::string& id) {
        auto split = entry.find('-');
        std::string original = entry.substr(split+1);
        auto source = dir + "/.trash/" + entry;
        if (split != std::string::npos && !original.empty() &&
            move(source, dir + "/" + original)) return true;
        return !id.empty() && id != original && move(source, dir + "/" + id);
    }

    static uint64_t bytes(const std::string& dir, const std::string& entry) {
        uint64_t result = 0;
        for (auto ext : suffixes) {
            std::error_code ec;
            auto size = std::filesystem::file_size(dir + "/.trash/" + entry + ext, ec);
            if (!ec) result += size;
        }
        return result;
    }
};

} // namespace inkcanvas
