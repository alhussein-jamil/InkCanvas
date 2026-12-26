#pragma once

#include "gfx/geometry.hpp"
#include "platform/inkview_bridge.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

namespace pb1030emu {

using inkcanvas::IvCanvas;
using inkcanvas::RectI;

// Simulates the PocketBook PB1030 (Rockchip RK3566, epdc_rockchip) /dev/ebc
// 4-buffer shared DMA ring, per-waveform latencies, overlapping cross-mode
// stalls, and stale-screen patch leaks when foreign pixels remain in the ring.
class EbcSim {
public:
    static constexpr int kWidth = 1404;
    static constexpr int kHeight = 1872;
    static constexpr int kStride = 1408; // 4-byte padded scanline matching PB1030
    static constexpr int kDmaAlign = 16; // RK3566 EBC 64-bit AXI span alignment (16 px at 4bpp)
    static constexpr size_t kPoolSize = 4;

    static constexpr int64_t kDuDurationMs = 90;
    static constexpr int64_t kA2DurationMs = 110;
    static constexpr int64_t kGc16DurationMs = 420;
    static constexpr int64_t kFullDurationMs = 750;

    enum class Waveform : uint8_t { Idle = 0, Handwrite = 1, FastA2 = 2, Partial = 3, Full = 4 };

    struct ActiveOp {
        Waveform mode = Waveform::Idle;
        RectI rect;
        int64_t endMs = 0;
        size_t slot = 0;
        bool isScrub = false;
    };

    struct OverlayRect {
        Waveform mode = Waveform::Idle;
        RectI rect;
        int64_t createdMs = 0;
        bool stalled = false;
    };

    bool realisticTiming = true;
    bool logStalls = false;
    bool forceBusy = false;

    std::vector<uint8_t> fbMem;
    IvCanvas fb{};

    std::array<std::vector<uint8_t>, kPoolSize> dmaPool;
    std::array<std::vector<uint8_t>, kPoolSize> foreignMask;
    std::array<bool, kPoolSize> slotHasForeign{};
    std::vector<size_t> freeSlots; // LIFO free list (back() is popped next)
    size_t lastSlot = 0;

    // Visible e-ink glass image (kWidth * kHeight, 8-bit grayscale).
    std::vector<uint8_t> glass;
    bool glassDirty = true;
    std::array<bool, kPoolSize> poolDirty{};

    std::vector<ActiveOp> activeOps;
    std::vector<OverlayRect> overlays;
    bool inA2 = false;
    RectI a2Damage{};
    Waveform lastWaveform = Waveform::Idle;
    int64_t lastStallFlashUntilMs = 0;

    // Telemetry counters.
    uint64_t handwriteCalls = 0;
    uint64_t fastCalls = 0;
    uint64_t partialCalls = 0;
    uint64_t fullCalls = 0;
    uint64_t waitCalls = 0;
    uint64_t exitA2Calls = 0;
    uint64_t stallCount = 0;
    int64_t maxHandwriteStallMs = 0;
    int64_t maxPartialStallMs = 0;
    uint64_t staleLeakEvents = 0;
    uint64_t staleLeakPixels = 0;

    EbcSim() {
        fbMem.assign(size_t(kStride) * kHeight, 255);
        fb.width = kWidth;
        fb.height = kHeight;
        fb.scanline = kStride;
        fb.depth = 8;
        fb.clipx1 = 0;
        fb.clipy1 = 0;
        fb.clipx2 = kWidth;
        fb.clipy2 = kHeight;
        fb.addr = fbMem.data();

        glass.assign(size_t(kWidth) * kHeight, 255);
        for (size_t i = 0; i < kPoolSize; ++i) {
            dmaPool[i].assign(size_t(kStride) * kHeight, 255);
            foreignMask[i].assign(size_t(kWidth) * kHeight, 0);
        }
        poisonPoolWithForeignScreen();
    }

    static int64_t durationMs(Waveform mode) {
        switch (mode) {
        case Waveform::Handwrite: return kDuDurationMs;
        case Waveform::FastA2:    return kA2DurationMs;
        case Waveform::Partial:   return kGc16DurationMs;
        case Waveform::Full:      return kFullDurationMs;
        default:                  return 0;
        }
    }

    static const char* waveformName(Waveform mode) {
        switch (mode) {
        case Waveform::Handwrite: return "DU";
        case Waveform::FastA2:    return "A2";
        case Waveform::Partial:   return "GC16";
        case Waveform::Full:      return "FULL";
        default:                  return "IDLE";
        }
    }

    static bool rectsOverlap(RectI a, RectI b) {
        return !a.empty() && !b.empty() && a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
    }

    static void clobberVfpCalleeSaved() {
#if defined(__arm__) && (defined(__ARM_NEON) || defined(__VFP_FP__))
        // Simulate PocketBook libhwconfig.so epdc_neon_* clobbering d8-d15 (KOReader #16491).
        asm volatile(
            "vmov.i32 d8, #0xff\n\t"
            "vmov.i32 d9, #0xff\n\t"
            "vmov.i32 d10, #0xff\n\t"
            "vmov.i32 d11, #0xff\n\t"
            "vmov.i32 d12, #0xff\n\t"
            "vmov.i32 d13, #0xff\n\t"
            "vmov.i32 d14, #0xff\n\t"
            "vmov.i32 d15, #0xff\n\t"
            ::: "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
#endif
    }

    // Paint a recognizable synthetic PocketBook Home / book thumbnail screen
    // into all 4 DMA pool slots so any stale-buffer leak is immediately visible.
    void poisonPoolWithForeignScreen() {
        std::vector<uint8_t> home(size_t(kStride) * kHeight, 238);
        auto fill = [&](int x0, int y0, int x1, int y1, uint8_t shade) {
            x0 = std::clamp(x0, 0, kWidth);
            x1 = std::clamp(x1, 0, kWidth);
            y0 = std::clamp(y0, 0, kHeight);
            y1 = std::clamp(y1, 0, kHeight);
            for (int y = y0; y < y1; ++y)
                std::memset(home.data() + size_t(y) * kStride + x0, shade, size_t(std::max(0, x1 - x0)));
        };

        // Top status bar and header.
        fill(0, 0, kWidth, 88, 52);
        fill(44, 24, 280, 64, 210);
        fill(kWidth - 220, 26, kWidth - 44, 62, 180);

        // Two-column mock book page / thumbnail cards.
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                int cx = 76 + col * 646;
                int cy = 148 + row * 790;
                fill(cx, cy, cx + 590, cy + 720, 255);
                fill(cx, cy, cx + 590, cy + 12, 40);
                fill(cx, cy + 708, cx + 590, cy + 720, 40);
                fill(cx, cy, cx + 12, cy + 720, 40);
                fill(cx + 578, cy, cx + 590, cy + 720, 40);
                // Cover art block and simulated text lines.
                fill(cx + 34, cy + 36, cx + 556, cy + 230, (row + col) % 2 == 0 ? 78 : 112);
                fill(cx + 76, cy + 84, cx + 440, cy + 126, 232);
                fill(cx + 76, cy + 148, cx + 340, cy + 178, 195);
                for (int line = 0; line < 14; ++line) {
                    int ly = cy + 266 + line * 28;
                    int lw = (line % 5 == 4) ? 310 : 500;
                    fill(cx + 42, ly, cx + 42 + lw, ly + 12, 92);
                }
            }
        }

        // Bottom dock strip.
        fill(0, kHeight - 110, kWidth, kHeight, 68);
        for (int i = 0; i < 4; ++i)
            fill(110 + i * 310, kHeight - 82, 260 + i * 310, kHeight - 28, 200);

        for (size_t i = 0; i < kPoolSize; ++i) {
            dmaPool[i] = home;
            foreignMask[i].assign(size_t(kWidth) * kHeight, 1);
            slotHasForeign[i] = true;
            poolDirty[i] = true;
        }
        resetFreeSlots();
    }

    void resetFreeSlots() {
        freeSlots = {3, 2, 1, 0};
    }

    void clearActiveOps() {
        activeOps.clear();
        resetFreeSlots();
    }

    size_t foreignBufferCount() const {
        size_t n = 0;
        for (bool dirty : slotHasForeign)
            if (dirty) ++n;
        return n;
    }

    bool allSlotsMatchFb() const {
        for (size_t idx = 0; idx < kPoolSize; ++idx) {
            for (int y = 0; y < kHeight; ++y) {
                if (std::memcmp(dmaPool[idx].data() + size_t(y) * kStride,
                                fbMem.data() + size_t(y) * kStride,
                                size_t(kWidth)) != 0) {
                    return false;
                }
            }
        }
        return true;
    }

    void resetStats() {
        handwriteCalls = fastCalls = partialCalls = fullCalls = 0;
        waitCalls = exitA2Calls = stallCount = 0;
        maxHandwriteStallMs = maxPartialStallMs = 0;
        staleLeakEvents = staleLeakPixels = 0;
    }

    void pruneOps(int64_t nowMs) {
        size_t out = 0;
        for (size_t i = 0; i < activeOps.size(); ++i) {
            if (activeOps[i].endMs <= nowMs) {
                if (std::find(freeSlots.begin(), freeSlots.end(), activeOps[i].slot) == freeSlots.end())
                    freeSlots.push_back(activeOps[i].slot);
            } else {
                activeOps[out++] = activeOps[i];
            }
        }
        activeOps.resize(out);
    }

    void pruneOverlays(int64_t nowMs, int64_t keepMs = 1200) {
        overlays.erase(std::remove_if(overlays.begin(), overlays.end(),
                                      [nowMs, keepMs](const OverlayRect& o) {
                                          return nowMs - o.createdMs > keepMs;
                                      }),
                       overlays.end());
    }

    bool isUpdateInProcess(int64_t nowMs) {
        pruneOps(nowMs);
        if (forceBusy) return true;
        if (realisticTiming) return !activeOps.empty();
        for (const auto& op : activeOps)
            if (!op.isScrub) return true;
        return false;
    }

    void waitForUpdateComplete(int64_t& nowMs, const std::function<void(int64_t)>& sleepMsFn) {
        ++waitCalls;
        pruneOps(nowMs);
        if (realisticTiming && !activeOps.empty()) {
            int64_t waitMs = 0;
            for (const auto& op : activeOps)
                waitMs = std::max(waitMs, op.endMs - nowMs);
            if (waitMs > 0) {
                if (sleepMsFn) sleepMsFn(waitMs);
                nowMs += waitMs;
            }
        }
        clearActiveOps();
        forceBusy = false;
        clobberVfpCalleeSaved();
    }

    void exitUpdateA2(int64_t& nowMs, const std::function<void(int64_t)>& sleepMsFn) {
        ++exitA2Calls;
        if (inA2) submit(Waveform::Full, {0, 0, kWidth, kHeight}, nowMs, sleepMsFn);
        clobberVfpCalleeSaved();
    }

    void submit(Waveform mode, RectI rect, int64_t& nowMs,
                const std::function<void(int64_t)>& sleepMsFn) {
        rect = rect.clipped(kWidth, kHeight);
        if (rect.empty()) return;

        pruneOps(nowMs);

        const bool isFull = (rect.x0 == 0 && rect.y0 == 0 && rect.x1 == kWidth && rect.y1 == kHeight);

        // Zero-diff full-screen PartialUpdate matching an in-flight full-screen
        // op models concurrent EBC pool scrubbing: it populates the next LIFO
        // slot immediately without triggering a GC16-on-GC16 collision stall.
        bool isZeroDiffPoolScrub = false;
        if (mode == Waveform::Partial && isFull && !activeOps.empty()) {
            bool allMatchingFull = true;
            for (const auto& op : activeOps) {
                const bool opFull = (op.rect.x0 == 0 && op.rect.y0 == 0 &&
                                     op.rect.x1 == kWidth && op.rect.y1 == kHeight);
                if (!opFull || (op.mode != Waveform::Full && op.mode != Waveform::Partial)) {
                    allMatchingFull = false;
                    break;
                }
                for (int y = 0; y < kHeight; ++y) {
                    if (std::memcmp(dmaPool[op.slot].data() + size_t(y) * kStride,
                                    fbMem.data() + size_t(y) * kStride,
                                    size_t(kWidth)) != 0) {
                        allMatchingFull = false;
                        break;
                    }
                }
                if (!allMatchingFull) break;
            }
            isZeroDiffPoolScrub = allMatchingFull;
        }

        // Collision check matching PB1030 RK3566 /dev/ebc driver stalls seen in launch.log.
        int64_t collideWaitMs = 0;
        ActiveOp culprit{};
        bool crossModeOverlap = false;
        if (!isZeroDiffPoolScrub) {
            for (const auto& op : activeOps) {
                if (!realisticTiming && op.isScrub) continue;
                if (op.mode != mode && rectsOverlap(op.rect, rect))
                    crossModeOverlap = true;

                bool collides = false;
                if (mode == Waveform::Full) {
                    collides = true;
                } else if (mode == Waveform::Handwrite) {
                    collides = (op.mode == Waveform::Partial || op.mode == Waveform::Full) &&
                               rectsOverlap(op.rect, rect);
                } else if (mode == Waveform::Partial) {
                    collides = (op.mode == Waveform::Partial || op.mode == Waveform::Full ||
                                op.mode == Waveform::FastA2) &&
                               rectsOverlap(op.rect, rect);
                }
                if (collides) {
                    const int64_t rem = op.endMs - nowMs;
                    if (rem > collideWaitMs) {
                        collideWaitMs = rem;
                        culprit = op;
                    }
                }
            }
        }

        bool stalled = false;
        if (collideWaitMs > 0) {
            stalled = true;
            ++stallCount;
            lastStallFlashUntilMs = nowMs + 600;
            if (logStalls) {
                std::fprintf(stderr,
                             "[emu-ebc] STALL %s rect=%d,%d..%d,%d blocked %lldms by %s rect=%d,%d..%d,%d\n",
                             waveformName(mode), rect.x0, rect.y0, rect.x1, rect.y1,
                             static_cast<long long>(collideWaitMs),
                             waveformName(culprit.mode), culprit.rect.x0, culprit.rect.y0,
                             culprit.rect.x1, culprit.rect.y1);
                std::fflush(stderr);
            }
            if (mode == Waveform::Handwrite)
                maxHandwriteStallMs = std::max(maxHandwriteStallMs, collideWaitMs);
            else if (mode == Waveform::Partial)
                maxPartialStallMs = std::max(maxPartialStallMs, collideWaitMs);

            if (realisticTiming) {
                if (sleepMsFn) sleepMsFn(collideWaitMs);
                nowMs += collideWaitMs;
                pruneOps(nowMs);
            }
        }

        // Acquire the most-recently-freed slot from the 4-slot LIFO DMA ring.
        // Waiting for idle between calls reuses slot 0; concurrent submissions
        // force allocation across all four slots.
        if (freeSlots.empty()) {
            if (realisticTiming && !activeOps.empty()) {
                int64_t earliest = activeOps.front().endMs;
                for (const auto& op : activeOps)
                    earliest = std::min(earliest, op.endMs);
                const int64_t waitMs = earliest - nowMs;
                if (waitMs > 0) {
                    if (sleepMsFn) sleepMsFn(waitMs);
                    nowMs += waitMs;
                }
                pruneOps(nowMs);
            }
            if (freeSlots.empty()) resetFreeSlots();
        }
        const size_t idx = freeSlots.back();
        freeSlots.pop_back();
        lastSlot = idx;
        auto& dst = dmaPool[idx];
        auto& mask = foreignMask[idx];

        for (int y = rect.y0; y < rect.y1; ++y) {
            std::memcpy(dst.data() + size_t(y) * kStride + rect.x0,
                        fbMem.data() + size_t(y) * kStride + rect.x0,
                        size_t(rect.width()));
            std::memset(mask.data() + size_t(y) * kWidth + rect.x0, 0, size_t(rect.width()));
        }
        poolDirty[idx] = true;

        if (isFull) {
            slotHasForeign[idx] = false;
        } else if (slotHasForeign[idx]) {
            bool anyForeign = false;
            const size_t total = size_t(kWidth) * kHeight;
            for (size_t i = 0; i < total; ++i) {
                if (mask[i]) {
                    anyForeign = true;
                    break;
                }
            }
            slotHasForeign[idx] = anyForeign;
        }

        // Simulate Rockchip EBC stale DMA patch leaks on non-full updates:
        //   1. Unaligned horizontal/vertical sub-rect margins outside `rect`
        //      read stale pixels (e.g. old blank white) from the DMA slot.
        //   2. Cross-mode overlaps or A2 sub-rect exits read diverged foreign
        //      or same-app stale pixels from the neighbor band around `rect`.
        const bool exitingA2Subrect = (inA2 && mode != Waveform::FastA2 && !isFull);
        if (!isFull) {
            uint64_t leaked = 0;
            const RectI alignedRect{
                (rect.x0 / kDmaAlign) * kDmaAlign,
                (rect.y0 / kDmaAlign) * kDmaAlign,
                std::min(kWidth, ((rect.x1 + kDmaAlign - 1) / kDmaAlign) * kDmaAlign),
                std::min(kHeight, ((rect.y1 + kDmaAlign - 1) / kDmaAlign) * kDmaAlign),
            };
            for (int y = alignedRect.y0; y < alignedRect.y1; ++y) {
                const size_t gRow = size_t(y) * kWidth;
                const size_t dRow = size_t(y) * kStride;
                const bool inY = (y >= rect.y0 && y < rect.y1);
                for (int x = alignedRect.x0; x < alignedRect.x1; ++x) {
                    if (inY && x >= rect.x0 && x < rect.x1) continue;
                    const uint8_t stale = dst[dRow + x];
                    if (mask[gRow + x] || stale != fbMem[dRow + x]) {
                        glass[gRow + x] = stale;
                        ++leaked;
                    }
                }
            }
            if (crossModeOverlap || exitingA2Subrect) {
                const int px0 = std::max(0, rect.x0 - 160);
                const int py0 = std::max(0, rect.y0 - 120);
                const int px1 = std::min(kWidth, rect.x1 + 160);
                const int py1 = std::min(kHeight, rect.y1 + 120);
                for (int y = py0; y < py1; ++y) {
                    const size_t gRow = size_t(y) * kWidth;
                    const size_t dRow = size_t(y) * kStride;
                    const bool inY = (y >= rect.y0 && y < rect.y1);
                    for (int x = px0; x < px1; ++x) {
                        if (inY && x >= rect.x0 && x < rect.x1) continue;
                        const uint8_t stale = dst[dRow + x];
                        if (mask[gRow + x] || stale != fbMem[dRow + x]) {
                            glass[gRow + x] = stale;
                            ++leaked;
                        }
                    }
                }
            }
            if (leaked > 0) {
                ++staleLeakEvents;
                staleLeakPixels += leaked;
            }
        }

        // Update the visible e-ink glass according to the submitted waveform.
        for (int y = rect.y0; y < rect.y1; ++y) {
            const uint8_t* src = dst.data() + size_t(y) * kStride;
            uint8_t* out = glass.data() + size_t(y) * kWidth;
            for (int x = rect.x0; x < rect.x1; ++x) {
                const uint8_t px = src[x];
                switch (mode) {
                case Waveform::Handwrite:
                    out[x] = (px < 128) ? 0 : 255;
                    break;
                case Waveform::FastA2:
                    out[x] = (px < 140) ? 20 : 248;
                    break;
                case Waveform::Partial:
                case Waveform::Full:
                    out[x] = uint8_t(px & 0xF0);
                    break;
                default:
                    out[x] = px;
                    break;
                }
            }
        }
        glassDirty = true;

        switch (mode) {
        case Waveform::Handwrite: ++handwriteCalls; break;
        case Waveform::FastA2:    ++fastCalls; break;
        case Waveform::Partial:   ++partialCalls; break;
        case Waveform::Full:      ++fullCalls; break;
        default: break;
        }

        const bool holdForLifo = isZeroDiffPoolScrub || (!realisticTiming && isFull);
        const int64_t opDuration = isZeroDiffPoolScrub
            ? 150
            : (realisticTiming ? durationMs(mode) : (holdForLifo ? 150 : 0));
        activeOps.push_back({mode, rect, nowMs + opDuration, idx, holdForLifo});
        inA2 = (mode == Waveform::FastA2);
        if (mode == Waveform::FastA2) {
            a2Damage.include(rect);
        } else if (mode == Waveform::Partial || mode == Waveform::Full) {
            a2Damage = {};
        }
        lastWaveform = mode;

        if (overlays.size() > 64) overlays.erase(overlays.begin());
        overlays.push_back({mode, rect, nowMs, stalled});
        clobberVfpCalleeSaved();
    }

    int countDarkInGlass(int x0, int y0, int x1, int y1, uint8_t thresh = 120) const {
        x0 = std::clamp(x0, 0, kWidth);
        x1 = std::clamp(x1, 0, kWidth);
        y0 = std::clamp(y0, 0, kHeight);
        y1 = std::clamp(y1, 0, kHeight);
        int count = 0;
        for (int y = y0; y < y1; ++y) {
            const uint8_t* row = glass.data() + size_t(y) * kWidth;
            for (int x = x0; x < x1; ++x)
                if (row[x] < thresh) ++count;
        }
        return count;
    }
};

} // namespace pb1030emu
