#include "../app/shell.hpp"
#include "../notes/notes_workspace.hpp"
#include "display_presenter.hpp"
#include "edge_navigation.hpp"
#include "inkview_bridge.hpp"
#include "telemetry.hpp"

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
FrameTelemetry g_telemetry;
EdgeNavigation g_edges;
bool g_initialized = false;
bool g_seen_mtsync = false;
IvCanvas* g_framebuffer = nullptr;
bool g_fbOwned = false;
bool g_visible = false;
bool g_restoreAfterOverlay = false;
bool g_contactDown = false; // Any finger or pen on the screen in the last input frame.

char g_promptBuffer[512]{};
TextPromptRequest g_pendingPrompt;
bool g_promptQueued = false;
void* g_noteFont = nullptr;

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int64_t nowUs() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

IvCanvas* acquireFramebuffer() {
    // The task framebuffer is a shared memory attachment. Hold one while visible.
    if (!g_framebuffer) {
        if (g_iv.GetTaskFramebuffer && g_iv.GetCurrentTask) {
            g_framebuffer = g_iv.GetTaskFramebuffer(g_iv.GetCurrentTask());
            g_fbOwned = g_framebuffer != nullptr;
        }
        if (!g_framebuffer && g_iv.GetCanvas) {
            g_framebuffer = g_iv.GetCanvas();
            g_fbOwned = false;
        }
    }
    return g_framebuffer;
}

void releaseFramebuffer() {
    if (g_framebuffer && g_fbOwned && g_iv.ReleaseTaskFramebuffer)
        g_iv.ReleaseTaskFramebuffer(g_framebuffer);
    g_framebuffer = nullptr;
    g_fbOwned = false;
}

void drawNativeLabels(const RectI& r) {
    if (!g_noteFont) return;
    const auto& labels = g_shell.nativeLabels();
    const auto* oldFont = g_iv.GetFont();
    for (const auto& label : labels) {
        auto box = label.rect;
        if (box.x1 <= r.x0 || box.x0 >= r.x1 || box.y1 <= r.y0 || box.y0 >= r.y1)
            continue;
        g_iv.SetFont(g_noteFont, label.selected ? 0xffffff : 0);
        // InkView ALIGN_CENTER | VALIGN_MIDDLE | DOTS
        g_iv.drawTextRect(box.x0, box.y0, box.width(), box.height(), label.title.c_str(), 2 | 32 | 512);
    }
    if (oldFont) g_iv.SetFont(oldFont, 0);
}

DisplayPresenter g_presenter({
    .iv = &g_iv,
    .telemetry = &g_telemetry,
    .nowMs = nowMs,
    .nowUs = nowUs,
    .acquireFramebuffer = acquireFramebuffer,
    .releaseFramebuffer = releaseFramebuffer,
    .surface = [] { return g_shell.surface(); },
    .nativeLabels = []() -> const std::vector<NativeLabel>& { return g_shell.nativeLabels(); },
    .reconcileDisplay = [] { g_shell.reconcileDisplay(); },
    .drawLabels = drawNativeLabels,
    .contactDown = [] { return g_contactDown; },
    .idle = [] { return g_shell.idle(); },
    .activeStylus = [] { return g_shell.activeStylus(); },
    .hasTimer = [] { return g_iv.SetWeakTimer != nullptr; },
});

void flushToScreen();
void onTimerTick();

int g_timerDelayMs = DisplayPresenter::kIdleTickMs;

void syncTimer(bool force = false) {
    if (!g_iv.SetWeakTimer || !g_initialized) return;
    const int want = g_presenter.tickDelay();
    if (force || want < g_timerDelayMs) {
        g_timerDelayMs = want;
        g_iv.SetWeakTimer("InkCanvasTick", onTimerTick, want);
    }
}

void onKeyboardDone(char* text) {
    g_restoreAfterOverlay = true;
    g_presenter.schedulePoolScrub();
    g_shell.onTextInput(g_pendingPrompt.prompt_id, text ? std::string(text) : std::string{}, text != nullptr);
    flushToScreen();
}

void flushToScreen() {
    if (g_promptQueued && g_shell.idle()) {
        g_promptQueued = false;
        flushToScreen();
        int maxLen = std::clamp(g_pendingPrompt.max_len, 16, int(sizeof(g_promptBuffer) - 1));
        g_iv.OpenKeyboard(g_pendingPrompt.title.c_str(), g_promptBuffer, maxLen, 0, onKeyboardDone);
        return;
    }
    const bool forceAll = g_restoreAfterOverlay;
    g_presenter.flush([] { return g_shell.consumeRefresh(); }, forceAll);
    if (!g_contactDown) g_restoreAfterOverlay = false;
    syncTimer(false);
}

void onTimerTick() {
    if (!g_initialized) return;
    if (g_visible) {
        const auto now = nowMs();
        g_shell.onTick(now);
        // Keep autosave running while the reader owns the display.
        if (!g_restoreAfterOverlay) {
            flushToScreen();
            g_presenter.serviceIdle(now);
        }
    }
    syncTimer(true);
}

void sizeLabelFont(int w, int h) {
    if (!g_iv.DefaultFont || !g_iv.OpenFont || !g_iv.CloseFont || !g_iv.SetFont || !g_iv.GetFont ||
        !g_iv.DrawTextRect)
        return;
    UiLayout tmp;
    tmp.resize(w, h);
    if (g_noteFont) g_iv.CloseFont(g_noteFont);
    g_noteFont = nullptr;
    if (auto* name = g_iv.DefaultFont(0))
        g_noteFont = g_iv.OpenFont(name, tmp.px(30), 1);
    g_shell.setNativeTextAvailable(g_noteFont != nullptr);
}

bool syncScreenSize() {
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
    const int64_t t = nowMs();

    switch (type) {
    case kEvtInit: {
        g_iv.OpenScreen();
        if (g_iv.SetPanelType) g_iv.SetPanelType(0);

        g_shell.host.periodicTicks = g_iv.SetWeakTimer != nullptr;
        g_shell.host.presentImmediate = flushToScreen;
        g_shell.host.navigationReady = [] { return g_presenter.navigationReady(); };
        g_shell.host.hasPendingInput = [] {
            return g_iv.PendingHwEventsCount && g_iv.PendingHwEventsCount() > 0;
        };
        g_shell.host.displayStalled = [] { return g_presenter.stalledRecently(nowMs()); };
        g_shell.host.requestExit = []() {
            if (g_iv.CloseApp) g_iv.CloseApp();
        };
        if (g_iv.OpenKeyboard) {
            g_shell.host.requestTextInput = [](const TextPromptRequest& req) {
                g_pendingPrompt = req;
                std::snprintf(g_promptBuffer, sizeof(g_promptBuffer), "%s", req.initial_value.c_str());
                g_promptQueued = true;
            };
        }

        int w = g_iv.ScreenWidth ? g_iv.ScreenWidth() : 1404;
        int h = g_iv.ScreenHeight ? g_iv.ScreenHeight() : 1872;
        if (IvCanvas* fb = acquireFramebuffer(); fb && fb->width > 0 && fb->height > 0) {
            w = fb->width;
            h = fb->height;
        }

        g_visible = true;
        g_edges.acquire(g_iv);
        const char* env_dir = std::getenv("INKCANVAS_DATA_DIR");
        std::string data_dir = (env_dir && env_dir[0]) ? std::string(env_dir) : "/mnt/ext1/InkCanvas";

        g_shell.setWorkspace(std::make_unique<NotesWorkspace>(true));
        sizeLabelFont(w, h);
        g_shell.init(w, h, data_dir);
        g_initialized = true;
        // Schedule first so the initial full update counts toward the burst.
        g_presenter.schedulePoolScrub();
        flushToScreen();

        for (int area = 0; area < 2; ++area)
            std::fprintf(stderr, "InkCanvas: %s gesture flags %d (-1 if unavailable)\n",
                         area ? "bottom" : "top",
                         g_iv.GetGestureFlags ? g_iv.GetGestureFlags(area, 3) : -1);
        const char* hwPath = g_iv.PartialUpdateHandwrite ? "PartialUpdateHandwrite"
                           : g_iv.UpdateEx               ? "UpdateEx(kUpdHandwrite)"
                           : g_iv.DynamicUpdateA2        ? "DynamicUpdateA2"
                                                         : "fallback";
        std::fprintf(stderr, "InkCanvas %s: initial frame ready (%dx%d, hw=%s, wait=%d)\n",
                     INKCANVAS_VERSION, w, h, hwPath, int(g_iv.capabilities.waitUpdate));
        std::fflush(stderr);

        syncTimer(true);
        break;
    }

    case kEvtShow:
    case kEvtForeground:
    case kEvtRepaint:
    case kEvtOrientation: {
        if (!g_initialized || (!g_visible && type != kEvtShow && type != kEvtForeground))
            break;
        const bool returning = !g_visible;
        const bool orientation = type == kEvtOrientation;
        g_visible = true;
        g_edges.acquire(g_iv);
        if (orientation) releaseFramebuffer();
        if (syncScreenSize()) {
            g_restoreAfterOverlay = false;
            g_presenter.schedulePoolScrub();
            flushToScreen();
        } else if (const auto* surface = g_shell.surface()) {
            const bool restore = returning || g_restoreAfterOverlay || orientation;
            if (restore) {
                g_presenter.resetMode();
                g_presenter.schedulePoolScrub();
            }
            // Elide unchanged frames via changedBounds on ordinary OS repaints
            // while still deferring during busy menu transitions.
            g_restoreAfterOverlay = false;
            Presentation policy = (restore || g_contactDown) ? Presentation::Force : Presentation::Repaint;
            g_presenter.present({RefreshKind::Partial, {0, 0, surface->width, surface->height}}, policy);
            g_presenter.settle();
        }
        break;
    }

    case kEvtControlPanelAboutToOpen: {
        if (g_visible && g_shell.activeStylus()) return 1;
        g_edges.reset();
        std::fprintf(stderr, "InkCanvas: control panel opening\n");
        const bool awaitClear = g_contactDown;
        g_contactDown = false;
        if (g_initialized && g_visible) {
            g_shell.onPointerCancel(awaitClear);
            flushToScreen();
        }
        g_restoreAfterOverlay = true;
        g_presenter.schedulePoolScrub();
        break;
    }

    case kEvtMtSync: {
        if (!g_initialized || !g_visible) break;
        static constexpr long long kSimultaneousSplitGapMs = 2;
        static constexpr float kMaxSplitJumpSq =
            NotesWorkspace::kStylusJumpSplitPx * NotesWorkspace::kStylusJumpSplitPx;
        static std::vector<PointerSample> frame;
        frame.reserve(kMtSectionLen);
        auto isStylusSlot = [](const IvPointer& p) {
            return p.active &&
                   StylusClassifier::explicitStylus(static_cast<InputDevKind>(p.devtype), p.tools);
        };
        auto sectionHasActive = [](IvPointer* sec) {
            if (!sec) return false;
            for (int slot = 0; slot < kMtSectionLen; ++slot)
                if (sec[slot].active) return true;
            return false;
        };
        auto sectionHasStylus = [&](IvPointer* sec) {
            if (!sec) return false;
            for (int slot = 0; slot < kMtSectionLen; ++slot)
                if (isStylusSlot(sec[slot])) return true;
            return false;
        };
        auto sectionTimestamp = [](IvPointer* sec) -> long long {
            if (!sec) return 0;
            for (int slot = 0; slot < kMtSectionLen; ++slot)
                if (sec[slot].active && sec[slot].timems > 0) return sec[slot].timems;
            return 0;
        };
        auto firstStylusPos = [&](IvPointer* sec, float& x, float& y) {
            if (!sec) return false;
            for (int slot = 0; slot < kMtSectionLen; ++slot) {
                const auto& p = sec[slot];
                if (isStylusSlot(p)) {
                    x = float(p.x);
                    y = float(p.y);
                    return true;
                }
            }
            return false;
        };
        auto appendSection = [&](IvPointer* sec, unsigned sectionIndex) {
            if (!sec) return;
            g_seen_mtsync = true;
            for (int slot = 0; slot < kMtSectionLen; ++slot) {
                const auto& p = sec[slot];
                if (!p.active) continue;
                bool extraDigitizer = sectionIndex > 0 &&
                    static_cast<InputDevKind>(p.devtype) == InputDevKind::Digitizer;
                PointerSource source = extraDigitizer ? PointerSource::InkViewExtra
                                                      : PointerSource::InkViewMt;
                int64_t receiveUs = nowUs();
                int64_t hardwareUs = p.timems > 0 && p.timems <= INT64_MAX / 1000 ? p.timems * 1000LL : 0;
                if (hardwareUs > 0 && hardwareUs <= receiveUs && receiveUs - hardwareUs < 10000000)
                    g_telemetry.eventAge.add(static_cast<uint64_t>(receiveUs - hardwareUs));
                frame.push_back({slot, true, float(p.x), float(p.y), p.pressure, p.tilt_x, p.tilt_y,
                                 static_cast<InputDevKind>(p.devtype), p.tools, t,
                                 hardwareUs, receiveUs, source});
            }
        };
        auto dispatchFrame = [&]() {
            if (frame.size() > 1) normalizePointerFrame(frame, nowUs());
            g_contactDown = !frame.empty() || g_shell.activeStylus();
            g_restoreAfterOverlay = false;
            if (g_contactDown && !g_edges.rejected()) {
                if (const auto* surface = g_shell.surface()) {
                    UiLayout layout;
                    layout.resize(surface->width, surface->height);
                    g_edges.observe(frame, surface->height, layout.px(32));
                }
            }
            const auto renderStart = nowUs();
            g_shell.onPointerFrame(frame, t);
            g_contactDown = !frame.empty() || g_shell.activeStylus();
            g_telemetry.inputTime.add(static_cast<uint64_t>(std::max<int64_t>(0, nowUs() - renderStart)));
            if (!g_contactDown) g_edges.release(g_iv);
        };
        const unsigned idx = static_cast<unsigned>(par1);
        const int64_t startUs = nowUs();
        auto submitPenDown = [&](bool hadStylus) {
            if (hadStylus || !g_shell.activeStylus()) return;
            flushToScreen();
            int64_t hardwareUs = 0;
            for (const auto& p : frame) {
                if (p.active && p.hardware_time_us > 0 && StylusClassifier::explicitStylus(p)) {
                    hardwareUs = p.hardware_time_us;
                    break;
                }
            }
            g_telemetry.penDown.add(nowUs() - startUs, hardwareUs);
        };
        auto dispatchSections = [&](IvPointer* secA, unsigned idxA,
                                    IvPointer* secB = nullptr, unsigned idxB = 0) {
            const bool hadStylus = g_shell.activeStylus();
            frame.clear();
            appendSection(secA, idxA);
            if (secB) appendSection(secB, idxB);
            dispatchFrame();
            submitPenDown(hadStylus);
        };
        if (g_iv.GetTouchContainerLength && g_iv.GetTouchSection) {
            unsigned n = std::max(1u, g_iv.GetTouchContainerLength(idx));
            for (unsigned i = 0; i < n; ++i) {
                IvPointer* sec = g_iv.GetTouchSection(idx, i);
                if (!sec) continue;
                if (i + 1 < n && sectionHasActive(sec) && !sectionHasStylus(sec)) {
                    IvPointer* secNext = g_iv.GetTouchSection(idx, i + 1);
                    if (secNext && sectionHasStylus(secNext)) {
                        const long long t0 = sectionTimestamp(sec);
                        const long long t1 = sectionTimestamp(secNext);
                        bool sameInstant = (t0 == 0 || t1 == 0 ||
                                            std::llabs(t1 - t0) <= kSimultaneousSplitGapMs);
                        if (sameInstant && i > 0) {
                            float px = 0, py = 0, nx = 0, ny = 0;
                            if (firstStylusPos(g_iv.GetTouchSection(idx, i - 1), px, py) &&
                                firstStylusPos(secNext, nx, ny)) {
                                const float dx = nx - px, dy = ny - py;
                                if (dx * dx + dy * dy > kMaxSplitJumpSq) sameInstant = false;
                            }
                        }
                        if (sameInstant) {
                            dispatchSections(sec, i, secNext, i + 1);
                            ++i;
                            continue;
                        }
                    }
                }
                dispatchSections(sec, i);
            }
        } else if (g_iv.GetTouchInfoI) {
            dispatchSections(g_iv.GetTouchInfoI(idx), 0);
        }
        flushToScreen();
        break;
    }

    case kEvtPointerCancel: {
        const bool awaitClear = g_contactDown;
        g_contactDown = false;
        g_edges.reset();
        if (!g_initialized || !g_visible) break;
        g_shell.onPointerCancel(awaitClear);
        flushToScreen();
        break;
    }

    // Use single-pointer events only if InkView isn't sending EVT_MTSYNC.
    case kEvtPointerDown:
    case kEvtPointerMove:
    case kEvtPointerDrag:
    case kEvtPointerUp: {
        if (!g_initialized || !g_visible || g_seen_mtsync) break;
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
        g_contactDown = ps.active;
        g_shell.onPointerFrame({ps}, t);
        flushToScreen();
        break;
    }

    case kEvtKeyPress: {
        if (!g_initialized) break;
        g_shell.onKey(par1, t);
        flushToScreen();
        break;
    }

    case kEvtHide:
    case kEvtBackground:
    case kEvtExit: {
        g_contactDown = false;
        if (g_initialized && g_visible) {
            g_visible = false;
            g_edges.restore(g_iv);
            g_telemetry.penDown.report();
            g_presenter.report();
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
                 "handwrite=%d wait=%d edge_api=%d keyboard=%d\n",
                 caps.multiTouch, caps.touchSections, caps.pressure, caps.tilt,
                 caps.hardwareTimestampField, caps.handwriteUpdate, caps.waitUpdate,
                 caps.edgeGestureApi, caps.keyboardApi);
    g_iv.InkViewMain(mainHandler);
    g_edges.restore(g_iv);
    if (g_noteFont) g_iv.CloseFont(g_noteFont);
    releaseFramebuffer();
    return 0;
}
