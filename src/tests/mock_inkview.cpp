// Mock ARMhf libinkview.so for end-to-end qemu-arm testing of build/InkCanvas.bin
#include "../platform/inkview_bridge.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <unistd.h>

using namespace inkcanvas;

static constexpr int kW = 1404;
static constexpr int stride = 1408;
static int attachments = 0;
static constexpr int kH = 1872;
static std::vector<uint8_t> g_fb_mem;
static IvCanvas g_fb{};
static int g_handwrite_calls = 0;
static int g_fast_calls = 0;
static int g_partial_calls = 0;
static int g_full_calls = 0;
static bool g_closed = false;
static int g_orient = 0;

static IvPointer g_mt_frame[kMtSectionLen]{};

extern "C" {

static int panel = -1, keyboardCalls = 0;
static int edgeFlags[] = {3, 1};
int iv_global_gesture_get_current_flags(int area, int flags) {
    assert((area == 0 || area == 1) && flags == 3);
    return edgeFlags[area];
}
void iv_global_gesture_set_state(int area, int flags) {
    assert(area == 0 || area == 1);
    edgeFlags[area] = flags;
}
void SetPanelType(int type) {
    panel = type;
}
void OpenKeyboard(const char *caption, char *text, int size, int, void (*done)(char *)) {
    if (std::strcmp(caption, "Canvas text") == 0) {
        assert(size == 120);
        ++keyboardCalls;
        std::strcpy(text, "x^2 + 2");
        done(text);
        return;
    }
    assert(size >= 20);
    std::strcpy(text, keyboardCalls++ ? "Revision" : "Lab notes");
    done(text);
}
void OpenScreen() {
    g_fb_mem.assign(stride * kH, 255);
    g_fb.width = kW;
    g_fb.height = kH;
    g_fb.scanline = stride;
    g_fb.depth = 8;
    g_fb.addr = g_fb_mem.data();
}

void CloseApp() {
    g_closed = true;
}
int ScreenWidth() {
    return kW;
}
int ScreenHeight() {
    return kH;
}
int GetOrientation() {
    return g_orient;
}
void SetOrientation(int n) {
    g_orient = n;
}
int GetCurrentTask() {
    return 1;
}
IvCanvas *GetTaskFramebuffer(int) {
    ++attachments;
    return &g_fb;
}
void ReleaseTaskFramebuffer(IvCanvas *) {
    assert(attachments > 0);
    --attachments;
}

void PartialUpdateHandwrite(int, int, int, int) {
    ++g_handwrite_calls;
}
void DynamicUpdateA2(int, int, int, int) {
    ++g_fast_calls;
}
void DynamicUpdateBW(int, int, int, int) {
    ++g_fast_calls;
}
void DynamicUpdate(int, int, int, int) {
    ++g_fast_calls;
}
void PartialUpdate(int, int, int, int) {
    ++g_partial_calls;
}
void FullUpdate() {
    ++g_full_calls;
}
void UpdateEx(int, int, int, int, int) {
    ++g_handwrite_calls;
}
void ExitUpdateA2() {
}

unsigned int GetTouchContainerLength(unsigned int) {
    return 1;
}
IvPointer *GetTouchSection(unsigned int, unsigned int) {
    return g_mt_frame;
}
IvPointer *GetTouchInfoI(unsigned int) {
    return g_mt_frame;
}
void SetHardTimer(const char *, IvTimerProc, int) {
}
void SetWeakTimer(const char *, IvTimerProc, int) {
}
int TouchScreenEnable(bool) {
    return 0;
}

void InkViewMain(IvHandler handler) {
    assert(handler != nullptr);
    handler(kEvtInit, 0, 0);
    assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
    edgeFlags[0] = 3;
    edgeFlags[1] = 1; // Firmware resets the edge when showing a task.
    handler(kEvtShow, 0, 0);
    assert(g_full_calls >= 1 && edgeFlags[0] == 0 && edgeFlags[1] == 0);
    handler(kEvtHide, 0, 0);
    assert(edgeFlags[0] == 3 && edgeFlags[1] == 1);
    handler(kEvtRepaint, 0, 0);
    assert(edgeFlags[0] == 3 && edgeFlags[1] == 1);
    edgeFlags[0] = 1;
    edgeFlags[1] = 3;
    handler(kEvtShow, 0, 0);
    assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);
    if (std::getenv("INKCANVAS_STARTUP_ONLY")) {
        handler(kEvtHide, 0, 0);
        handler(kEvtShow, 0, 0);
        handler(kEvtExit, 0, 0);
        assert(attachments == 0 && edgeFlags[0] == 1 && edgeFlags[1] == 3);
        std::puts("[QEMU-ARM PASS] Startup, hide, resume and exit");
        return;
    }

    // 1. Send hardware stylus stroke (slot 0 = TP_DIGITIZER) + simultaneous resting palm (slot 1 =
    // TP_CAPACITIVE)
    for (int i = 0; i < 12; ++i) {
        std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
        g_mt_frame[0].active = true;
        g_mt_frame[0].x = 300 + i * 25;
        g_mt_frame[0].y = 400 + i * 10;
        g_mt_frame[0].pressure = 2200;
        g_mt_frame[0].devtype = 2; // TP_DIGITIZER
        g_mt_frame[0].tools = 0x1; // INPUT_TOOL_PEN
        g_mt_frame[0].timems = 1000 + i * 16;

        g_mt_frame[1].active = true;
        g_mt_frame[1].x = 900;
        g_mt_frame[1].y = 1100;
        g_mt_frame[1].pressure = 0;
        g_mt_frame[1].devtype = 1; // TP_CAPACITIVE (wrist/palm)
        g_mt_frame[1].timems = 1000 + i * 16;

        handler(kEvtMtSync, 0, 0);
    }

    // Lift stylus
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    g_mt_frame[0].active = false;
    g_mt_frame[0].x = 575;
    g_mt_frame[0].y = 510;
    g_mt_frame[0].devtype = 2;
    g_mt_frame[0].tools = 0x1;
    g_mt_frame[0].timems = 1300;
    handler(kEvtMtSync, 0, 0);

    // 2. Verify PartialUpdateHandwrite was triggered and dark ink pixels exist along stroke
    assert(g_handwrite_calls >= 5);
    int ink_pixels = 0;
    for (int y = 390; y < 530; ++y) {
        for (int x = 290; x < 600; ++x) {
            if (g_fb_mem[y * stride + x] < 50)
                ++ink_pixels;
        }
    }
    assert(ink_pixels > 50);

    // 3. Verify palm area (900, 1100) has ZERO dark ink pixels (palm rejected!)
    int palm_ink = 0;
    for (int y = 1080; y < 1120; ++y) {
        for (int x = 880; x < 920; ++x) {
            if (g_fb_mem[y * stride + x] < 50)
                ++palm_ink;
        }
    }
    assert(palm_ink == 0);

    // Outside pen debounce, a hand splitting into two contacts used to
    // toggle the dock or change zoom before the next pen-down.
    usleep(220000);
    const auto beforePalm = g_fb_mem;
    for (int n : {1,0,2,0,2,3,0}) {
        std::memset(g_mt_frame,0,sizeof(g_mt_frame));
        for (int slot = 0; slot < (n == 3 ? 2 : n); ++slot) {
            g_mt_frame[slot].devtype = 1;
            g_mt_frame[slot].active = true;
            g_mt_frame[slot].x = 600 + slot * (n == 3 ? 350 : 100);
            g_mt_frame[slot].y = 1200;
        }
        handler(kEvtMtSync,0,0);
        assert(g_fb_mem == beforePalm);
    }
    std::puts("[QEMU-ARM PASS] Resting hand, split contacts and false pinch leave the framebuffer unchanged");

    // Reveal the tools and open the menu.
    int beforeMenu = g_fast_calls;
    auto fingerTap = [&](int x, int y) {
        std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
        g_mt_frame[0].devtype = 1;
        g_mt_frame[0].x = x;
        g_mt_frame[0].y = y;
        g_mt_frame[0].active = true;
        handler(kEvtMtSync, 0, 0);
        g_mt_frame[0].active = false;
        handler(kEvtMtSync, 0, 0);
    };
    fingerTap(702,1850);
    auto dock = g_fb_mem;
    fingerTap(1134,1831);
    assert(g_fb_mem[1150*stride+505] == 0); // Gestures selected.
    fingerTap(395,1170);
    assert(g_fb_mem[1150*stride+345] == 0); // Pen only selected.
    fingerTap(1134,1831);
    assert(g_fb_mem == dock);
    fingerTap(1134,1831);
    fingerTap(548,1170);
    assert(g_fb_mem[1150*stride+505] == 0);
    fingerTap(1134,1831);
    assert(g_fb_mem == dock);
    std::puts("[QEMU-ARM PASS] Finger toolbar, Settings and switching out of Pen only");
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    g_mt_frame[0].active = true;
    g_mt_frame[0].x = 1212;
    g_mt_frame[0].y = kH - 60;
    g_mt_frame[0].devtype = 2;
    g_mt_frame[0].timems = 2500;
    handler(kEvtMtSync, 0, 0);
    g_mt_frame[0].active = false;
    handler(kEvtMtSync, 0, 0);
    assert(g_fast_calls >= beforeMenu + 2);
    assert(g_fb_mem[1617 * stride + 587] == 0);
    // Dismiss menu, select Line, draw a preview and release.
    for (auto x : {1212, 444, 350}) {
        g_mt_frame[0].active = true;
        g_mt_frame[0].devtype = 2;
        g_mt_frame[0].x = x;
        g_mt_frame[0].y = x == 350 ? 800 : kH - 60;
        handler(kEvtMtSync, 0, 0);
        if (x == 350) {
            g_mt_frame[0].x = 700;
            handler(kEvtMtSync, 0, 0);
            assert(g_fast_calls >= 1);
            assert(g_fb_mem[800 * stride + 700] == 0);
            assert(g_fb_mem[800 * stride + 600] == 0);
        }
        g_mt_frame[0].active = false;
        handler(kEvtMtSync, 0, 0);
    }
    assert(g_fb_mem[800 * stride + 600] == 0);
    assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 1);
    assert(attachments == 1);

    assert(panel == 0);
    auto tap = [&](int x, int y) {
        g_mt_frame[0].x = x;
        g_mt_frame[0].y = y;
        g_mt_frame[0].active = true;
        handler(kEvtMtSync, 0, 0);
        g_mt_frame[0].active = false;
        handler(kEvtMtSync, 0, 0);
    };
    tap(1134, 1831);
    tap(694, 1170);  // Enable finger drawing after digitizer detection.
    tap(1014, 1170); // Brush eraser.
    tap(1134, 1831);
    tap(348, 1831);
    usleep(220000); // Wait for pen-lift palm rejection.
    g_mt_frame[0].devtype = 1;
    int beforeErase = g_handwrite_calls;
    tap(600, 800);
    assert(g_handwrite_calls == beforeErase + 1);
    auto inkAt = [&](int x) { return g_fb_mem[800 * stride + x] == 0; };
    assert(!inkAt(600) && inkAt(550) && inkAt(650));
    for (int sign : {-1, 1}) {
        for (int dx : {0, 42, 116}) {
            for (int slot = 0; slot < 2; ++slot) {
                auto &p = g_mt_frame[slot];
                p.active = true;
                p.devtype = 1;
                p.x = 600 + slot * 175 + sign * dx;
                p.y = (sign < 0 ? 50 : 1710) + slot * 15;
            }
            handler(kEvtMtSync, 0, 0);
        }
        g_mt_frame[1].active = false;
        handler(kEvtMtSync, 0, 0);
        g_mt_frame[0].active = false;
        handler(kEvtMtSync, 0, 0);
        assert(inkAt(600) == (sign < 0));
    }
    std::puts("[QEMU-ARM PASS] Finger brush erase, top undo and bottom redo on the framebuffer");
    g_mt_frame[0].devtype = 2;
    tap(1212, 1831);
    tap(587, 1647);
    tap(1212, 1831);
    tap(818, 1570);
    assert(keyboardCalls == 2);
    tap(704, 1831);
    tap(523, 1688);
    assert(keyboardCalls == 3);
    tap(430,360);
    tap(1176, 1831);
    auto dark = [&](int x, int y, int w, int h) {
        int n = 0;
        for (int j = y; j < y+h; ++j)
            for (int i = x; i < x+w; ++i)
                n += g_fb_mem[j*stride+i] < 60;
        return n;
    };
    assert(dark(330,320,200,80) > 80);
    tap(704, 1831);
    tap(702, 1688);
    tap(702, 1728);
    tap(1176, 1831);
    assert(dark(649,808,106,128) > 150);
    tap(877, 1831);
    assert(dark(649,808,106,128) == 0);
    tap(958, 1831);
    assert(dark(649,808,106,128) > 150);
    std::puts("[QEMU-ARM PASS] Native label keyboard, image import, placement, undo and redo");
    // Trigger clean hide + exit (auto-save)
    handler(kEvtHide, 0, 0);
    assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 0);
    handler(kEvtExit, 0, 0);
    assert(attachments == 0 && edgeFlags[0] == 1 && edgeFlags[1] == 3);

    std::printf("[QEMU-ARM PASS] handwrite=%d fast=%d full=%d ink_px=%d palm_px=%d\n", g_handwrite_calls,
                g_fast_calls, g_full_calls, ink_pixels, palm_ink);
}

} // extern "C"
