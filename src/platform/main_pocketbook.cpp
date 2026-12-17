#include "../app/shell.hpp"
#include "../notes/notes_workspace.hpp"
#include "inkview_bridge.hpp"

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

// Restore the notification-bar and home swipes when InkCanvas no longer needs them.
class EdgeGestureGuard {
public:
    static constexpr int kDisabled = 0;
    static constexpr int kEnabledVisible = 3;

    void capture(const InkViewAPI& iv) {
        if (!iv.GetGestureFlags) return;
        for (int area = 0; area < 2; ++area) {
            if (savedFlags_[area] < 0) {
                int f = iv.GetGestureFlags(area, kEnabledVisible);
                // Restore usable defaults if the last session left swipes disabled.
                savedFlags_[area] = (f > 0) ? f : (area == 0 ? kEnabledVisible : 1);
            }
        }
    }

    void requestBlocked(bool block) {
        wanted_ = block;
        dirty_ = true;
    }

    void apply(const InkViewAPI& iv, bool isVisible) {
        if (!dirty_ || !isVisible) return;
        dirty_ = false;
        setBlocked(iv, wanted_);
    }

    void reapply(const InkViewAPI& iv) {
        capture(iv);
        dirty_ = false;
        applied_ = false;
        setBlocked(iv, wanted_);
    }

    void setBlocked(const InkViewAPI& iv, bool block) {
        if (!iv.SetGestureState) {
            blocked_ = block;
            return;
        }
        capture(iv);
        if (applied_ && blocked_ == block) return;
        blocked_ = block;
        applied_ = true;
        for (int area = 0; area < 2; ++area) {
            if (savedFlags_[area] < 0) continue;
            int desired = block ? kDisabled : savedFlags_[area];
            iv.SetGestureState(area, desired);
        }
    }

    void restore(const InkViewAPI& iv) {
        if (!iv.SetGestureState) return;
        for (int area = 0; area < 2; ++area) {
            if (savedFlags_[area] < 0) continue;
            iv.SetGestureState(area, savedFlags_[area]);
            savedFlags_[area] = -1;
        }
        blocked_ = false;
        applied_ = false;
        dirty_ = false;
    }

    bool isBlocked() const { return blocked_; }
    int savedFlag(int area) const { return (area >= 0 && area < 2) ? savedFlags_[area] : -1; }

private:
    int savedFlags_[2] = {-1, -1};
    bool blocked_ = false;
    bool applied_ = false;
    bool wanted_ = false;
    bool dirty_ = false;
};

EdgeGestureGuard g_edges;

char promptBuffer[512]{};
TextPromptRequest pendingPrompt;
bool promptQueued = false;
void* noteFont = nullptr;

void flushToScreen();

void onKeyboardDone(char* text) {
    g_shell.onTextInput(pendingPrompt.prompt_id, text ? std::string(text) : std::string{}, text != nullptr);
    flushToScreen();
    g_edges.apply(g_iv, visible);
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

void flushToScreen() {
    if (promptQueued && g_shell.idle()) {
        promptQueued = false;
        flushToScreen();
        int maxLen = std::clamp(pendingPrompt.max_len, 16, int(sizeof(promptBuffer) - 1));
        g_iv.OpenKeyboard(pendingPrompt.title.c_str(), promptBuffer, maxLen, 0, onKeyboardDone);
        return;
    }
    RefreshRequest req = g_shell.consumeRefresh();
    if (req.kind == RefreshKind::None || req.rect.empty())
        return;
    const Surface8* surf = g_shell.surface();
    if (!surf || !g_iv.GetTaskFramebuffer || !g_iv.GetCurrentTask)
        return;

    IvCanvas* fb = acquireFramebuffer();
    if (!fb || !fb->addr)
        return;

    RectI r = req.rect.clipped(fb->width, fb->height);
    if (r.empty())
        return;

    surf->blitToFramebuffer(fb->addr, fb->width, fb->height, fb->scanline, fb->depth, r);

    const auto& labels = g_shell.nativeLabels();
    if (noteFont && !labels.empty()) {
        const auto* oldFont = g_iv.GetFont();
        for (const auto& label : labels) {
            auto box = label.rect;
            g_iv.SetFont(noteFont, label.selected ? 0xffffff : 0);
            // InkView ALIGN_CENTER | VALIGN_MIDDLE | DOTS
            g_iv.DrawTextRect(box.x0, box.y0, box.width(), box.height(), label.title.c_str(), 2 | 32 | 512);
        }
        if (oldFont)
            g_iv.SetFont(oldFont, 0);
    }

    switch (req.kind) {
    case RefreshKind::Handwrite:
        g_iv.updateHandwrite(r.x0, r.y0, r.width(), r.height());
        break;
    case RefreshKind::Fast:
        g_iv.updateFast(r.x0, r.y0, r.width(), r.height());
        break;
    case RefreshKind::Partial:
        g_iv.updatePartial(r.x0, r.y0, r.width(), r.height());
        break;
    case RefreshKind::Full:
        g_iv.updateFull();
        break;
    default:
        break;
    }
}

void onTimerTick() {
    if (!g_initialized)
        return;
    if (visible) {
        g_shell.onTick(nowMs());
        flushToScreen();
        g_edges.apply(g_iv, visible);
    }
    if (g_iv.SetWeakTimer) {
        g_iv.SetWeakTimer("InkCanvasTick", onTimerTick, 80);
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

void syncScreenSize() {
    if (!g_iv.GetTaskFramebuffer || !g_iv.GetCurrentTask)
        return;
    IvCanvas* fb = acquireFramebuffer();
    const Surface8* surf = g_shell.surface();
    if (fb && fb->width > 0 && fb->height > 0 &&
        (!surf || fb->width != surf->width || fb->height != surf->height)) {
        sizeLabelFont(fb->width, fb->height);
        g_shell.resize(fb->width, fb->height);
    }
}

int mainHandler(int type, int par1, int par2) {
    int64_t t = nowMs();

    switch (type) {
    case kEvtInit: {
        g_iv.OpenScreen();
        if (g_iv.SetPanelType)
            g_iv.SetPanelType(0);

        g_shell.host.presentImmediate = flushToScreen;
        g_shell.host.requestExit = []() {
            if (g_iv.CloseApp)
                g_iv.CloseApp();
        };
        g_shell.host.setSystemEdgesBlocked = [](bool blocked) {
            g_edges.requestBlocked(blocked);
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
        g_edges.capture(g_iv);
        const char* env_dir = std::getenv("INKCANVAS_DATA_DIR");
        std::string data_dir = (env_dir && env_dir[0]) ? std::string(env_dir) : "/mnt/ext1/InkCanvas";

        g_shell.setWorkspace(std::make_unique<NotesWorkspace>());
        sizeLabelFont(w, h);
        g_shell.init(w, h, data_dir);
        g_initialized = true;
        flushToScreen();
        g_edges.apply(g_iv, visible);

        for (int area = 0; area < 2; ++area)
            std::fprintf(stderr, "InkCanvas: %s gesture flags %d -> %d (-1 if unavailable)\n",
                         area ? "bottom" : "top", g_edges.savedFlag(area),
                         g_edges.savedFlag(area) < 0 ? -1 : g_iv.GetGestureFlags(area, EdgeGestureGuard::kEnabledVisible));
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
    case kEvtRepaint:
    case kEvtOrientation: {
        if (!g_initialized || (!visible && type != kEvtShow))
            break;
        visible = true;
        g_edges.reapply(g_iv);
        releaseFramebuffer();
        syncScreenSize();
        g_shell.rebuildFull(RefreshKind::Full);
        flushToScreen();
        break;
    }

    case kEvtControlPanelAboutToOpen:
        return (g_initialized && visible && (g_edges.isBlocked() || g_shell.activeStylus())) ? 1 : 0;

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
                    bool extraDigitizer = static_cast<InputDevKind>(p.devtype) == InputDevKind::Digitizer &&
                                          (slot >= kMtSectionLen || sectionIndex > 0);
                    PointerSource source = extraDigitizer ? PointerSource::InkViewExtra
                                          : PointerSource::InkViewMt;
                    if (sectionIndex == 0 && slot < kMtSectionLen)
                        source = PointerSource::InkViewMt;
                    int64_t receiveUs = nowUs();
                    int64_t hardwareUs = p.timems > 0 ? p.timems * 1000LL : 0;
                    frame.push_back({slot, true, float(p.x), float(p.y), p.pressure, p.tilt_x, p.tilt_y,
                                     static_cast<InputDevKind>(p.devtype), p.tools, t,
                                     hardwareUs, receiveUs, source});
                }
            }
            normalizePointerFrame(frame, nowUs());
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

    // Use single-pointer events only if InkView isn't sending EVT_MTSYNC.
    case kEvtPointerDown:
    case kEvtPointerMove:
    case kEvtPointerDrag:
    case kEvtPointerUp:
    case kEvtPointerCancel: {
        if (!g_initialized || !visible || g_seen_mtsync)
            break;
        PointerSample ps;
        ps.slot = 0;
        ps.active = (type != kEvtPointerUp && type != kEvtPointerCancel);
        ps.x = static_cast<float>(par1);
        ps.y = static_cast<float>(par2);
        ps.pressure = 0;
        ps.dev = InputDevKind::Unknown;
        ps.time_ms = t;
        ps.hardware_time_us = 0;
        ps.monotonic_time_us = nowUs();
        ps.source = PointerSource::InkViewSinglePointer;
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
    case kEvtExit: {
        if (g_initialized) {
            visible = false;
            g_penDown.report();
            g_edges.restore(g_iv);
            g_shell.suspend();
            releaseFramebuffer();
        }
        break;
    }

    default:
        break;
    }
    g_edges.apply(g_iv, visible);

    // Let InkView handle edge swipes unless the stylus or a workspace mode owns them.
    if (visible && (g_edges.isBlocked() || g_shell.activeStylus()) &&
        (type == kEvtMtSync || type == kEvtPointerDown || type == kEvtPointerUp ||
         type == kEvtPointerMove || type == kEvtPointerDrag || type == kEvtPointerCancel))
        return 1;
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
