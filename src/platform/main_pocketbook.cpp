#include "edge_navigation.hpp"
#include "../app/shell.hpp"
#include "../notes/notes_workspace.hpp"
#include "inkview_bridge.hpp"
#include "ink_preview.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#ifndef INKCANVAS_VERSION
#define INKCANVAS_VERSION "dev"
#endif

namespace {

using namespace inkcanvas;

InkViewAPI g_iv;
AppShell g_shell;
bool g_initialized = false;
bool g_seen_mtsync = false;
IvCanvas* framebuffer = nullptr;
bool visible = false;
bool restoreAfterOverlay = false;
bool contactDown = false; // Any finger or pen on the screen in the last input frame.
EdgeNavigation g_edges;

char promptBuffer[512]{};
TextPromptRequest pendingPrompt;
bool promptQueued = false;
void* noteFont = nullptr;

void flushToScreen();

void onKeyboardDone(char* text) {
    restoreAfterOverlay = true;
    g_shell.onTextInput(pendingPrompt.prompt_id, text ? std::string(text) : std::string{}, text != nullptr);
    flushToScreen();
}

IvCanvas* acquireFramebuffer() {
    // The task framebuffer is a shared memory attachment. Hold one while visible.
    if (!framebuffer && g_iv.GetTaskFramebuffer && g_iv.GetCurrentTask)
        framebuffer = g_iv.GetTaskFramebuffer(g_iv.GetCurrentTask());
    return framebuffer;
}

void releaseFramebuffer() {
    if (framebuffer && g_iv.ReleaseTaskFramebuffer)
        g_iv.ReleaseTaskFramebuffer(framebuffer);
    framebuffer = nullptr;
}

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int64_t nowUs() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

// Power-of-two upper bounds keep event collection allocation-free.
struct Timings {
    std::array<uint32_t, 32> counts{};
    uint64_t samples = 0;
    void add(uint64_t us) {
        ++counts[std::min<size_t>(31, std::bit_width(us ? us - 1 : 0))];
        ++samples;
    }
    unsigned percentile(unsigned pct) const {
        uint64_t seen = 0;
        for (size_t i = 0; i < counts.size(); ++i)
            if ((seen += counts[i]) * 100 >= samples * pct) return 1u << i;
        return 0;
    }
    void report(const char* name) {
        if (!samples) return;
        std::fprintf(stderr, "InkCanvas: %s n=%llu upper_us p50=%u p95=%u p99=%u\n",
                     name, (unsigned long long)samples, percentile(50), percentile(95), percentile(99));
        *this = {};
    }
};
Timings eventAge, inputTime, frameTime, retryTime, firstInk;

// Log pen-down timings on hide or exit so a stroke never has to wait on disk I/O.
struct PenDownStats {
    unsigned count = 0;
    int64_t sumUs = 0, maxUs = 0;
    unsigned hardwareCount = 0;
    int64_t hardwareSumUs = 0, hardwareMaxUs = 0;
    void add(int64_t us, int64_t hardwareUs = 0) {
        ++count;
        firstInk.add(us);
        sumUs += us;
        maxUs = std::max(maxUs, us);
        if (hardwareUs > 0) {
            ++hardwareCount;
            hardwareSumUs += hardwareUs;
            hardwareMaxUs = std::max(hardwareMaxUs, hardwareUs);
        }
    }
    void report() {
        if (!count) return;
        std::fprintf(stderr, "InkCanvas: pen-down to screen update n=%u avg=%lld us max=%lld us\n", count,
                     static_cast<long long>(sumUs / count), static_cast<long long>(maxUs));
        if (hardwareCount) {
            std::fprintf(stderr, "InkCanvas: hardware timestamps on pen-down n=%u reported_us_sum=%lld reported_us_max=%lld\n",
                         hardwareCount, static_cast<long long>(hardwareSumUs),
                         static_cast<long long>(hardwareMaxUs));
        } else {
            std::fprintf(stderr, "InkCanvas: hardware timestamps on pen-down unavailable (InkView timestamp=0)\n");
        }
        std::fflush(stderr);
        *this = {};
    }
} g_penDown;

// Preview damage is local. A single delayed page replay also covers panel
// transitions lost outside the reported damage, which memory comparisons miss.
enum class Presentation { Normal, Repaint, Force, Repair };
class ScreenUpdates {
    InkPreview ink;
    RectI leadDamage;
    RectI fastDamage;
    RectI pendingView;
    Timings queuedViewDelay;
    struct Trace {
        int64_t time;
        RectI rect;
        const char* event;
        int kind;
        bool contact;
    };
    std::array<Trace, 128> recent{};
    size_t traceCount = 0;
    bool tracing = std::getenv("INKCANVAS_DISPLAY_TRACE") != nullptr;

    void trace(const char* event, RefreshKind kind, RectI rect) {
        if (tracing)
            recent[traceCount++ % recent.size()] = {nowUs(), rect, event, int(kind), contactDown};
    }

    int64_t viewQueuedAt = 0;
    RectI retry;
    int64_t retryStarted = 0;
    int64_t busySince = 0;
    int64_t replayAt = 0;
    static constexpr int64_t quietMs = 1000;

    bool readyForRepair(int64_t now) {
        if (g_iv.PendingHwEventsCount && g_iv.PendingHwEventsCount() > 0) return false;
        if (g_iv.IsUpdateInProcess && g_iv.IsUpdateInProcess()) {
            if (!busySince) busySince = now;
            if (now - busySince < 250) return false;
        }
        busySince = 0;
        return true;
    }

    int64_t lastPreviewEnd = 0;
    int64_t previewGap = 8;
    int64_t partialCostUs = 0;
    struct UpdateStats {
        uint64_t count = 0, pixels = 0, elapsed = 0, longest = 0;
        Timings calls;
    };
    UpdateStats stats[5]{};

    void submit(RefreshKind kind, RectI r) {
        const int64_t start = nowUs();
        trace("submit", kind, r);
        switch (kind) {
        case RefreshKind::Handwrite:
            g_iv.updateHandwrite(r.x0, r.y0, r.width(), r.height());
            break;
        case RefreshKind::Fast:
            g_iv.updateFast(r.x0, r.y0, r.width(), r.height());
            fastDamage.include(r);
            break;
        case RefreshKind::Partial:
            g_iv.updatePartial(r.x0, r.y0, r.width(), r.height());
            if (!fastDamage.empty() && r.x0 <= fastDamage.x0 && r.y0 <= fastDamage.y0 &&
                r.x1 >= fastDamage.x1 && r.y1 >= fastDamage.y1)
                fastDamage = {};
            ink.coveredBy(r);
            break;
        case RefreshKind::Full:
            g_iv.updateFull();
            fastDamage = {};
            ink = {};
            break;
        default:
            return;
        }

        const uint64_t elapsed = nowUs() - start;
        auto& sample = stats[static_cast<unsigned>(kind)];
        sample.calls.add(elapsed);
        ++sample.count;
        sample.pixels += uint64_t(r.width()) * r.height();
        sample.elapsed += elapsed;
        sample.longest = std::max(sample.longest, elapsed);
        if (kind == RefreshKind::Partial)
            partialCostUs = (3 * partialCostUs + int64_t(elapsed)) / 4;
        const int64_t waitedMs = elapsed / 1000;
        if (kind == RefreshKind::Fast) {
            lastPreviewEnd = nowMs();
            // Some readers block even without UPD_WAIT_BEFORE. Back off
            // after a stall, then recover gradually on quick submissions.
            const int64_t minimum = g_iv.IsUpdateInProcess ? 8 : 32;
            previewGap = waitedMs >= 40 ? std::min<int64_t>(64, previewGap + 16)
                                        : std::max(minimum, previewGap - 4);
        }
    }

public:
    void report() {
        for (size_t i = traceCount - std::min(traceCount, recent.size()); i < traceCount; ++i) {
            const auto& t = recent[i % recent.size()];
            std::fprintf(stderr, "InkCanvas display %lld %s kind=%d contact=%d rect=%d,%d,%d,%d\n",
                         static_cast<long long>(t.time), t.event, t.kind, int(t.contact),
                         t.rect.x0, t.rect.y0, t.rect.x1, t.rect.y1);
        }
        traceCount = 0;
        queuedViewDelay.report("queued-view");
        eventAge.report("event-age");
        inputTime.report("input+render");
        frameTime.report("framebuffer");
        retryTime.report("retry");
        firstInk.report("pen-down");
        const char* names[] = {"none", "ink", "fast", "partial", "full"};
        for (size_t i = 1; i < std::size(stats); ++i) {
            auto& s = stats[i];
            if (!s.count) continue;
            std::fprintf(stderr, "InkCanvas: %s updates=%llu pixels=%llu avg_us=%llu max_us=%llu\n",
                         names[i], (unsigned long long)s.count, (unsigned long long)s.pixels,
                         (unsigned long long)(s.elapsed / s.count), (unsigned long long)s.longest);
            s.calls.report(names[i]);
            s = {};
        }
    }

    // Leave the latest camera position pending while the panel or the input
    // queue is busy. Bound the wait on firmware with stale status reports.
    bool navigationReady() const {
        if (fastDamage.empty()) return true;
        const int64_t elapsed = nowMs() - lastPreviewEnd;
        if (elapsed < previewGap) return false;
        if (elapsed < 120 && g_iv.IsUpdateInProcess && g_iv.IsUpdateInProcess()) return false;
        return elapsed >= 64 || !g_iv.PendingHwEventsCount || g_iv.PendingHwEventsCount() <= 1;
    }

    void present(const RefreshRequest& req, Presentation policy = Presentation::Normal);

    void settle() {
        if (!leadDamage.empty() && !g_shell.activeStylus())
            present({RefreshKind::Partial, leadDamage}, Presentation::Force);
        if (contactDown) return;
        if (!retry.empty()) present({RefreshKind::Partial, retry}, Presentation::Force);
        if (!fastDamage.empty()) present({RefreshKind::Partial, fastDamage}, Presentation::Force);
        if (!pendingView.empty() && g_shell.idle())
            present({RefreshKind::Partial, pendingView});
        if (fastDamage.empty() && g_iv.inA2() && g_iv.ExitUpdateA2) {
            std::fprintf(stderr, "InkCanvas: A2 mode left on with no contact; exiting it\n");
            g_iv.ExitUpdateA2();
        }
    }

    void serviceIdle(int64_t now) {
        if (contactDown || !g_shell.idle() || g_shell.activeStylus()) {
            busySince = 0;
            ink.postpone(now);
            if (replayAt) replayAt = now + quietMs;
            return;
        }
        if (!pendingView.empty() || !retry.empty() || !fastDamage.empty()) return;
        if (replayAt && now >= replayAt) {
            if (!readyForRepair(now)) return;
            const auto* page = g_shell.surface();
            if (!page) return;
            g_shell.reconcileDisplay();
            replayAt = 0;
            present({RefreshKind::Partial, {0, 0, page->width, page->height}}, Presentation::Repair);
            return;
        }
        // Never hold the input loop through a long series of blocking updates.
        const auto start = nowMs();
        const int budget = int(std::clamp<int64_t>(12000 / std::max<int64_t>(1, partialCostUs), 1, 4));
        for (int i = 0; i < budget; ++i) {
            const auto regions = ink.due(now);
            if (regions.empty() || nowMs() - start >= 12 || !readyForRepair(now)) break;
            present({RefreshKind::Partial, regions.back().expanded(4)}, Presentation::Repair);
            if (!retry.empty()) break;
        }
    }

    int tickDelay() const { return fastDamage.empty() && pendingView.empty() ? 80 : 20; }
} g_screen;

void flushToScreen() {
    if (promptQueued && g_shell.idle()) {
        promptQueued = false;
        flushToScreen();
        int maxLen = std::clamp(pendingPrompt.max_len, 16, int(sizeof(promptBuffer) - 1));
        g_iv.OpenKeyboard(pendingPrompt.title.c_str(), promptBuffer, maxLen, 0, onKeyboardDone);
        return;
    }
    // A workspace can queue more than one update, e.g. pen-down ink, then the UI it
    // held back. Each goes out as its own update, in order.
    for (;;) {
        RefreshRequest req = g_shell.consumeRefresh();
        if (req.kind == RefreshKind::None || req.rect.empty())
            break;
        g_screen.present(req, restoreAfterOverlay ? Presentation::Force : Presentation::Normal);
        if (req.kind == RefreshKind::Full || !contactDown) restoreAfterOverlay = false;
    }
    g_screen.settle();
}

void ScreenUpdates::present(const RefreshRequest& req, Presentation policy) {
    // The controller may still be reading the last menu from shared RAM.
    // Queue damage before touching RAM. On release, copy the current surface
    // once, including all intervening panels. Never wait on pen or pan input.
    const bool settled = !contactDown && g_shell.idle() && fastDamage.empty() &&
        (req.kind == RefreshKind::Partial || req.kind == RefreshKind::Fast);
    const bool mayDefer = policy == Presentation::Normal ||
        (policy == Presentation::Repaint && !pendingView.empty());
    if (settled && mayDefer && g_iv.SetWeakTimer && g_iv.IsUpdateInProcess && g_iv.IsUpdateInProcess()) {
        const auto now = nowMs();
        if (pendingView.empty()) viewQueuedAt = now;
        // Bound delay on firmware that leaves the busy flag set.
        if (now - viewQueuedAt < 250) {
            trace("busy", req.kind, req.rect);
            pendingView.include(req.rect);
            return;
        }
    }

    const Surface8* surf = g_shell.surface();
    IvCanvas* fb = acquireFramebuffer();
    if (!surf || !fb || !fb->addr || fb->width != surf->width || fb->height != surf->height ||
        (fb->depth != 8 && fb->depth != 24 && fb->depth != 32) ||
        fb->scanline < int64_t(fb->width) * (fb->depth / 8)) {
        // Reattach on retry. An invalid attachment may never become usable.
        releaseFramebuffer();
        if (retry.empty()) retryStarted = nowUs();
        retry.include(req.rect);
        return;
    }

    const RectI oldLead = leadDamage.clipped(fb->width, fb->height);
    leadDamage = {};
    const bool recovering = !retry.empty();
    RectI r = req.rect.clipped(fb->width, fb->height);
    if (!pendingView.empty() && (settled || req.kind == RefreshKind::Full)) {
        queuedViewDelay.add((nowMs() - viewQueuedAt) * 1000);
        trace("release", req.kind, pendingView);
        r.include(pendingView.clipped(fb->width, fb->height));
        pendingView = {};
        policy = Presentation::Force;
    }
    auto rectsOverlap = [](RectI a, RectI b) {
        return !a.empty() && !b.empty() && a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
    };
    const bool mergeLead = !oldLead.empty() &&
        ((req.kind == RefreshKind::Handwrite && req.handwrite == HandwriteMode::Ink) ||
         rectsOverlap(oldLead.expanded(32), r));
    if (mergeLead) {
        r.include(oldLead);
    } else if (!oldLead.empty()) {
        if (fb->depth == 8 && g_shell.nativeLabels().empty()) {
            ink.track(oldLead, nowMs());
            RectI leadRestored = InkPreview::restore(*surf, fb->addr, fb->scanline, oldLead);
            if (!leadRestored.empty()) submit(RefreshKind::Handwrite, leadRestored);
        } else {
            surf->blitToFramebuffer(fb->addr, fb->width, fb->height, fb->scanline, fb->depth, oldLead);
            submit(RefreshKind::Partial, oldLead);
        }
    }
    if (recovering) {
        retryTime.add(nowUs() - retryStarted);
        r.include(retry.clipped(fb->width, fb->height));
        retry = {};
        policy = Presentation::Force;
    }
    if (r.empty())
        return;

    const int64_t copyStart = nowUs();
    const auto& labels = g_shell.nativeLabels();
    auto kind = recovering && req.kind != RefreshKind::Full ? RefreshKind::Partial : req.kind;
    // Only transient previews need an idle replay. A settled menu already
    // receives a grayscale update covering the complete requested region.
    if (kind == RefreshKind::Handwrite || (kind == RefreshKind::Fast && contactDown))
        replayAt = nowMs() + quietMs;
    if (kind == RefreshKind::Handwrite && req.handwrite != HandwriteMode::Direct) {
        const bool drawing = req.handwrite == HandwriteMode::Ink;
        if (fb->depth == 8 && labels.empty() && (!drawing || g_iv.SetWeakTimer)) {
            if (drawing) {
                ink.postpone(nowMs());
                if (mergeLead) InkPreview::restore(*surf, fb->addr, fb->scanline, oldLead);
                r = ink.paint(*surf, fb->addr, fb->scanline, r);
                if (mergeLead) r.include(oldLead);
                if (g_shell.activeStylus()) {
                    leadDamage = InkPreview::drawLead(*surf, fb->addr, fb->scanline, req.lead);
                    if (!leadDamage.empty()) ink.track(leadDamage, nowMs());
                    r.include(leadDamage);
                }
            } else {
                ink.track(r, nowMs());
                r = InkPreview::restore(*surf, fb->addr, fb->scanline, r);
            }
            frameTime.add(nowUs() - copyStart);
            if (!r.empty()) submit(kind, r);
            return;
        }
        kind = RefreshKind::Partial;
    }
    if (kind == RefreshKind::Fast && !contactDown) kind = RefreshKind::Partial;

    // Never elide explicit refreshes, OS restores or the grayscale pass
    // following A2. A matching framebuffer does not imply a settled panel.
    if (fb->depth == 8 && labels.empty() && (policy == Presentation::Repaint ||
        (policy == Presentation::Normal && kind == RefreshKind::Fast))) {
        r = surf->changedBounds(fb->addr, fb->scanline, r);
    }
    // Recopy the fast-update footprint when forcing/repairing or when this partial update overlaps it.
    const RectI clippedFast = fastDamage.clipped(fb->width, fb->height);
    if (kind == RefreshKind::Partial && !clippedFast.empty() &&
        (policy == Presentation::Force || policy == Presentation::Repair || rectsOverlap(r, clippedFast)))
        r.include(clippedFast);
    if (r.empty()) return;
    // A repaint with no changed pixels must not cancel a pending ink repair.
    if (kind == RefreshKind::Full || (settled && r.width() == fb->width && r.height() == fb->height))
        replayAt = 0;
    surf->blitToFramebuffer(fb->addr, fb->width, fb->height, fb->scanline, fb->depth, r);

    if (noteFont && !labels.empty()) {
        const auto* oldFont = g_iv.GetFont();
        for (const auto& label : labels) {
            auto box = label.rect;
            if (box.x1 <= r.x0 || box.x0 >= r.x1 || box.y1 <= r.y0 || box.y0 >= r.y1)
                continue;
            g_iv.SetFont(noteFont, label.selected ? 0xffffff : 0);
            // InkView ALIGN_CENTER | VALIGN_MIDDLE | DOTS
            g_iv.DrawTextRect(box.x0, box.y0, box.width(), box.height(), label.title.c_str(), 2 | 32 | 512);
        }
        if (oldFont)
            g_iv.SetFont(oldFont, 0);
    }

    if (kind == RefreshKind::Handwrite && g_iv.SetWeakTimer) ink.track(r, nowMs());
    frameTime.add(nowUs() - copyStart);
    submit(kind, r);
}

void onTimerTick() {
    if (!g_initialized)
        return;
    if (visible) {
        const auto now = nowMs();
        g_shell.onTick(now);
        // Keep autosave running while the reader owns the display.
        if (!restoreAfterOverlay) {
            flushToScreen();
            g_screen.serviceIdle(now);
        }
    }
    if (g_iv.SetWeakTimer) {
        g_iv.SetWeakTimer("InkCanvasTick", onTimerTick, g_screen.tickDelay());
    }
}

void sizeLabelFont(int w, int h) {
    if (!g_iv.DefaultFont || !g_iv.OpenFont || !g_iv.CloseFont || !g_iv.SetFont || !g_iv.GetFont ||
        !g_iv.DrawTextRect)
        return;
    UiLayout tmp;
    tmp.resize(w, h);
    if (noteFont) g_iv.CloseFont(noteFont);
    noteFont = nullptr;
    if (auto* name = g_iv.DefaultFont(0))
        noteFont = g_iv.OpenFont(name, tmp.px(30), 1);
    g_shell.setNativeTextAvailable(noteFont != nullptr);
}

bool syncScreenSize() {
    if (!g_iv.GetTaskFramebuffer || !g_iv.GetCurrentTask)
        return false;
    IvCanvas* fb = acquireFramebuffer();
    const Surface8* surf = g_shell.surface();
    if (fb && fb->width > 0 && fb->height > 0 &&
        (!surf || fb->width != surf->width || fb->height != surf->height)) {
        g_edges.reset();
        sizeLabelFont(fb->width, fb->height);
        g_shell.resize(fb->width, fb->height);
        return true;
    }
    return false;
}

int mainHandler(int type, int par1, int par2) {
    int64_t t = nowMs();

    switch (type) {
    case kEvtInit: {
        g_iv.OpenScreen();
        if (g_iv.SetPanelType)
            g_iv.SetPanelType(0);

        g_shell.host.periodicTicks = g_iv.SetWeakTimer != nullptr;
        g_shell.host.presentImmediate = flushToScreen;
        g_shell.host.navigationReady = [] { return g_screen.navigationReady(); };
        g_shell.host.requestExit = []() {
            if (g_iv.CloseApp)
                g_iv.CloseApp();
        };
        if (g_iv.OpenKeyboard) {
            g_shell.host.requestTextInput = [](const TextPromptRequest& req) {
                pendingPrompt = req;
                std::snprintf(promptBuffer, sizeof(promptBuffer), "%s", req.initial_value.c_str());
                promptQueued = true;
            };
        }

        int w = g_iv.ScreenWidth ? g_iv.ScreenWidth() : 1404;
        int h = g_iv.ScreenHeight ? g_iv.ScreenHeight() : 1872;
        if (g_iv.GetTaskFramebuffer && g_iv.GetCurrentTask) {
            IvCanvas* fb = acquireFramebuffer();
            if (fb && fb->width > 0 && fb->height > 0) {
                w = fb->width;
                h = fb->height;
            }
        }

        visible = true;
        g_edges.acquire(g_iv);
        const char* env_dir = std::getenv("INKCANVAS_DATA_DIR");
        std::string data_dir = (env_dir && env_dir[0]) ? std::string(env_dir) : "/mnt/ext1/InkCanvas";

        g_shell.setWorkspace(std::make_unique<NotesWorkspace>(true));
        sizeLabelFont(w, h);
        g_shell.init(w, h, data_dir);
        g_initialized = true;
        flushToScreen();

        for (int area = 0; area < 2; ++area)
            std::fprintf(stderr, "InkCanvas: %s gesture flags %d (-1 if unavailable)\n",
                         area ? "bottom" : "top",
                         g_iv.GetGestureFlags ? g_iv.GetGestureFlags(area, 3) : -1);
        const char* hwPath = g_iv.PartialUpdateHandwrite ? "PartialUpdateHandwrite"
                           : g_iv.UpdateEx               ? "UpdateEx(kUpdHandwrite)"
                           : g_iv.DynamicUpdateA2        ? "DynamicUpdateA2"
                                                         : "fallback";
        std::fprintf(stderr, "InkCanvas %s: initial frame ready (%dx%d, hw=%s)\n", INKCANVAS_VERSION, w, h, hwPath);
        std::fflush(stderr);

        if (g_iv.SetWeakTimer) {
            g_iv.SetWeakTimer("InkCanvasTick", onTimerTick, 80);
        }
        break;
    }

    case kEvtShow:
    case kEvtForeground:
    case kEvtRepaint:
    case kEvtOrientation: {
        if (!g_initialized || (!visible && type != kEvtShow && type != kEvtForeground))
            break;
        const bool returning = !visible;
        visible = true;
        g_edges.acquire(g_iv);
        releaseFramebuffer();
        if (syncScreenSize()) {
            restoreAfterOverlay = false;
            flushToScreen();
        } else if (const auto* surface = g_shell.surface()) {
            // Init already presented the first frame. Show and repaint can
            // arrive back-to-back with an unchanged shared buffer.
            bool restore = returning || restoreAfterOverlay || type == kEvtOrientation;
            restoreAfterOverlay = false;
            g_screen.present({RefreshKind::Partial, {0, 0, surface->width, surface->height}},
                             restore || contactDown ? Presentation::Force : Presentation::Repaint);
            g_screen.settle();
        }
        break;
    }

    case kEvtControlPanelAboutToOpen: {
        if (visible && g_shell.activeStylus()) return 1;
        g_edges.reset();
        // The reader is taking the screen; drop any contact it started.
        std::fprintf(stderr, "InkCanvas: control panel opening\n");
        const bool awaitClear = contactDown;
        contactDown = false;
        if (g_initialized && visible) {
            g_shell.onPointerCancel(awaitClear);
            flushToScreen();
        }
        restoreAfterOverlay = true;
        break;
    }

    case kEvtMtSync: {
        if (!g_initialized || !visible)
            break;
        static std::vector<PointerSample> frame;
        frame.reserve(kMtSectionLen);
        auto dispatch = [&](IvPointer* sec, unsigned sectionIndex) {
            if (!sec)
                return;
            g_seen_mtsync = true;
            frame.clear();
            for (int slot = 0; slot < kMtSectionLen; ++slot) {
                const auto& p = sec[slot];
                if (p.active) {
                    bool extraDigitizer = sectionIndex > 0 &&
                        static_cast<InputDevKind>(p.devtype) == InputDevKind::Digitizer;
                    PointerSource source = extraDigitizer ? PointerSource::InkViewExtra
                                                          : PointerSource::InkViewMt;
                    int64_t receiveUs = nowUs();
                    int64_t hardwareUs = p.timems > 0 && p.timems <= INT64_MAX / 1000 ? p.timems * 1000LL : 0;
                    // Some firmware timestamps use another epoch. Report only
                    // plausible ages in the monotonic receive clock.
                    if (hardwareUs > 0 && hardwareUs <= receiveUs && receiveUs-hardwareUs < 10000000)
                        eventAge.add(receiveUs-hardwareUs);
                    frame.push_back({slot, true, float(p.x), float(p.y), p.pressure, p.tilt_x, p.tilt_y,
                                     static_cast<InputDevKind>(p.devtype), p.tools, t,
                                     hardwareUs, receiveUs, source});
                }
            }
            if (frame.size() > 1) normalizePointerFrame(frame, nowUs());
            contactDown = !frame.empty();
            restoreAfterOverlay = false;
            if (contactDown && !g_edges.rejected()) {
                if (const auto* surface = g_shell.surface()) {
                    UiLayout layout;
                    layout.resize(surface->width, surface->height);
                    g_edges.observe(frame, surface->height, layout.px(32));
                }
            }
            const auto renderStart = nowUs();
            g_shell.onPointerFrame(frame, t);
            inputTime.add(nowUs() - renderStart);
            if (!contactDown) g_edges.release(g_iv);
        };
        unsigned idx = static_cast<unsigned>(par1);
        int64_t startUs = nowUs();
        auto submitPenDown = [&](bool hadStylus) {
            if (hadStylus || !g_shell.activeStylus()) return;
            // Submit pen-down before replaying the rest of a buffered input batch.
            flushToScreen();
            int64_t hardwareUs = 0;
            for (const auto& p : frame) {
                if (p.active && p.hardware_time_us > 0 &&
                    (p.dev == InputDevKind::Digitizer || StylusClassifier::explicitStylus(p))) {
                    hardwareUs = p.hardware_time_us;
                    break;
                }
            }
            g_penDown.add(nowUs() - startUs, hardwareUs);
        };
        if (g_iv.GetTouchContainerLength && g_iv.GetTouchSection) {
            unsigned n = std::max(1u, g_iv.GetTouchContainerLength(idx));
            for (unsigned i = 0; i < n; ++i) {
                bool hadStylus = g_shell.activeStylus();
                dispatch(g_iv.GetTouchSection(idx, i), i);
                submitPenDown(hadStylus);
            }
        } else if (g_iv.GetTouchInfoI) {
            bool hadStylus = g_shell.activeStylus();
            dispatch(g_iv.GetTouchInfoI(idx), 0);
            submitPenDown(hadStylus);
        }
        flushToScreen();
        break;
    }

    case kEvtPointerCancel: {
        const bool awaitClear = contactDown;
        contactDown = false;
        g_edges.reset();
        if (!g_initialized || !visible)
            break;
        g_shell.onPointerCancel(awaitClear);
        flushToScreen();
        break;
    }

    // Use single-pointer events only if InkView isn't sending EVT_MTSYNC.
    case kEvtPointerDown:
    case kEvtPointerMove:
    case kEvtPointerDrag:
    case kEvtPointerUp: {
        if (!g_initialized || !visible || g_seen_mtsync)
            break;
        PointerSample ps;
        ps.slot = 0;
        ps.active = type != kEvtPointerUp;
        ps.x = static_cast<float>(par1);
        ps.y = static_cast<float>(par2);
        ps.pressure = 0;
        ps.dev = InputDevKind::Unknown;
        ps.time_ms = t;
        ps.hardware_time_us = 0;
        ps.monotonic_time_us = nowUs();
        ps.source = PointerSource::InkViewSinglePointer;
        contactDown = ps.active;
        g_shell.onPointerFrame({ps}, t);
        flushToScreen();
        break;
    }

    case kEvtKeyPress: {
        if (!g_initialized)
            break;
        g_shell.onKey(par1, t);
        flushToScreen();
        break;
    }

    case kEvtHide:
    case kEvtBackground:
    case kEvtExit: {
        contactDown = false;
        if (g_initialized && visible) {
            visible = false;
            g_edges.restore(g_iv);
            g_penDown.report();
            g_screen.report();
            // A hide/background transition terminates the platform stream.
            // Do not wait for an empty frame that may never arrive; resume
            // must accept the first new pen contact.
            g_shell.suspend(false);
            releaseFramebuffer();
        }
        break;
    }

    default:
        break;
    }
    return 0;
}

} // namespace

int main() {
    // Buffer the log: InkView can write thousands of input warnings in one session.
    static char diagnostics[16384];
    std::setvbuf(stderr, diagnostics, _IOFBF, sizeof(diagnostics));
    if (!g_iv.load()) {
        std::fprintf(stderr, "InkCanvas: failed to load libinkview.so (%s)\n", dlerror());
        return 1;
    }
    const InkViewCapabilities& caps = g_iv.capabilities;
    std::fprintf(stderr,
                 "InkCanvas: capabilities mt=%d sections=%d pressure=%d tilt=%d timestamp_field=%d "
                 "handwrite=%d edge_api=%d keyboard=%d\n",
                 caps.multiTouch, caps.touchSections, caps.pressure, caps.tilt,
                 caps.hardwareTimestampField, caps.handwriteUpdate,
                 caps.edgeGestureApi, caps.keyboardApi);
    g_iv.InkViewMain(mainHandler);
    g_edges.restore(g_iv);
    if (noteFont)
        g_iv.CloseFont(noteFont);
    releaseFramebuffer();
    return 0;
}
