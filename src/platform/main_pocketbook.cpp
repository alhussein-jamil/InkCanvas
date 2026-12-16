#include "../core/app.hpp"
#include "inkview_bridge.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using namespace inkcanvas;

InkViewAPI g_iv;
InkCanvasApp g_app;
bool g_initialized = false;
bool g_seen_mtsync = false;
IvCanvas *framebuffer = nullptr;
bool visible = false;

// InkView handles system swipes before dispatching pointer events to the app.
// Save each edge separately. They can have different indicator settings.
constexpr int disabled = 0;
constexpr int enabledVisible = 3;
int savedEdgeFlags[2] = {-1, -1};

void claimEdges() {
    if (!g_iv.GetGestureFlags || !g_iv.SetGestureState)
        return;
    for (int area = 0; area < 2; ++area) {
        int flags = g_iv.GetGestureFlags(area, enabledVisible);
        if (savedEdgeFlags[area] < 0)
            savedEdgeFlags[area] = flags;
        if (flags != disabled)
            g_iv.SetGestureState(area, disabled);
    }
}

void releaseEdges() {
    for (int area = 0; area < 2; ++area) {
        if (savedEdgeFlags[area] < 0)
            continue;
        g_iv.SetGestureState(area, savedEdgeFlags[area]);
        savedEdgeFlags[area] = -1;
    }
}

char titleBuffer[512]{};
bool editingLabel = false;
bool titleRequested = false;
void *noteFont = nullptr;

void flushToScreen();
void titleEntered(char *text) {
    if (editingLabel)
        g_app.setLabel(text ? text : "");
    else if (text && *text)
        g_app.setTitle(text);
    else
        g_app.rebuildFull();
    flushToScreen();
}

IvCanvas *acquireFramebuffer() {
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

void flushToScreen() {
    if (titleRequested && g_app.idle()) {
        titleRequested = false;
        flushToScreen();
        g_iv.OpenKeyboard(editingLabel ? "Canvas text" : "Note title", titleBuffer, editingLabel ? 120 : 48, 0, titleEntered);
        return;
    }
    RefreshRequest req = g_app.consumeRefresh();
    if (req.kind == RefreshKind::None || req.rect.empty())
        return;
    if (!g_iv.GetTaskFramebuffer || !g_iv.GetCurrentTask)
        return;

    IvCanvas *fb = acquireFramebuffer();
    if (!fb || !fb->addr)
        return;

    RectI r = req.rect.clipped(fb->width, fb->height);
    if (r.empty())
        return;

    g_app.surface.blitToFramebuffer(fb->addr, fb->width, fb->height, fb->scanline, fb->depth, r);

    if (noteFont && !g_app.ui.nativeLabels.empty()) {
        const auto *oldFont = g_iv.GetFont();
        for (const auto &label : g_app.ui.nativeLabels) {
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
        g_app.onTick(nowMs());
        flushToScreen();
    }
    if (g_iv.SetWeakTimer) {
        g_iv.SetWeakTimer("InkCanvasTick", onTimerTick, 80);
    }
}

void sizeLabelFont(int w, int h) {
    if (!g_iv.DefaultFont || !g_iv.OpenFont || !g_iv.CloseFont || !g_iv.SetFont || !g_iv.GetFont ||
        !g_iv.DrawTextRect) return;
    g_app.ui.layout.resize(w,h);
    if (noteFont) g_iv.CloseFont(noteFont);
    noteFont = nullptr;
    if (auto *name = g_iv.DefaultFont(0))
        noteFont = g_iv.OpenFont(name, g_app.ui.layout.px(30), 1);
    g_app.ui.nativeText = noteFont != nullptr;
}

void syncScreenSize() {
    if (!g_iv.GetTaskFramebuffer || !g_iv.GetCurrentTask)
        return;
    IvCanvas *fb = acquireFramebuffer();
    if (fb && fb->width > 0 && fb->height > 0) {
        if (fb->width != g_app.surface.width || fb->height != g_app.surface.height) {
            sizeLabelFont(fb->width, fb->height);
            g_app.resize(fb->width, fb->height);
        }
    }
}

int mainHandler(int type, int par1, int par2) {
    int64_t t = nowMs();

    switch (type) {
    case kEvtInit: {
        g_iv.OpenScreen();
        if (g_iv.SetPanelType)
            g_iv.SetPanelType(0);
        g_app.presentLoading = flushToScreen;
        if (g_iv.OpenKeyboard) {
            g_app.requestTitle = [](const std::string &value) {
                std::snprintf(titleBuffer, sizeof(titleBuffer), "%s", value.c_str());
                editingLabel = false;
                titleRequested = true;
            };
            g_app.requestLabel = [](const std::string &value) {
                std::snprintf(titleBuffer, sizeof(titleBuffer), "%s", value.c_str());
                editingLabel = true;
                titleRequested = true;
            };
        }
        int w = g_iv.ScreenWidth ? g_iv.ScreenWidth() : 1404;
        int h = g_iv.ScreenHeight ? g_iv.ScreenHeight() : 1872;
        if (g_iv.GetTaskFramebuffer && g_iv.GetCurrentTask) {
            IvCanvas *fb = acquireFramebuffer();
            if (fb && fb->width > 0 && fb->height > 0) {
                w = fb->width;
                h = fb->height;
            }
        }

        g_app.on_exit_requested = []() {
            if (g_iv.CloseApp)
                g_iv.CloseApp();
        };
        visible = true;
        claimEdges();
        const char *env_dir = std::getenv("INKCANVAS_DATA_DIR");
        sizeLabelFont(w,h);
        g_app.init(w, h, (env_dir && env_dir[0]) ? std::string(env_dir) : "/mnt/ext1/InkCanvas");
        g_initialized = true;
        flushToScreen();
        for (int area = 0; area < 2; ++area)
            std::fprintf(stderr, "InkCanvas: %s gesture flags %d -> %d (-1 if unavailable)\n",
                         area ? "bottom" : "top", savedEdgeFlags[area],
                         savedEdgeFlags[area] < 0 ? -1 : g_iv.GetGestureFlags(area, enabledVisible));
        std::fprintf(stderr, "InkCanvas: initial frame ready (%dx%d)\n", w, h);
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
        claimEdges();
        releaseFramebuffer();
        syncScreenSize();
        g_app.rebuildFull(RefreshKind::Full);
        flushToScreen();
        break;
    }

    case kEvtControlPanelAboutToOpen:
        // Consume the panel request only while this task owns the display.
        return g_initialized && visible ? 1 : 0;

    case kEvtMtSync: {
        if (!g_initialized || !visible)
            break;
        static std::vector<PointerSample> frame;
        frame.reserve(kMtSectionLen);
        auto dispatch = [&](IvPointer *sec) {
            if (!sec)
                return;
            g_seen_mtsync = true;
            frame.clear();
            for (int slot = 0; slot < kMtSectionLen; ++slot) {
                const auto &p = sec[slot];
                if (p.active)
                    frame.push_back({slot, true, float(p.x), float(p.y), p.pressure, p.tilt_x, p.tilt_y,
                                     static_cast<InputDevKind>(p.devtype), p.tools, t});
            }
            g_app.onPointerFrame(frame, t);
        };
        unsigned idx = static_cast<unsigned>(par1);
        if (g_iv.GetTouchContainerLength && g_iv.GetTouchSection) {
            unsigned n = g_iv.GetTouchContainerLength(idx);
            for (unsigned i = 0; i < std::max(1u, n); ++i)
                dispatch(g_iv.GetTouchSection(idx, i));
        } else if (g_iv.GetTouchInfoI) {
            dispatch(g_iv.GetTouchInfoI(idx));
        }
        flushToScreen();
        break;
    }

    // Single-pointer fallback (only if EVT_MTSYNC is not firing)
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
        ps.pressure = 0; // No pressure metadata. Do not classify every finger as a pen.
        ps.dev = InputDevKind::Unknown;
        ps.time_ms = t;
        g_app.onPointerFrame({ps}, t);
        flushToScreen();
        break;
    }

    case kEvtKeyPress: {
        if (!g_initialized)
            break;
        g_app.onKey(par1, t);
        flushToScreen();
        break;
    }

    case kEvtHide:
    case kEvtExit: {
        if (g_initialized) {
            visible = false;
            releaseEdges();
            g_app.suspend();
            releaseFramebuffer();
        }
        break;
    }

    default:
        break;
    }

    if (visible && (type == kEvtMtSync || type == kEvtPointerDown || type == kEvtPointerUp ||
                    type == kEvtPointerMove || type == kEvtPointerDrag || type == kEvtPointerCancel))
        return 1;
    return 0;
}

} // namespace

int main() {
    // InkView can emit thousands of input warnings per session. Batch
    // writes to the USB storage log and explicitly flush startup diagnostics.
    static char diagnostics[16384];
    std::setvbuf(stderr, diagnostics, _IOFBF, sizeof(diagnostics));
    if (!g_iv.load()) {
        std::fprintf(stderr, "InkCanvas: failed to load libinkview.so (%s)\n", dlerror());
        return 1;
    }
    g_iv.InkViewMain(mainHandler);
    releaseEdges();
    if (noteFont)
        g_iv.CloseFont(noteFont);
    releaseFramebuffer();
    return 0;
}
