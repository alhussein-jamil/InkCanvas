#pragma once

#include "../gfx/surface.hpp"
#include "../ui/chrome.hpp"
#include "ink_preview.hpp"
#include "inkview_bridge.hpp"
#include "telemetry.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

namespace inkcanvas {

enum class Presentation : uint8_t { Normal, Repaint, Force, Repair };

enum class DisplayMode : uint8_t { Idle, Handwrite, FastA2, Partial, Full };

// Coordinates framebuffer copies and display submissions for e-ink panels.
//
// On PocketBook PB1030 (Rockchip RK3566, epdc_rockchip), /dev/ebc maintains a
// shared ring of 3-4 full-screen DMA buffers across processes. Submitting a
// sub-rectangle update writes only that rectangle into whichever buffer EBC
// hands out; any stale pixels left from the previous app outside that rect
// survive in that buffer. Overlapping or back-to-back updates across waveform
// modes or disjoint regions can expose those stale pixels on the panel.
//
// This presenter enforces:
//   1. Non-blocking pen, touch, and partial paths (only Full updates,
//      ExitUpdateA2, and resetMode() call WaitForUpdateComplete when busy).
//   2. Single-flight Partial coalescing and busy-flag deferral.
//   3. Immediate concurrent 4-slot pool scrubbing on startup, resume,
//      orientation change, OS overlay return, and settled full-screen view
//      transitions (identical full-screen submissions issued back-to-back so
//      both FIFO and LIFO /dev/ebc free lists get scrubbed immediately).
//   4. Stall detection (stalledRecently) so gesture timers do not fire
//      falsely after a slow /dev/ebc driver call.
class DisplayPresenter {
public:
    // The ring has four buffers. Submitting four back-to-back full-screen
    // updates with identical pixels forces every FIFO or LIFO slot to be
    // refreshed before subsequent sub-rect updates can expose stale content.
    static constexpr int kEbcPoolScrubPasses = 4;
    static constexpr int kEbcRectAlign = 16; // RK3566 EBC DMA 64-bit AXI alignment (16 px at 4bpp)
    static constexpr int64_t kBusyDeferLimitMs = 250;
    static constexpr int64_t kQuietReplayMs = 1000;
    static constexpr int64_t kStallDetectUs = 120000;
    static constexpr int64_t kStallHoldoffMs = 500;
    static constexpr int kActiveTickMs = 10;
    static constexpr int kIdleTickMs = 80;

    struct Backend {
        const InkViewAPI* iv = nullptr;
        FrameTelemetry* telemetry = nullptr;
        std::function<int64_t()> nowMs;
        std::function<int64_t()> nowUs;
        std::function<IvCanvas*()> acquireFramebuffer;
        std::function<void()> releaseFramebuffer;
        std::function<const Surface8*()> surface;
        std::function<const std::vector<NativeLabel>&()> nativeLabels;
        std::function<void()> reconcileDisplay;
        std::function<void(const RectI&)> drawLabels;
        std::function<bool()> contactDown;
        std::function<bool()> idle;
        std::function<bool()> activeStylus;
        std::function<bool()> hasTimer;
    };

    explicit DisplayPresenter(Backend backend) : backend_(std::move(backend)) {}

    void schedulePoolScrub() { poolScrubPending_ = true; }
    bool poolScrubPending() const { return poolScrubPending_; }
    bool stalledRecently(int64_t now) const { return now < stalledUntilMs_; }
    DisplayMode lastMode() const { return lastMode_; }
    void resetMode() {
        if (lastMode_ != DisplayMode::Idle && isUpdateInProcess() && backend_.iv)
            backend_.iv->waitForUpdateComplete();
        lastMode_ = DisplayMode::Idle;
        fastDamage_ = {};
        leadDamage_ = {};
        pendingPartials_.clear();
        viewQueuedAt_ = 0;
        busySince_ = 0;
        lastActivityMs_ = backend_.nowMs();
    }

    // Leave the latest camera position pending while the panel or the input
    // queue is busy. Bound the wait on firmware with stale status reports.
    bool navigationReady() const {
        if (fastDamage_.empty()) return true;
        const int64_t elapsed = backend_.nowMs() - lastPreviewEnd_;
        if (elapsed < previewGap_) return false;
        if (elapsed < 120 && isUpdateInProcess()) return false;
        return elapsed >= 64 || pendingHwEvents() <= 1;
    }

    // Drain a batch of refresh requests from the workspace, coalescing
    // consecutive nearby Partial requests without spanning distant canvas area.
    void flush(const std::function<RefreshRequest()>& nextRequest, bool forceAll) {
        RefreshRequest batchedPartial;
        auto flushBatched = [&]() {
            if (batchedPartial.kind != RefreshKind::None && !batchedPartial.rect.empty()) {
                present(batchedPartial, forceAll ? Presentation::Force : Presentation::Normal);
                batchedPartial.clear();
            }
        };
        for (;;) {
            RefreshRequest req = nextRequest();
            if (req.kind == RefreshKind::None || req.rect.empty()) break;
            if (req.kind == RefreshKind::Partial) {
                if (batchedPartial.kind != RefreshKind::None &&
                    !shouldCoalescePartial(batchedPartial.rect, req.rect))
                    flushBatched();
                batchedPartial.merge(RefreshKind::Partial, req.rect);
                continue;
            }
            flushBatched();
            present(req, forceAll ? Presentation::Force : Presentation::Normal);
        }
        flushBatched();
        settle();
    }

    void present(const RefreshRequest& req, Presentation policy = Presentation::Normal) {
        if (req.kind == RefreshKind::None || req.rect.empty()) return;

        const bool contact = backend_.contactDown();
        const bool isIdle = backend_.idle();
        const bool settled = !contact && isIdle && fastDamage_.empty() &&
            (req.kind == RefreshKind::Partial || req.kind == RefreshKind::Fast);
        const bool mayDefer = policy == Presentation::Normal ||
            (policy == Presentation::Repaint && !pendingPartials_.empty());

        // Defer settled UI updates while the controller reads the shared buffer.
        if (settled && mayDefer && backend_.hasTimer() && isUpdateInProcess()) {
            const auto now = backend_.nowMs();
            if (pendingPartials_.empty()) viewQueuedAt_ = now;
            if (now - viewQueuedAt_ < kBusyDeferLimitMs) {
                trace("busy", req.kind, req.rect);
                // Do not let a speculative full-screen OS Repaint expand an
                // already queued small UI damage rect to the whole screen.
                if (policy != Presentation::Repaint) queuePendingPartial(req.rect);
                return;
            }
        }

        const Surface8* surf = backend_.surface();
        IvCanvas* fb = backend_.acquireFramebuffer();
        if (!surf || !fb || !fb->addr || fb->width != surf->width || fb->height != surf->height ||
            (fb->depth != 8 && fb->depth != 24 && fb->depth != 32) ||
            fb->scanline < int64_t(fb->width) * (fb->depth / 8)) {
            backend_.releaseFramebuffer();
            if (retry_.empty()) retryStarted_ = backend_.nowUs();
            retry_.include(req.rect);
            return;
        }

        const RectI oldLead = leadDamage_.clipped(fb->width, fb->height);
        leadDamage_ = {};
        const bool recovering = !retry_.empty();
        RectI r = req.rect.clipped(fb->width, fb->height);
        // Never paint a sub-rect stroke onto a framebuffer that still holds a
        // deferred full-screen Home/menu view.
        if (!pendingPartials_.empty() &&
            (req.kind == RefreshKind::Handwrite || req.kind == RefreshKind::Fast)) {
            const bool hasFullPending = std::any_of(
                pendingPartials_.begin(), pendingPartials_.end(),
                [&](const RectI& q) { return isFullRect(q, fb->width, fb->height); });
            if (hasFullPending) {
                const int64_t now = backend_.nowMs();
                recordQueuedViewDelay(now);
                pendingPartials_.clear();
                blitAndSubmitFullPartial(*surf, *fb);
                lastActivityMs_ = now;
                return;
            }
        }
        std::vector<RectI> deferredDisjoint;
        if (!pendingPartials_.empty() && (settled || req.kind == RefreshKind::Full)) {
            recordQueuedViewDelay(backend_.nowMs());
            std::vector<RectI> queued = std::move(pendingPartials_);
            pendingPartials_.clear();
            for (const RectI& q : queued) {
                RectI clipped = q.clipped(fb->width, fb->height);
                if (clipped.empty()) continue;
                trace("release", req.kind, clipped);
                if (req.kind == RefreshKind::Full) {
                    policy = Presentation::Force;
                } else if (shouldCoalescePartial(r, clipped)) {
                    r.include(clipped);
                    policy = Presentation::Force;
                } else {
                    deferredDisjoint.push_back(clipped);
                }
            }
            if (req.kind == RefreshKind::Full) deferredDisjoint.clear();
        }
        if (recovering) {
            if (backend_.telemetry)
                backend_.telemetry->retryTime.add(
                    static_cast<uint64_t>(std::max<int64_t>(0, backend_.nowUs() - retryStarted_)));
            r.include(retry_.clipped(fb->width, fb->height));
            retry_ = {};
            policy = Presentation::Force;
        }

        // Keep oldLead inside the same submission whenever possible so we do
        // not emit two un-synchronized updates back-to-back.
        const bool mergeLead = !oldLead.empty() &&
            ((req.kind == RefreshKind::Handwrite && req.handwrite == HandwriteMode::Ink) ||
             rectsOverlap(oldLead.expanded(32), r));
        if (mergeLead) {
            r.include(oldLead);
        } else if (!oldLead.empty()) {
            const auto& labels = backend_.nativeLabels();
            if (fb->depth == 8 && labels.empty()) {
                drainBeforeWrite(DisplayMode::Handwrite, oldLead);
                ink_.track(oldLead, backend_.nowMs());
                RectI leadRestored = InkPreview::restore(*surf, fb->addr, fb->scanline, oldLead);
                if (!leadRestored.empty())
                    submit(RefreshKind::Handwrite, alignRect(leadRestored, fb->width, fb->height));
            } else {
                drainBeforeWrite(DisplayMode::Partial, oldLead);
                surf->blitToFramebuffer(fb->addr, fb->width, fb->height, fb->scanline, fb->depth, oldLead);
                submit(RefreshKind::Partial, oldLead);
            }
        }
        if (r.empty()) return;

        const int64_t copyStart = backend_.nowUs();
        const auto& labels = backend_.nativeLabels();
        auto kind = recovering && req.kind != RefreshKind::Full ? RefreshKind::Partial : req.kind;
        // Only transient previews need an idle replay. A settled menu already
        // receives a grayscale update covering the complete requested region.
        // Timer-driven chrome changes (such as badge restore) must not push an existing replay deadline back.
        if ((kind == RefreshKind::Handwrite && (!replayAt_ || contact || !isIdle)) ||
            (kind == RefreshKind::Fast && contact))
            replayAt_ = backend_.nowMs() + kQuietReplayMs;

        if (kind == RefreshKind::Handwrite) {
            const bool drawing = req.handwrite == HandwriteMode::Ink;
            const bool gcOrFullActive = lastMode_ == DisplayMode::Partial ||
                                        lastMode_ == DisplayMode::Full;
            const bool deferrableChrome = req.handwrite == HandwriteMode::Restore ||
                                          (!drawing && !contact && isIdle);
            // Defer non-ink chrome restores only while a GC16/Full update is
            // actually in flight, never during active DU writing (which caused
            // queued-view stalls up to 4 s and injected GC16 mid-stroke).
            if (deferrableChrome && policy == Presentation::Normal &&
                backend_.hasTimer() && gcOrFullActive && isUpdateInProcess()) {
                trace("busy", kind, req.rect);
                queuePendingPartial(req.rect);
                return;
            }
            if (req.handwrite != HandwriteMode::Direct) {
                if (fb->depth == 8 && labels.empty() && (!drawing || backend_.hasTimer())) {
                    drainBeforeWrite(DisplayMode::Handwrite, r);
                    if (drawing) {
                        ink_.postpone(backend_.nowMs());
                        if (mergeLead) InkPreview::restore(*surf, fb->addr, fb->scanline, oldLead);
                        r = ink_.paint(*surf, fb->addr, fb->scanline, r);
                        if (mergeLead) r.include(oldLead);
                        if (backend_.activeStylus()) {
                            leadDamage_ = InkPreview::drawLead(*surf, fb->addr, fb->scanline, req.lead);
                            if (!leadDamage_.empty()) ink_.track(leadDamage_, backend_.nowMs());
                            r.include(leadDamage_);
                        }
                    } else {
                        ink_.track(r, backend_.nowMs());
                        r = InkPreview::restore(*surf, fb->addr, fb->scanline, r);
                    }
                    recordFrameTime(copyStart);
                    if (!r.empty())
                        submit(kind, alignRect(r, fb->width, fb->height));
                    return;
                }
                kind = RefreshKind::Partial;
            }
        }
        if (kind == RefreshKind::Fast && !contact) kind = RefreshKind::Partial;

        // Never elide explicit refreshes, OS restores, or the grayscale pass
        // following A2. A matching framebuffer does not imply a settled panel.
        if (fb->depth == 8 && labels.empty() && (policy == Presentation::Repaint ||
            (policy == Presentation::Normal && kind == RefreshKind::Fast))) {
            r = surf->changedBounds(fb->addr, fb->scanline, r);
        }
        // Recopy the fast-update footprint when forcing/repairing or when this partial update overlaps it.
        const RectI clippedFast = fastDamage_.clipped(fb->width, fb->height);
        if (kind == RefreshKind::Partial && !clippedFast.empty() &&
            (policy == Presentation::Force || policy == Presentation::Repair || rectsOverlap(r, clippedFast)))
            r.include(clippedFast);
        if (r.empty()) return;
        if (!isFullRect(r, fb->width, fb->height))
            r = alignRect(r, fb->width, fb->height);

        // Drain any incompatible/in-flight update before mutating shared RAM.
        drainBeforeWrite(modeFor(kind), r);

        // A repaint with no changed pixels must not cancel a pending ink repair.
        if (kind == RefreshKind::Full || (settled && isFullRect(r, fb->width, fb->height)))
            replayAt_ = 0;

        surf->blitToFramebuffer(fb->addr, fb->width, fb->height, fb->scanline, fb->depth, r);
        if (!labels.empty() && backend_.drawLabels) backend_.drawLabels(r);

        if (kind == RefreshKind::Handwrite && backend_.hasTimer()) ink_.track(r, backend_.nowMs());
        recordFrameTime(copyStart);
        submit(kind, r);

        const bool fullScreen = isFullRect(r, fb->width, fb->height);
        if (fullScreen && (kind == RefreshKind::Full || kind == RefreshKind::Partial) &&
            (poolScrubPending_ ||
             (policy != Presentation::Repair && policy != Presentation::Repaint && !contact))) {
            scrubPoolFull({0, 0, fb->width, fb->height}, modeFor(kind));
        }

        for (const RectI& extra : deferredDisjoint)
            present({RefreshKind::Partial, extra}, Presentation::Force);
    }

    void settle() {
        // Restore speculative pen lead in Handwrite mode so pen-lift never
        // triggers a Handwrite -> Partial cross-mode collision. Idle repair
        // settles the tracked area in grayscale once writing pauses.
        if (!leadDamage_.empty() && !backend_.activeStylus()) {
            const RectI lead = leadDamage_;
            leadDamage_ = {};
            present({RefreshKind::Handwrite, lead, HandwriteMode::Restore}, Presentation::Force);
        }
        if (backend_.contactDown()) return;
        if (!retry_.empty()) present({RefreshKind::Partial, retry_}, Presentation::Force);
        if (!fastDamage_.empty()) present({RefreshKind::Partial, fastDamage_}, Presentation::Force);
        if (!pendingPartials_.empty() && backend_.idle()) {
            const auto now = backend_.nowMs();
            if (backend_.hasTimer() && isUpdateInProcess() && (now - viewQueuedAt_ < kBusyDeferLimitMs))
                return;
            recordQueuedViewDelay(now);
            std::vector<RectI> queued = std::move(pendingPartials_);
            pendingPartials_.clear();
            for (const RectI& q : queued) {
                trace("release", RefreshKind::Partial, q);
                present({RefreshKind::Partial, q}, Presentation::Force);
            }
        }
        if (fastDamage_.empty() && backend_.iv->inA2() && backend_.iv->ExitUpdateA2) {
            std::fprintf(stderr, "InkCanvas: A2 mode left on with no contact; exiting it\n");
            drainBeforeWrite(DisplayMode::Full, {});
            backend_.iv->exitUpdateA2();
            lastMode_ = DisplayMode::Full;
        }
    }

    void serviceIdle(int64_t now) {
        if (backend_.contactDown() || !backend_.idle() || backend_.activeStylus()) {
            busySince_ = 0;
            lastActivityMs_ = now;
            ink_.postpone(now);
            if (replayAt_) replayAt_ = now + kQuietReplayMs;
            return;
        }
        if (!pendingPartials_.empty() || !retry_.empty() || !fastDamage_.empty()) return;

        if (replayAt_ && now >= replayAt_) {
            if (!readyForRepair(now)) return;
            const auto* page = backend_.surface();
            if (!page) return;
            backend_.reconcileDisplay();
            replayAt_ = 0;
            // Sync all 4 EBC DMA slots to the updated page after quiet pauses so
            // secondary slots do not remain stuck on an earlier blank canvas.
            schedulePoolScrub();
            present({RefreshKind::Partial, {0, 0, page->width, page->height}}, Presentation::Repair);
            return;
        }

        // Submit at most one grayscale repair region per idle tick.
        const auto regions = ink_.due(now);
        if (regions.empty() || !readyForRepair(now)) return;
        present({RefreshKind::Partial, regions.back().expanded(4)}, Presentation::Repair);
    }

    int tickDelay() const {
        return (!fastDamage_.empty() || !pendingPartials_.empty()) ? kActiveTickMs : kIdleTickMs;
    }

    void report() {
        if (backend_.telemetry) {
            backend_.telemetry->trace.report();
            backend_.telemetry->queuedViewDelay.report("queued-view");
            backend_.telemetry->eventAge.report("event-age");
            backend_.telemetry->inputTime.report("input+render");
            backend_.telemetry->frameTime.report("framebuffer");
            backend_.telemetry->retryTime.report("retry");
            backend_.telemetry->penDown.firstInk.report("pen-down");
        }
        static constexpr const char* kNames[] = {"none", "ink", "fast", "partial", "full"};
        for (size_t i = 1; i < std::size(stats_); ++i) {
            auto& s = stats_[i];
            if (!s.count) continue;
            std::fprintf(stderr, "InkCanvas: %s updates=%llu pixels=%llu avg_us=%llu max_us=%llu\n",
                         kNames[i], static_cast<unsigned long long>(s.count),
                         static_cast<unsigned long long>(s.pixels),
                         static_cast<unsigned long long>(s.elapsed / s.count),
                         static_cast<unsigned long long>(s.longest));
            s.calls.report(kNames[i]);
            s = {};
        }
        std::fflush(stderr);
    }

private:
    struct UpdateStats {
        uint64_t count = 0;
        uint64_t pixels = 0;
        uint64_t elapsed = 0;
        uint64_t longest = 0;
        Timings calls;
    };

    Backend backend_;
    InkPreview ink_;
    RectI leadDamage_;
    RectI fastDamage_;
    std::vector<RectI> pendingPartials_;
    RectI retry_;
    int64_t viewQueuedAt_ = 0;
    int64_t retryStarted_ = 0;
    int64_t busySince_ = 0;
    int64_t replayAt_ = 0;
    int64_t lastActivityMs_ = 0;
    int64_t stalledUntilMs_ = 0;
    int64_t lastPreviewEnd_ = 0;
    int64_t previewGap_ = 8;
    bool poolScrubPending_ = false;
    DisplayMode lastMode_ = DisplayMode::Idle;
    UpdateStats stats_[5]{};

    static bool isFullRect(RectI r, int w, int h) {
        return r.x0 <= 0 && r.y0 <= 0 && r.x1 >= w && r.y1 >= h;
    }

    static RectI alignRect(RectI r, int w, int h) {
        if (r.empty()) return {};
        constexpr int a = kEbcRectAlign;
        r = r.clipped(w, h);
        if (r.empty()) return {};
        r.x0 = (r.x0 / a) * a;
        r.y0 = (r.y0 / a) * a;
        r.x1 = std::min(w, ((r.x1 + a - 1) / a) * a);
        r.y1 = std::min(h, ((r.y1 + a - 1) / a) * a);
        return r;
    }

    static bool rectsOverlap(RectI a, RectI b) {
        return !a.empty() && !b.empty() && a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
    }

    static bool shouldCoalescePartial(RectI a, RectI b) {
        if (a.empty() || b.empty()) return true;
        if (!rectsOverlap(a.expanded(32), b)) return false;
        RectI merged = a;
        merged.include(b);
        const int64_t areaA = int64_t(a.width()) * a.height();
        const int64_t areaB = int64_t(b.width()) * b.height();
        const int64_t areaM = int64_t(merged.width()) * merged.height();
        const int64_t wasted = areaM - areaA - areaB;
        return wasted <= 16384 || areaM * 2 <= (areaA + areaB) * 3;
    }

    void queuePendingPartial(RectI r) {
        if (r.empty()) return;
        if (pendingPartials_.empty()) viewQueuedAt_ = backend_.nowMs();
        for (RectI& e : pendingPartials_) {
            if (shouldCoalescePartial(e, r)) {
                e.include(r);
                return;
            }
        }
        if (pendingPartials_.size() < 4) {
            pendingPartials_.push_back(r);
            return;
        }
        size_t bestIdx = 0;
        int64_t bestWasted = INT64_MAX;
        const int64_t areaR = int64_t(r.width()) * r.height();
        for (size_t i = 0; i < pendingPartials_.size(); ++i) {
            RectI merged = pendingPartials_[i];
            merged.include(r);
            const int64_t areaE = int64_t(pendingPartials_[i].width()) * pendingPartials_[i].height();
            const int64_t wasted = int64_t(merged.width()) * merged.height() - areaE - areaR;
            if (wasted < bestWasted) {
                bestWasted = wasted;
                bestIdx = i;
            }
        }
        pendingPartials_[bestIdx].include(r);
    }

    static DisplayMode modeFor(RefreshKind kind) {
        switch (kind) {
        case RefreshKind::Handwrite: return DisplayMode::Handwrite;
        case RefreshKind::Fast:      return DisplayMode::FastA2;
        case RefreshKind::Partial:   return DisplayMode::Partial;
        case RefreshKind::Full:      return DisplayMode::Full;
        default:                     return DisplayMode::Idle;
        }
    }

    bool isUpdateInProcess() const {
        return backend_.iv->IsUpdateInProcess && backend_.iv->IsUpdateInProcess();
    }

    int pendingHwEvents() const {
        return backend_.iv->PendingHwEventsCount ? backend_.iv->PendingHwEventsCount() : 0;
    }

    void trace(const char* event, RefreshKind kind, RectI rect) {
        if (backend_.telemetry)
            backend_.telemetry->trace.record(backend_.nowUs(), event, kind, rect, backend_.contactDown());
    }

    void recordQueuedViewDelay(int64_t nowMs) {
        if (backend_.telemetry)
            backend_.telemetry->queuedViewDelay.add(
                static_cast<uint64_t>(std::max<int64_t>(0, (nowMs - viewQueuedAt_) * 1000)));
    }

    void recordFrameTime(int64_t copyStartUs) {
        if (backend_.telemetry)
            backend_.telemetry->frameTime.add(
                static_cast<uint64_t>(std::max<int64_t>(0, backend_.nowUs() - copyStartUs)));
    }

    bool readyForRepair(int64_t now) {
        if (pendingHwEvents() > 0) return false;
        if (isUpdateInProcess()) {
            if (!busySince_) busySince_ = now;
            if (now - busySince_ < kBusyDeferLimitMs) return false;
        }
        busySince_ = 0;
        return true;
    }

    void waitAndReset(RefreshKind kind, RectI r) {
        trace("drain", kind, r);
        backend_.iv->waitForUpdateComplete();
        lastMode_ = DisplayMode::Idle;
    }

    // Never block pen, touch, or Partial updates on WaitForUpdateComplete.
    // Only drain an active update before a Full refresh (including ExitUpdateA2).
    void drainBeforeWrite(DisplayMode nextMode, RectI rect) {
        if (nextMode != DisplayMode::Full || lastMode_ == DisplayMode::Idle) return;
        if (!isUpdateInProcess()) return;
        waitAndReset(static_cast<RefreshKind>(nextMode), rect);
    }

    void blitAndSubmitFullPartial(const Surface8& surf, IvCanvas& fb) {
        const RectI full{0, 0, fb.width, fb.height};
        const int64_t startUs = backend_.nowUs();
        surf.blitToFramebuffer(fb.addr, fb.width, fb.height, fb.scanline, fb.depth, full);
        if (!backend_.nativeLabels().empty() && backend_.drawLabels)
            backend_.drawLabels(full);
        recordFrameTime(startUs);
        submit(RefreshKind::Partial, full);
        scrubPoolFull(full);
    }

    // Submit the remaining full-screen PartialUpdate passes immediately while
    // pass 1 is still in flight so both FIFO and LIFO /dev/ebc pools cycle
    // through all four DMA buffers with identical pixels.
    void scrubPoolFull(const RectI& full, DisplayMode originalMode = DisplayMode::Partial) {
        poolScrubPending_ = false;
        for (int i = 1; i < kEbcPoolScrubPasses; ++i)
            submit(RefreshKind::Partial, full);
        lastMode_ = originalMode;
    }

    void submit(RefreshKind kind, RectI r) {
        const int64_t start = backend_.nowUs();
        trace("submit", kind, r);
        switch (kind) {
        case RefreshKind::Handwrite:
            backend_.iv->updateHandwrite(r.x0, r.y0, r.width(), r.height());
            lastActivityMs_ = backend_.nowMs();
            break;
        case RefreshKind::Fast:
            backend_.iv->updateFast(r.x0, r.y0, r.width(), r.height());
            fastDamage_.include(r);
            lastActivityMs_ = backend_.nowMs();
            break;
        case RefreshKind::Partial:
            backend_.iv->updatePartial(r.x0, r.y0, r.width(), r.height());
            if (!fastDamage_.empty() && r.x0 <= fastDamage_.x0 && r.y0 <= fastDamage_.y0 &&
                r.x1 >= fastDamage_.x1 && r.y1 >= fastDamage_.y1)
                fastDamage_ = {};
            ink_.coveredBy(r);
            break;
        case RefreshKind::Full:
            backend_.iv->updateFull();
            fastDamage_ = {};
            ink_ = {};
            break;
        default:
            return;
        }

        if (backend_.contactDown()) lastActivityMs_ = backend_.nowMs();
        lastMode_ = modeFor(kind);

        const uint64_t elapsed = static_cast<uint64_t>(std::max<int64_t>(0, backend_.nowUs() - start));
        if (static_cast<int64_t>(elapsed) >= kStallDetectUs)
            stalledUntilMs_ = backend_.nowMs() + kStallHoldoffMs;
        auto& sample = stats_[static_cast<unsigned>(kind)];
        sample.calls.add(elapsed);
        ++sample.count;
        sample.pixels += uint64_t(r.width()) * uint64_t(r.height());
        sample.elapsed += elapsed;
        sample.longest = std::max(sample.longest, elapsed);

        const int64_t waitedMs = static_cast<int64_t>(elapsed / 1000);
        if (kind == RefreshKind::Fast) {
            lastPreviewEnd_ = backend_.nowMs();
            const int64_t minimum = backend_.iv->IsUpdateInProcess ? 8 : 32;
            previewGap_ = waitedMs >= 40 ? std::min<int64_t>(64, previewGap_ + 16)
                                         : std::max(minimum, previewGap_ - 4);
        }
    }
};

} // namespace inkcanvas
