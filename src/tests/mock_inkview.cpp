// Stand-in for the reader's libinkview.so in the ARM QEMU test.
#include "../platform/inkview_bridge.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace inkcanvas;

static constexpr int kW = 1404;
static constexpr int kH = 1872;
static constexpr int stride = 1408;
static std::vector<uint8_t> g_fb_mem;
static IvCanvas g_fb{};
static int g_handwrite_calls = 0;
static int g_fast_calls = 0;
static int g_partial_calls = 0;
static int g_full_calls = 0;
static int g_orient = 0;
static int edgeFlags[2] = {3, 1};
static int attachments = 0;
static int keyboardCalls = 0;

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
int GetOrientation() { return g_orient; }
void SetOrientation(int n) { g_orient = n; }
int GetCurrentTask() { return 1; }
IvCanvas* GetTaskFramebuffer(int) { ++attachments; return &g_fb; }
void ReleaseTaskFramebuffer(IvCanvas*) { if (attachments > 0) --attachments; }

void PartialUpdateHandwrite(int, int, int, int) { ++g_handwrite_calls; }
void DynamicUpdateA2(int, int, int, int) { ++g_fast_calls; }
void DynamicUpdateBW(int, int, int, int) { ++g_fast_calls; }
void DynamicUpdate(int, int, int, int) { ++g_fast_calls; }
void PartialUpdate(int, int, int, int) { ++g_partial_calls; }
void FullUpdate() { ++g_full_calls; }
void UpdateEx(int, int, int, int, int) { ++g_handwrite_calls; }
void ExitUpdateA2() {}

unsigned int GetTouchContainerLength(unsigned int) { return g_batchedDown ? 2 : 1; }
IvPointer* GetTouchSection(unsigned int, unsigned int section) {
    if (g_batchedDown && section == 1) {
        assert(g_handwrite_calls == 1);
        assert(g_fb_mem[400 * stride + 300] < 50);
    }
    return g_mt_frame;
}
IvPointer* GetTouchInfoI(unsigned int) { return g_mt_frame; }
void SetHardTimer(const char*, IvTimerProc, int) {}
void SetWeakTimer(const char*, IvTimerProc, int) {}
int TouchScreenEnable(bool) { return 0; }
void SetPanelType(int) {}
int iv_global_gesture_get_current_flags(int area, int) { return (area >= 0 && area < 2) ? edgeFlags[area] : 0; }
int iv_global_gesture_set_state(int area, int state) {
    if (area >= 0 && area < 2) edgeFlags[area] = state;
    return 0;
}
void OpenKeyboard(const char*, char* buf, int maxlen, int, void (*h)(char*)) {
    ++keyboardCalls;
    if (buf && maxlen > 16) std::snprintf(buf, size_t(maxlen), "Revision");
    if (h) h(buf);
}

void InkViewMain(IvHandler handler) {
    assert(handler != nullptr);
    handler(kEvtInit, 0, 0);
    handler(kEvtShow, 0, 0);
    assert(g_full_calls >= 1);
    assert(edgeFlags[0] == 0 && edgeFlags[1] == 0);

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
        handler(kEvtMtSync, 0, 0);
        g_batchedDown = false;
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

    // Tap the corner before the reader starts accepting fingers again.
    int fastBeforeTap = g_fast_calls;
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    g_mt_frame[0].active = true;
    g_mt_frame[0].x = kW - 152;
    g_mt_frame[0].y = kH - 56;
    g_mt_frame[0].devtype = 2;
    g_mt_frame[0].tools = 0x1;
    g_mt_frame[0].timems = 2000;
    handler(kEvtMtSync, 0, 0);
    std::memset(g_mt_frame, 0, sizeof(g_mt_frame));
    handler(kEvtMtSync, 0, 0);
    assert(g_fast_calls > fastBeforeTap);

    // Undo and redo with the hardware keys.
    handler(kEvtKeyPress, 24, 0);
    handler(kEvtKeyPress, 25, 0);

    // Hide and exit to save notebook_1.inkc and restore system swipes.
    handler(kEvtHide, 0, 0);
    handler(kEvtExit, 0, 0);
    assert(attachments == 0 && edgeFlags[0] == 3 && edgeFlags[1] == 1);

    std::printf("[QEMU-ARM PASS] V2 handwrite=%d fast=%d full=%d ink_px=%d palm_px=%d\n",
                g_handwrite_calls, g_fast_calls, g_full_calls, ink_pixels, palm_ink);
}

} // extern "C"
