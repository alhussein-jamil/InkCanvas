// Mock ARMhf libinkview.so for end-to-end qemu-arm testing of build/InkCanvas.bin
#include "../platform/inkview_bridge.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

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
    handler(kEvtShow, 0, 0);
    assert(g_full_calls >= 1);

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

    // Reveal the tools and open the menu.
    handler(kEvtKeyPress,23,0);
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    g_mt_frame[0].active = true;
    g_mt_frame[0].x = kW - 60;
    g_mt_frame[0].y = 35;
    g_mt_frame[0].devtype = 2;
    g_mt_frame[0].timems = 2500;
    handler(kEvtMtSync, 0, 0);
    assert(g_partial_calls >= 2);
    assert(g_fb_mem[255 * stride + 1039] == 0); // New board button
    g_mt_frame[0].active = false;
    handler(kEvtMtSync, 0, 0);
    // Dismiss menu, select Line, draw a preview and release.
    for (auto x : {kW - 60, 440, 350}) {
        g_mt_frame[0].active = true;
        g_mt_frame[0].devtype = 2;
        g_mt_frame[0].x = x;
        g_mt_frame[0].y = x == 350 ? 800 : 50;
        handler(kEvtMtSync, 0, 0);
        if (x == 350) {
            g_mt_frame[0].x = 700;
            handler(kEvtMtSync, 0, 0);
            assert(g_fast_calls >= 1);
            assert(g_fb_mem[800 * stride + 600] == 0);
        }
        g_mt_frame[0].active = false;
        handler(kEvtMtSync, 0, 0);
    }
    assert(attachments == 1);

    // Trigger clean hide + exit (auto-save)
    handler(kEvtHide, 0, 0);
    handler(kEvtExit, 0, 0);
    assert(attachments == 0);

    std::printf("[QEMU-ARM PASS] handwrite=%d fast=%d full=%d ink_px=%d palm_px=%d\n", g_handwrite_calls,
                g_fast_calls, g_full_calls, ink_pixels, palm_ink);
}

} // extern "C"
