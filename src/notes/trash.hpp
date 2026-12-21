#pragma once

#include "storage.hpp"
#include <chrono>

namespace inkcanvas {

class Trash {
    // Move the primary file last. A failed sidecar move leaves the original
    // notebook accessible. Never replace another note during restoration.
    static constexpr const char* suffixes[] = {
        ".title", ".thumb", ".pin", ".page", ".folder", ".indb.journal", ".inkc", ".indb"
    };

    static bool safeName(const std::string& value) {
        return !value.empty() && value != "." && value != ".." && value.size() <= 255 &&
               value.find_first_of("/\r\n") == std::string::npos && value.find('\0') == std::string::npos;
    }

    static bool validEntry(const std::string& entry) {
        auto split = entry.find('-');
        return safeName(entry) && split > 0 && split != std::string::npos &&
               split + 1 < entry.size() && entry.find_first_not_of("0123456789") == split;
    }

    // Only the primary rename commits the move. The journal lives on the same
    // volume and names exactly the sidecars that existed when the move began.
    static bool move(const std::string& dir, const std::string& id,
                     const std::string& entry, bool restoring) {
        namespace fs = std::filesystem;
        if (!safeName(id) || !validEntry(entry) || !recover(dir)) return false;
        std::error_code ec;
        const auto root = dir + "/.trash";
        if (!fs::is_directory(fs::symlink_status(root, ec))) return false;
        auto from = dir + "/" + id, to = root + "/" + entry;
        if (restoring) std::swap(from, to);
        std::string mask;
        for (auto ext : suffixes) {
            if (fs::symlink_status(to + ext, ec).type() != fs::file_type::not_found) return false;
            auto status = fs::symlink_status(from + ext, ec);
            if (status.type() == fs::file_type::not_found) mask += '0';
            else if (!ec && fs::is_regular_file(status)) mask += '1';
            else return false;
        }
        if (mask.ends_with("00")) return false;
        const auto journal = root + "/pending";
        if (!Storage::writeTextAtomic(journal, mask + "\n" + id + "\n" + entry)) return false;
        for (size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != '1') continue;
            fs::rename(from + suffixes[i], to + suffixes[i], ec);
            if (ec) {
                recover(dir);
                return false;
            }
        }
        return finish(dir);
    }

    static bool finish(const std::string& dir) {
        const auto root = dir + "/.trash";
        if (!Storage::syncDirectory(dir) || !Storage::syncDirectory(root)) return false;
        return ::unlink((root + "/pending").c_str()) == 0 && Storage::syncDirectory(root);
    }

public:
    static bool recover(const std::string& dir) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto root = dir + "/.trash";
        auto status = fs::symlink_status(root, ec);
        if (status.type() == fs::file_type::not_found) return true;
        if (!fs::is_directory(status)) return false;
        const auto journal = root + "/pending";
        status = fs::symlink_status(journal, ec);
        if (status.type() == fs::file_type::not_found) return true;
        std::string raw;
        if (!fs::is_regular_file(status) || !Storage::readFile(journal, raw, 1024)) return false;
        const auto first = raw.find('\n'), last = raw.rfind('\n');
        if (first != std::size(suffixes) || last <= first) return false;
        auto mask = raw.substr(0, first), id = raw.substr(first+1, last-first-1), entry = raw.substr(last+1);
        if (!safeName(id) || !validEntry(entry) || mask.ends_with("00") ||
            mask.find_first_not_of("01") != std::string::npos) return false;
        auto live = dir + "/" + id, trash = root + "/" + entry;
        std::string location = mask;
        for (size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != '1') continue;
            auto a = fs::symlink_status(live + suffixes[i], ec);
            auto b = fs::symlink_status(trash + suffixes[i], ec);
            if (fs::is_regular_file(a) && b.type() == fs::file_type::not_found) location[i] = 'L';
            else if (fs::is_regular_file(b) && a.type() == fs::file_type::not_found) location[i] = 'T';
            else return false;
        }
        const char primary = location[mask.rfind('1')];
        if (primary == 'T') std::swap(live, trash);
        for (size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != '1' || location[i] == primary) continue;
            fs::rename(trash + suffixes[i], live + suffixes[i], ec);
            if (ec) return false;
        }
        return finish(dir);
    }

    static bool put(const std::string& dir, const std::string& id) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto root = dir + "/.trash";
        fs::create_directories(root, ec);
        if (ec || fs::is_symlink(root, ec) || ec) return false;
        auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        return move(dir, id, std::to_string(stamp) + "-" + id, false);
    }

    static std::vector<std::string> list(const std::string& dir) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto root = dir + "/.trash";
        if (!fs::is_directory(fs::symlink_status(root, ec))) return {};
        auto files = Storage::listNotebooks(root);
        std::erase_if(files, [](const auto& entry) { return !validEntry(entry); });
        std::sort(files.begin(), files.end(), std::greater<>{});
        return files;
    }

    static bool restore(const std::string& dir, const std::string& entry, const std::string& id) {
        if (!validEntry(entry)) return false;
        std::string original = entry.substr(entry.find('-')+1);
        if (move(dir, original, entry, true)) return true;
        return !id.empty() && id != original && move(dir, id, entry, true);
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
