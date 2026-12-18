#include "../app/shell.hpp"
#include "../notes/notes_workspace.hpp"
#include "inkview_bridge.hpp"
#include "ink_preview.hpp"

#include <algorithm>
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

// Log pen-down timings on hide or exit so a stroke never has to wait on disk I/O.
struct PenDownStats {
    unsigned count = 0;
    int64_t sumUs = 0, maxUs = 0;
    unsigned hardwareCount = 0;
    int64_t hardwareSumUs = 0, hardwareMaxUs = 0;
    void add(int64_t us, int64_t hardwareUs = 0) {
        ++count;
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

// InkView's top and bottom swipe recognizers only arm on a pointer-down while the
// screen is not in A2 mode (global_gesture.c checks IsInA2Update()). A2 is therefore
// used only while a contact is down; once every contact lifts, the A2 area gets one
// grayscale partial update, which ends A2 mode and clears its ghosting.
struct ScreenUpdates {
    InkPreview ink;
    RectI a2; // Painted in A2 since the last grayscale update of that area.

    int64_t lastPreviewEnd = 0;
    int64_t previewGap = 8;

    // Leave the latest camera position pending while the panel or the input
    // queue is busy. Bound the wait on firmware with stale status reports.
    bool navigationReady() const {
        if (a2.empty()) return true;
        const int64_t elapsed = nowMs() - lastPreviewEnd;
        if (elapsed < previewGap) return false;
        if (elapsed < 120 && g_iv.IsUpdateInProcess && g_iv.IsUpdateInProcess()) return false;
        return elapsed >= 64 || !g_iv.PendingHwEventsCount || g_iv.PendingHwEventsCount() <= 1;
    }

    void present(RefreshKind kind, RectI r) {
        const int64_t start = nowUs();
        submit(kind, r);
        const int64_t waitedMs = (nowUs() - start) / 1000;
        if (kind == RefreshKind::Fast && contactDown) {
            lastPreviewEnd = nowMs();
            // Some readers block even without UPD_WAIT_BEFORE. Back off
            // after a stall, then recover gradually on quick submissions.
            const int64_t minimum = g_iv.IsUpdateInProcess ? 8 : 32;
            previewGap = waitedMs >= 40 ? std::min<int64_t>(64, previewGap + 16)
                                        : std::max(minimum, previewGap - 4);
        }
        if (waitedMs >= 60)
            std::fprintf(stderr, "InkCanvas: update kind %d %dx%d took %lld ms\n", int(kind), r.width(),
                         r.height(), static_cast<long long>(waitedMs));
    }

    void submit(RefreshKind kind, RectI r) {
        switch (kind) {
        case RefreshKind::Handwrite:
            g_iv.updateHandwrite(r.x0, r.y0, r.width(), r.height());
            break;
        case RefreshKind::Fast:
            if (contactDown) {
                g_iv.updateFast(r.x0, r.y0, r.width(), r.height());
                a2.include(r);
                break;
            }
            [[fallthrough]];
        case RefreshKind::Partial:
            r.include(a2);
            a2 = {};
            g_iv.updatePartial(r.x0, r.y0, r.width(), r.height());
            ink.coveredBy(r);
            break;
        case RefreshKind::Full:
            a2 = {};
            ink = {};
            g_iv.updateFull();
            break;
        default:
            break;
        }
    }

    void settle() {
        if (contactDown) return;
        if (!a2.empty()) {
            RectI r = a2;
            a2 = {};
            g_iv.updatePartial(r.x0, r.y0, r.width(), r.height());
        }
        if (g_iv.inA2() && g_iv.ExitUpdateA2) {
            std::fprintf(stderr, "InkCanvas: A2 mode left on with no contact; exiting it\n");
            g_iv.ExitUpdateA2();
        }
    }
} g_screen;

void presentRequest(const RefreshRequest& req, bool restore = false);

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
    for (int i = 0; i < 4; ++i) {
        RefreshRequest req = g_shell.consumeRefresh();
        if (req.kind == RefreshKind::None || req.rect.empty())
            break;
        presentRequest(req, restoreAfterOverlay && req.kind == RefreshKind::Partial);
        if (req.kind == RefreshKind::Full || !contactDown) restoreAfterOverlay = false;
    }
    g_screen.settle();
}

void presentRequest(const RefreshRequest& req, bool restore) {
    const Surface8* surf = g_shell.surface();
    if (!surf || !g_iv.GetTaskFramebuffer || !g_iv.GetCurrentTask)
        return;

    IvCanvas* fb = acquireFramebuffer();
    if (!fb || !fb->addr)
        return;

    RectI r = req.rect.clipped(fb->width, fb->height);
    if (r.empty())
        return;

    const auto& labels = g_shell.nativeLabels();
    if (req.handwrite == HandwriteMode::Restore && req.kind == RefreshKind::Handwrite &&
        fb->depth == 8 && labels.empty()) {
        InkPreview::restore(*surf, fb->addr, fb->scanline, r);
        g_screen.present(RefreshKind::Handwrite, r);
        return;
    }
    if (req.handwrite == HandwriteMode::Ink && req.kind == RefreshKind::Handwrite) {
        if (fb->depth == 8 && g_iv.SetWeakTimer && labels.empty()) {
            g_screen.ink.postpone(nowMs());
            r = g_screen.ink.paint(*surf, fb->addr, fb->scanline, r);
            if (!r.empty()) g_screen.present(RefreshKind::Handwrite, r);
            return;
        }
        // Without an idle timer we must present final shades immediately.
        presentRequest({RefreshKind::Partial, r}, restore);
        return;
    }
    // Never elide explicit refreshes, OS restores or the grayscale pass
    // following A2. A matching framebuffer does not imply a settled panel.
    const bool page = r.width() == surf->width && r.height() == surf->height;
    const bool comparePage = page && req.kind == RefreshKind::Partial && !contactDown;
    if (!restore && fb->depth == 8 && labels.empty() &&
        (req.kind == RefreshKind::Fast || comparePage)) {
        r = surf->changedBounds(fb->addr, fb->scanline, r);
        if (r.empty()) {
            if (comparePage) g_screen.settle();
            return;
        }
    }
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

    g_screen.present(req.kind, r);
}

void onTimerTick() {
    if (!g_initialized)
        return;
    if (visible) {
        const auto now = nowMs();
        g_shell.onTick(now);
        flushToScreen();
        if (!g_shell.idle()) {
            g_screen.ink.postpone(now);
        } else if (auto area = g_screen.ink.takeDue(now); !area.empty()) {
            // A resting palm can keep contactDown true after the pen lifts.
            // Reissue even if the task framebuffer already matches the canvas.
            presentRequest({RefreshKind::Partial, area.expanded(4)}, true);
        }
    }
    if (g_iv.SetWeakTimer) {
        g_iv.SetWeakTimer("InkCanvasTick", onTimerTick, g_screen.a2.empty() ? 80 : 20);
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
        const char* env_dir = std::getenv("INKCANVAS_DATA_DIR");
        std::string data_dir = (env_dir && env_dir[0]) ? std::string(env_dir) : "/mnt/ext1/InkCanvas";

        g_shell.setWorkspace(std::make_unique<NotesWorkspace>());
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
        releaseFramebuffer();
        if (syncScreenSize()) {
            flushToScreen();
        } else if (const auto* surface = g_shell.surface()) {
            // Init already presented the first frame. Show and repaint can
            // arrive back-to-back with an unchanged shared buffer.
            bool restore = returning || restoreAfterOverlay || type == kEvtOrientation;
            restoreAfterOverlay = false;
            presentRequest({RefreshKind::Partial, {0, 0, surface->width, surface->height}}, restore);
            g_screen.settle();
        }
        break;
    }

    case kEvtControlPanelAboutToOpen: {
        // The reader is taking the screen; drop any contact it started.
        std::fprintf(stderr, "InkCanvas: control panel opening\n");
        const bool awaitClear = contactDown;
        if (g_initialized && visible) {
            g_shell.onPointerCancel(awaitClear);
            flushToScreen();
        }
        contactDown = false;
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
                    frame.push_back({slot, true, float(p.x), float(p.y), p.pressure, p.tilt_x, p.tilt_y,
                                     static_cast<InputDevKind>(p.devtype), p.tools, t,
                                     hardwareUs, receiveUs, source});
                }
            }
            if (frame.size() > 1) normalizePointerFrame(frame, nowUs());
            contactDown = !frame.empty();
            g_shell.onPointerFrame(frame, t);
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
            g_penDown.report();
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
    // Never consume events: InkView's top and bottom swipes must always reach the reader.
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
    if (noteFont)
        g_iv.CloseFont(noteFont);
    releaseFramebuffer();
    return 0;
}
