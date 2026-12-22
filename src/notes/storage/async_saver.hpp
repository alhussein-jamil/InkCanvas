#pragma once

#include "format.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <unistd.h>
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#endif

namespace inkcanvas {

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
        pending_.document.pages.push_back({pageId, {}, storage_detail::snapshot(canvas)});
        pending_.checkpoint = true;
        has_pending_ = true;
        lk.unlock();
        cv_.notify_one();
    }

    // Write metadata after the note. For each path, keep the newest value.
    void enqueue(std::string documentPath, storage_detail::DocumentSnapshot document,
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
        storage_detail::DocumentSnapshot document;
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
                if (!storage_detail::writeCheckpoint(job.documentPath, doc.pages.front()))
                    std::fprintf(stderr, "InkCanvas: checkpoint skipped: %s\n", job.documentPath.c_str());
            } else if (!storage_detail::writeDocument(job.documentPath, doc)) {
                failed = true;
                std::fprintf(stderr, "InkCanvas: background note save failed: %s\n", job.documentPath.c_str());
            } else {
                committed_ = true;
                ::unlink((job.documentPath + ".journal").c_str());
                if (!job.thumbPath.empty() && !cancelThumbnail_) {
                    Canvas view;
                    const auto& note = *doc.pages[doc.active].note;
                    bool ok = storage_detail::parseNotebook(note.head, view, false);
                    view.items = note.items;
                    if (!ok || !storage_detail::saveFittedThumbnail(job.thumbPath, view, &cancelThumbnail_))
                        std::fprintf(stderr, "InkCanvas: thumbnail save failed: %s\n", job.thumbPath.c_str());
                }
                for (const auto& [path, text] : job.texts)
                    if (!storage_detail::writeTextAtomic(path, text))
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
