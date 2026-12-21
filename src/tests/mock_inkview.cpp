#include <chrono>
// Stand-in for the reader's libinkview.so in the ARM QEMU test.
#include "../gfx/geometry.hpp"
#include "../platform/inkview_bridge.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <vector>

using namespace inkcanvas;

static constexpr int kW = 1404;
static constexpr int kH = 1872;
static constexpr int stride = 1408;
static std::vector<uint8_t> g_fb_mem;
static IvCanvas g_fb{};
static int g_handwrite_calls = 0;
static int g_fast_calls = 0;
static int g_async_a2_calls = 0;
static int g_partial_calls = 0;
static int g_pending_events = 0;
static bool panelBusy = false;
static long long g_a2_pixels = 0;
static int g_full_calls = 0;
static int edgeFlags[2] = {1, 3};
static int edgeSetCalls = 0;
static int attachments = 0;
static int keyboardCalls = 0;

// Like libinkview: DynamicUpdateA2 enters A2 mode and any other update leaves it.
static bool g_inA2 = false;
static RectI g_a2_damage;
static IvTimerProc g_timer = nullptr;

static IvPointer g_mt_frame[kMtSectionLen]{};
static bool g_batchedDown = false;

extern "C" {

void OpenScreen() {
    g_fb_mem.assign(stride * kH, 255);
    g_fb.width = kW;
    g_fb.height = kH;
    g_fb.scanline = stride;
    g_fb.depth = 8;
    g_fb.addr = g_fb_mem.data();
}

void CloseApp() {}
int ScreenWidth() { return kW; }
int ScreenHeight() { return kH; }
int GetCurrentTask() { return 1; }
IvCanvas* GetTaskFramebuffer(int) { ++attachments; return &g_fb; }
void ReleaseTaskFramebuffer(IvCanvas*) { if (attachments > 0) --attachments; }

void PartialUpdateHandwrite(int, int, int, int) { ++g_handwrite_calls; g_inA2 = false; }
void DynamicUpdateA2(int x, int y, int w, int h) {
    ++g_fast_calls;
    g_inA2 = true;
    g_a2_damage.include({x, y, x+w, y+h});
}
void DynamicUpdateBW(int, int, int, int) { ++g_fast_calls; g_inA2 = false; }
void DynamicUpdate(int, int, int, int) { ++g_fast_calls; g_inA2 = false; }
static int missingX = -1, missingY = -1;
static bool restoredPixel = false;
static int pageRepairs = 0;
void PartialUpdate(int x, int y, int w, int h) {
    ++g_partial_calls;
    if (x == 0 && y == 0 && w == kW && h == kH) ++pageRepairs;
    g_inA2 = false;
    if (!g_a2_damage.empty()) {
        assert(x <= g_a2_damage.x0 && y <= g_a2_damage.y0 &&
               x+w >= g_a2_damage.x1 && y+h >= g_a2_damage.y1);
        g_a2_damage = {};
    }
    if (missingX >= x && missingX < x+w && missingY >= y && missingY < y+h)
        restoredPixel = g_fb_mem[missingY*stride+missingX] == 0;
}
void FullUpdate() { ++g_full_calls; g_inA2 = false; g_a2_damage = {}; }
void UpdateEx(int x, int y, int width, int height, int flags) {
    if (flags == (1 << 24)) {
        ++g_handwrite_calls;
        g_inA2 = false;
        return;
    }
    assert(flags == (g_inA2 ? 4 : 6));
    DynamicUpdateA2(x, y, width, height);
    ++g_async_a2_calls;
    g_a2_pixels += static_cast<long long>(width) * height;
}
void ExitUpdateA2() { if (g_inA2) FullUpdate(); }
int IsInA2Update() { return g_inA2; }
int IsUpdateInProcess() { return panelBusy; }
int PendingHwEventsCount() { return g_pending_events; }

unsigned int GetTouchContainerLength(unsigned int) { return g_batchedDown ? 2 : 1; }
IvPointer* GetTouchSection(unsigned int, unsigned int section) {
    if (g_batchedDown && section == 1) {
        // Pen-down ink, then possibly the held-back badge erase, before the rest of the batch.
        assert(g_handwrite_calls >= 1);
        assert(g_fb_mem[400 * stride + 300] < 50);
    }
    return g_mt_frame;
}
IvPointer* GetTouchInfoI(unsigned int) { return g_mt_frame; }
void SetWeakTimer(const char*, IvTimerProc proc, int) { g_timer = proc; }
void SetPanelType(int) {}
static int notifications = 0, homes = 0;
void OpenControlPanel(IvControlPanel*) { ++notifications; }
void OpenMainMenu() { ++homes; }
int iv_global_gesture_get_current_flags(int area, int) { return (area >= 0 && area < 2) ? edgeFlags[area] : 0; }
void iv_global_gesture_set_state(int area, int flags) {
    if (area >= 0 && area < 2) {
        edgeFlags[area] = flags;
        ++edgeSetCalls;
    }
}
void OpenKeyboard(const char*, char* buf, int maxlen, int, void (*h)(char*)) {
    ++keyboardCalls;
    if (buf && maxlen > 16) std::snprintf(buf, size_t(maxlen), "Revision");
    if (h) h(buf);
}

void InkViewMain(IvHandler handler) {
    assert(handler != nullptr);
    handler(kEvtInit, 0, 0);
    assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
    handler(kEvtShow, 0, 0);
    assert(g_full_calls == 1 && g_partial_calls == 0);
    handler(kEvtRepaint, 0, 0);
    assert(g_full_calls == 1 && g_partial_calls == 0);
    g_fb_mem[42 * stride + 50] ^= 255;
    handler(kEvtRepaint, 0, 0);
    assert(g_full_calls == 1 && g_partial_calls == 1);
    assert(g_fb_mem[42 * stride + 50] == 255);
    auto tapHome = [&](int x, int y) {
        handler(kEvtPointerDown, x, y);
        handler(kEvtPointerUp, x, y);
    };
    // The controller can still be reading the shared buffer when the next
    // menu opens. Never replace that frame with an intermediate menu.
    const auto welcome = g_fb_mem;
    const int beforeHome = g_partial_calls;
    panelBusy = true;
    tapHome(702, 687);
    tapHome(780, 84);
    handler(kEvtRepaint, 0, 0);
    assert(g_fb_mem == welcome && g_partial_calls == beforeHome);
    panelBusy = false;
    g_timer();
    assert(g_fb_mem != welcome && g_partial_calls == beforeHome + 1);
    const auto canvasFrame = g_fb_mem;
    tapHome(kW - 57, 309);
    const auto brushFrame = g_fb_mem;
    assert(brushFrame != canvasFrame);
    const int beforeSwitch = g_partial_calls;
    panelBusy = true;
    tapHome(kW - 57, 1362);
    tapHome(kW - 57, 1362);
    assert(g_fb_mem == brushFrame && g_partial_calls == beforeSwitch);
    panelBusy = false;
    g_timer();
    assert(g_fb_mem == canvasFrame && g_partial_calls == beforeSwitch + 1);
    usleep(1100000);
    g_timer();
    assert(g_fb_mem == canvasFrame && g_partial_calls == beforeSwitch + 1 && g_full_calls == 1);
    std::puts("[QEMU-ARM PASS] Busy menu transitions preserve the shared frame and present only the latest view");
    assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 0);

    // A reset may arrive as a non-empty inactive single-pointer frame.  A
    // continued contact after cancellation must be ignored, then a later
    // pointer-down must start a fresh stroke.
    assert(handler(kEvtPointerDown, 260, 260) == 0);
    assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 0);
    assert(handler(kEvtPointerMove, 300, 300) == 0);
    assert(handler(kEvtPointerUp, 300, 300) == 0);
    assert(handler(kEvtPointerDown, 320, 320) == 0);
    assert(handler(kEvtPointerUp, 320, 320) == 0);

    auto swipe = [&](int startY, int endY, bool notification) {
        const int panelsBefore = notifications, homesBefore = homes;
        const auto before = g_fb_mem;
        assert(!g_inA2);
        g_mt_frame[0].active = true;
        g_mt_frame[0].x = kW - 55;
        g_mt_frame[0].y = startY;
        g_mt_frame[0].devtype = 1;
        g_mt_frame[0].tools = 0;
        assert(handler(kEvtMtSync, 0, 0) == 0);
        assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
        g_mt_frame[0].y = endY;
        assert(handler(kEvtMtSync, 0, 0) == 0);
        g_mt_frame[0] = {};
        assert(handler(kEvtMtSync, 0, 0) == 0);
        assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
        assert(notifications == panelsBefore + notification && homes == homesBefore + !notification);
        assert(g_fb_mem == before);
        if (notification) {
            assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 0);
            assert(handler(kEvtPointerCancel, 0, 0) == 0);
        }
    };

    // System swipes pass through with the toolbar closed or open, even with finger drawing enabled.
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);
    handler(kEvtKeyPress, 23, 0);

    // Pen contacts at either edge keep both reader system gestures disabled.
    for (int y : {2, kH - 2}) {
        const int before = notifications + homes;
        g_mt_frame[0].active = true;
        g_mt_frame[0].x = kW - 55;
        g_mt_frame[0].y = y;
        g_mt_frame[0].devtype = 2;
        g_mt_frame[0].tools = 0x1;
        g_mt_frame[0].pressure = 2200;
        assert(handler(kEvtMtSync, 0, 0) == 0);
        assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
        g_mt_frame[0].y = y == 2 ? 200 : kH - 200;
        assert(handler(kEvtMtSync, 0, 0) == 0);
        assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
        std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
        assert(handler(kEvtMtSync, 0, 0) == 0);
        assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
        assert(notifications + homes == before);
        usleep(250 * 1000);
    }
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);
    handler(kEvtKeyPress, 23, 0);

    // Draw with the stylus while a palm rests on the screen.
    for (int i = 0; i < 12; ++i) {
        std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
        g_mt_frame[0].active = true;
        g_mt_frame[0].x = 300 + i * 25;
        g_mt_frame[0].y = 400 + i * 10;
        g_mt_frame[0].pressure = 2200;
        g_mt_frame[0].tilt_x = 1200 + i * 10;
        g_mt_frame[0].tilt_y = -800 + i * 20;
        g_mt_frame[0].devtype = 2;
        g_mt_frame[0].tools = 0x1;
        g_mt_frame[0].timems = 1000 + i * 16;

        g_mt_frame[1].active = true;
        g_mt_frame[1].x = 900;
        g_mt_frame[1].y = 1100;
        g_mt_frame[1].devtype = 1;
        g_mt_frame[1].timems = 1000 + i * 16;

        g_mt_frame[2].active = i == 0;
        g_mt_frame[2].x = 1200;
        g_mt_frame[2].y = 1400;
        g_mt_frame[2].pressure = 1800;
        g_mt_frame[2].tilt_x = 300;
        g_mt_frame[2].tilt_y = -300;
        g_mt_frame[2].devtype = 2;
        g_mt_frame[2].tools = 0x1;
        g_mt_frame[2].timems = 1000 + i * 16;

        g_batchedDown = i == 0;
        assert(handler(kEvtMtSync, 0, 0) == 0);
        g_batchedDown = false;
        // A system panel request must not interrupt a pen stroke.
        if (i == 6) {
            assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 1);
            std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
            assert(handler(kEvtMtSync, 0, 0) == 0);
        }
    }
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    handler(kEvtMtSync, 0, 0);

    assert(g_handwrite_calls >= 8);
    int ink_pixels = 0, palm_ink = 0;
    for (int y = 390; y < 530; ++y)
        for (int x = 290; x < 600; ++x)
            if (g_fb_mem[y * stride + x] < 50) ++ink_pixels;
    for (int y = 1080; y < 1120; ++y)
        for (int x = 880; x < 920; ++x)
            if (g_fb_mem[y * stride + x] < 50) ++palm_ink;
    assert(ink_pixels > 50 && palm_ink == 0);

    // Simulate a missed panel transition. The task framebuffer still holds
    // black ink, so only a new update covering this pixel can restore it.
    for (int y = 475; y < 515 && missingX < 0; ++y)
        for (int x = 480; x < 580; ++x)
            if (g_fb_mem[y*stride+x] == 0) { missingX = x; missingY = y; break; }
    assert(missingX >= 0);
    for (int x : {610, 645}) {
        auto& next = g_mt_frame[0];
        next.active = true;
        next.x = x;
        next.y = 540;
        next.devtype = 2;
        next.tools = 1;
        next.pressure = 2000;
        handler(kEvtMtSync, 0, 0);
    }
    g_mt_frame[0] = {};
    handler(kEvtMtSync, 0, 0);
    assert(!restoredPixel);
    usleep(240000);
    g_timer();
    assert(restoredPixel);
    std::puts("[QEMU-ARM PASS] Earlier black ink refreshed after a second stroke");

    // Tap the tool button on the right edge.
    int updatesBeforeTap = g_fast_calls + g_partial_calls;
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    g_mt_frame[0].active = true;
    g_mt_frame[0].x = kW - 54;
    g_mt_frame[0].y = kH * 86 / 100;
    g_mt_frame[0].devtype = 2;
    g_mt_frame[0].tools = 0x1;
    g_mt_frame[0].timems = 2000;
    handler(kEvtMtSync, 0, 0);
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    handler(kEvtMtSync, 0, 0);
    assert(g_fast_calls + g_partial_calls > updatesBeforeTap && !g_inA2);

    // Undo and redo with the hardware keys.
    handler(kEvtKeyPress, 24, 0);
    handler(kEvtKeyPress, 25, 0);

    // Home and resume with the toolbar open, through both event pairs.
    handler(kEvtHide, 0, 0);
    assert(attachments == 0);
    handler(kEvtShow, 0, 0);
    handler(kEvtRepaint, 0, 0);
    handler(kEvtBackground, 0, 0);
    assert(attachments == 0);
    handler(kEvtForeground, 0, 0);
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);

    handler(kEvtKeyPress, 23, 0);
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);

    auto finger = [&](int slot, int x, int y) {
        g_mt_frame[slot].active = true;
        g_mt_frame[slot].x = x;
        g_mt_frame[slot].y = y;
        g_mt_frame[slot].devtype = 1;
        g_mt_frame[slot].tools = 0;
    };
    auto lift = [&]() {
        std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
        assert(handler(kEvtMtSync, 0, 0) == 0);
    };

    // Open and close the brush and settings panels from the toolbar, swiping after each tap.
    handler(kEvtKeyPress, 23, 0);
    const int penSlotY = 309, gearSlotY = 1362;
    usleep(250 * 1000); // Finger taps are ignored for 220 ms after the pen lifts.
    for (int y : {penSlotY, penSlotY, gearSlotY, gearSlotY}) {
        int updates = g_fast_calls + g_partial_calls;
        finger(0, kW - 57, y);
        assert(handler(kEvtMtSync, 0, 0) == 0);
        lift();
        assert(g_fast_calls + g_partial_calls > updates);
        swipe(2, 200, true);
        swipe(kH - 2, kH - 200, false);
    }
    // Select pencil, retrace the same line and let the display settle.
    finger(0, kW - 57, penSlotY);
    handler(kEvtMtSync, 0, 0);
    lift();
    finger(0, 535, 810);
    handler(kEvtMtSync, 0, 0);
    lift();
    const int beforePencil = g_partial_calls;
    const int beforeInk = g_handwrite_calls;
    for (int x : {400, 550, 700, 550, 400}) {
        auto& pen = g_mt_frame[0];
        pen.active = true;
        pen.devtype = 2;
        pen.tools = 1;
        pen.pressure = 3000;
        pen.x = x;
        pen.y = 250;
        usleep(10000);
        handler(kEvtMtSync, 0, 0);
        assert(g_partial_calls == beforePencil && !g_inA2);
    }
    assert(g_handwrite_calls > beforeInk);
    // Inspect the old pen button and brush controls before lift, while DU is active.
    for (int y : {penSlotY, 810}) {
        int begin = y == penSlotY ? kW - 80 : 380;
        int end = y == penSlotY ? kW - 30 : 890;
        for (int x = begin; x < end; ++x)
            assert(g_fb_mem[y * stride + x] == 255);
    }
    lift();
    int afterLift = g_partial_calls;
    usleep(500000);
    g_fb.addr = nullptr;
    g_timer();
    assert(g_partial_calls == afterLift);
    g_fb.addr = g_fb_mem.data();
    g_timer();
    assert(g_partial_calls > afterLift);
    int gray = 0;
    for (int x = 405; x < 695; ++x) {
        auto value = g_fb_mem[250 * stride + x];
        gray += value > 0 && value < 255;
    }
    assert(gray > 0);
    std::printf("[QEMU-ARM PASS] Pencil retrace, no grayscale calls during motion, %d gray pixels after idle\n", gray);

    // Two-finger pan must use nonblocking A2 for entry and subsequent frames.
    const int asyncBeforePan = g_async_a2_calls;
    const int fastBeforePan = g_fast_calls;
    for (int i = 0; i < 8; ++i) {
        finger(0, 500 + i * 20, 900);
        finger(1, 800 + i * 20, 900);
        assert(handler(kEvtMtSync, 0, 0) == 0);
        if (i == 3) {
            g_pending_events = 5;
            usleep(30 * 1000);
        }
        if (i == 4) {
            assert(g_async_a2_calls == asyncBeforePan + 1);
            g_pending_events = 0;
            panelBusy = true;
        }
        if (i == 5) {
            assert(g_async_a2_calls == asyncBeforePan + 1);
            panelBusy = false;
        }
    }
    assert(g_async_a2_calls >= asyncBeforePan + 2 && g_inA2);
    assert(g_fast_calls - fastBeforePan == g_async_a2_calls - asyncBeforePan);
    assert(g_a2_pixels < static_cast<long long>(kW) * kH * g_async_a2_calls);
    std::printf("[QEMU-ARM PASS] Pan preview area %lld of %lld pixels\n", g_a2_pixels,
                static_cast<long long>(kW) * kH * g_async_a2_calls);
    const int partialBeforeLift = g_partial_calls;
    lift();
    assert(g_partial_calls > partialBeforeLift && !g_inA2);
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);

    // A palm can start a pan just before the pen arrives. The old view must
    // settle while the pen and palm are both still on the screen.
    for (int i = 0; i < 5; ++i) {
        finger(0, 500 + i * 25, 900);
        finger(1, 800 + i * 25, 900);
        handler(kEvtMtSync, 0, 0);
    }
    assert(g_inA2 && !g_a2_damage.empty());
    const int partialBeforePen = g_partial_calls;
    g_mt_frame[0] = {true, 400, 1200, 3000, 0, 0, 2, 1, 0};
    handler(kEvtMtSync, 0, 0);
    assert(g_partial_calls > partialBeforePen && !g_inA2 && g_a2_damage.empty());
    lift();
    usleep(250 * 1000);

    // Hold the tool button, drag it to the left edge, then swipe.
    if (g_timer) {
        int x = kW - 54, y = kH * 86 / 100;
        finger(0, x, y);
        assert(handler(kEvtMtSync, 0, 0) == 0);
        usleep(500 * 1000);
        g_timer();
        int duBeforeDrag = g_handwrite_calls;
        auto dragStart = std::chrono::steady_clock::now();
        // The button moves with DU frames, at most one per 40 ms, and never enters A2.
        for (int i = 1; i <= 10; ++i) {
            finger(0, x - i * 120, y - i * 30);
            assert(handler(kEvtMtSync, 0, 0) == 0);
            assert(!g_inA2);
        }
        int burst = g_handwrite_calls - duBeforeDrag;
        long dragMs = long(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - dragStart).count());
        assert(burst <= 1 + dragMs / 40);
        for (int i = 1; i <= 3; ++i) {
            usleep(45 * 1000);
            finger(0, x - 1200 - i * 10, y - 300);
            assert(handler(kEvtMtSync, 0, 0) == 0);
        }
        assert(g_handwrite_calls - duBeforeDrag >= burst + 3);
        int partialBeforeDrop = g_partial_calls;
        lift();
        assert(g_partial_calls > partialBeforeDrop);
        swipe(2, 200, true);
        swipe(kH - 2, kH - 200, false);
    }

    // A lost waveform can leave a patch blank even after all regional
    // repairs have completed. Simulate panel loss without changing RAM.
    handler(kEvtRepaint, 0, 0);
    usleep(300000);
    g_timer();
    restoredPixel = false;
    missingX = -1;
    for (int y = 200; y < kH - 200 && missingX < 0; ++y)
        for (int x = 200; x < kW - 200; ++x)
            if (g_fb_mem[y*stride+x] == 0) { missingX = x; missingY = y; break; }
    assert(missingX >= 0);
    const int pages = pageRepairs;
    usleep(1100000);
    g_pending_events = 2;
    g_timer();
    assert(pageRepairs == pages);
    g_pending_events = 0;
    g_timer();
    assert(pageRepairs == pages + 1 && restoredPixel);
    usleep(1100000);
    g_timer();
    assert(pageRepairs == pages + 1);
    std::puts("[QEMU-ARM PASS] Idle replay covers off-stroke loss once and defers to input");
    assert(g_full_calls == 1);
    handler(kEvtExit, 0, 0);
    assert(attachments == 0 && edgeFlags[0] == 1 && edgeFlags[1] == 3 && edgeSetCalls > 0);

    std::printf("[QEMU-ARM PASS] V2 handwrite=%d fast=%d full=%d ink_px=%d palm_px=%d\n",
                g_handwrite_calls, g_fast_calls, g_full_calls, ink_pixels, palm_ink);
}

} // extern "C"
