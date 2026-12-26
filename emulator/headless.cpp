// Unified headless PB1030 hardware emulator and regression test runner.
// Runs the unmodified src/platform/main_pocketbook.cpp binary on both ARMv7
// (under qemu-arm) and host x86_64 against a simulated 4-buffer Rockchip
// /dev/ebc DMA ring, ARMv7 VFP d8-d15 clobbering, and a 20-container,
// 16-section, MT_SECTION_LEN=3 dual-device touch queue.

#include "ebc_sim.hpp"
#include "touch_sim.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <vector>

namespace {

using namespace inkcanvas;
using namespace pb1030emu;

#if defined(__arm__)
constexpr const char* kArchTag = "PB1030-EMU-ARM";
#else
constexpr const char* kArchTag = "PB1030-EMU-HOST";
#endif

EbcSim g_ebc;
TouchQueue g_touch;
HandSimulator g_hand;

IvTimerProc g_timerProc = nullptr;
int64_t g_timerDueMs = 0;
int g_lastTimerMs = 80;
bool g_timerActive = false;
int g_edgeFlags[2] = {1, 3};
int g_edgeSetCalls = 0;
int g_attachments = 0;
int g_notifications = 0;
int g_homes = 0;
int g_keyboardCalls = 0;
int g_extraPendingEvents = 0;
bool g_closed = false;

// Optional hooks used by deterministic regression assertions.
bool g_assertBatchedDownInk = false;
int g_watchX = -1;
int g_watchY = -1;
bool g_restoredPixel = false;
uint64_t g_pageRepairs = 0;
uint64_t g_asyncA2Calls = 0;
long long g_a2Pixels = 0;

int64_t steadyNowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void sleepAndAdvance(int64_t ms) {
    if (ms <= 0) return;
    usleep(static_cast<useconds_t>(ms * 1000));
}

void serviceTimerIfDue() {
    if (!g_timerActive || !g_timerProc) return;
    const int64_t now = steadyNowMs();
    if (now < g_timerDueMs) return;
    // SetWeakTimer is one-shot and onTimerTick re-arms it.
    g_timerActive = false;
    IvTimerProc proc = g_timerProc;
    proc();
}

void tickTimerNow() {
    if (!g_timerProc) return;
    g_timerActive = false;
    IvTimerProc proc = g_timerProc;
    proc();
}

void waitIdleMs(int64_t durationMs) {
    const int64_t endMs = steadyNowMs() + durationMs;
    while (steadyNowMs() < endMs) {
        serviceTimerIfDue();
        usleep(10 * 1000);
    }
    serviceTimerIfDue();
}

void dispatchSections(IvHandler handler,
                      const std::vector<std::array<IvPointer, kMtSectionLen>>& sections) {
    for (const auto& sec : sections) g_touch.pushSection(sec.data());
    int idx = g_touch.flushOpenContainer();
    if (idx < 0) return;
    int popped = g_touch.popPending();
    assert(popped == idx);
    handler(kEvtMtSync, popped, 0);
    g_touch.releaseContainer(unsigned(popped));
}

void dispatchSingleSection(IvHandler handler, const std::array<IvPointer, kMtSectionLen>& sec) {
    std::vector<std::array<IvPointer, kMtSectionLen>> sections{sec};
    dispatchSections(handler, sections);
}

void sendInput(IvHandler handler, bool down, float x, float y, int pressure = 2200,
               int tiltX = 300, int tiltY = -200, bool asFinger = false) {
    std::vector<std::array<IvPointer, kMtSectionLen>> sections;
    g_hand.buildSections(down, x, y, pressure, tiltX, tiltY, asFinger, steadyNowMs(), sections);
    dispatchSections(handler, sections);
}

void drawStroke(IvHandler handler, float x0, float y0, float x1, float y1, int steps, int stepMs) {
    for (int i = 0; i <= steps; ++i) {
        float u = float(i) / float(std::max(1, steps));
        float x = x0 + (x1 - x0) * u;
        float y = y0 + (y1 - y0) * u;
        int pressure = 1800 + int(600.0f * std::sin(u * 3.14159265f));
        sendInput(handler, true, x, y, pressure, 350, -250, false);
        serviceTimerIfDue();
        usleep(static_cast<useconds_t>(stepMs * 1000));
    }
    sendInput(handler, false, x1, y1, 0, 0, 0, false);
}

void tapPoint(IvHandler handler, float x, float y, bool asFinger = true) {
    sendInput(handler, true, x, y, 2200, 0, 0, asFinger);
    usleep(20 * 1000);
    sendInput(handler, false, x, y, 0, 0, 0, asFinger);
    usleep(30 * 1000);
    serviceTimerIfDue();
}

int countDarkInFb(int x0, int y0, int x1, int y1, uint8_t thresh = 50) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            if (g_ebc.fbMem[size_t(y) * EbcSim::kStride + size_t(x)] < thresh) ++n;
    return n;
}

void assertClean(const char* phase, int64_t maxAllowedHwStallMs = 80) {
    if (g_ebc.staleLeakEvents != 0) {
        std::fprintf(stderr, "[%s FAIL] %s: staleLeakEvents=%llu (pixels=%llu)\n",
                     kArchTag, phase,
                     static_cast<unsigned long long>(g_ebc.staleLeakEvents),
                     static_cast<unsigned long long>(g_ebc.staleLeakPixels));
        std::fflush(stderr);
        assert(false);
    }
    if (g_ebc.maxHandwriteStallMs >= maxAllowedHwStallMs) {
        std::fprintf(stderr, "[%s FAIL] %s: maxHandwriteStallMs=%lld >= %lld\n",
                     kArchTag, phase,
                     static_cast<long long>(g_ebc.maxHandwriteStallMs),
                     static_cast<long long>(maxAllowedHwStallMs));
        std::fflush(stderr);
        assert(false);
    }
    if (g_touch.overflowCount != 0) {
        std::fprintf(stderr, "[%s FAIL] %s: touch overflowCount=%llu\n",
                     kArchTag, phase, static_cast<unsigned long long>(g_touch.overflowCount));
        std::fflush(stderr);
        assert(false);
    }
}

void runPlatformRegressions(IvHandler handler) {
    constexpr int kW = EbcSim::kWidth;
    constexpr int kH = EbcSim::kHeight;
    constexpr int kStride = EbcSim::kStride;

    g_ebc.realisticTiming = false;
    g_ebc.logStalls = false;
    g_ebc.clearActiveOps();
    g_ebc.forceBusy = false;

    std::array<IvPointer, kMtSectionLen> frame{};
    auto finger = [&](int slot, int x, int y) {
        frame[slot] = {};
        frame[slot].active = true;
        frame[slot].x = x;
        frame[slot].y = y;
        frame[slot].devtype = 1;
        frame[slot].tools = 0;
    };
    auto lift = [&]() {
        frame = {};
        dispatchSingleSection(handler, frame);
    };
    auto sendFrame = [&]() {
        dispatchSingleSection(handler, frame);
    };

    // Drain any previous active ops before testing foreground resume scrub.
    g_ebc.clearActiveOps();
    g_ebc.inA2 = false;
    g_ebc.a2Damage = {};

    assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 0);

    // Re-poison EBC pool and verify foreground resume scrubs all 4 LIFO buffers immediately.
    g_ebc.poisonPoolWithForeignScreen();
    handler(kEvtHide, 0, 0);
    assert(g_attachments == 0);
    handler(kEvtShow, 0, 0);
    assert(g_ebc.foreignBufferCount() == 0);
    std::printf("[%s PASS] Foreground resume scrubbed all 4 EBC pool buffers\n", kArchTag);

    // A reset may arrive as a non-empty inactive single-pointer frame.
    assert(handler(kEvtPointerDown, 260, 260) == 0);
    assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 0);
    assert(handler(kEvtPointerMove, 300, 300) == 0);
    assert(handler(kEvtPointerUp, 300, 300) == 0);
    assert(handler(kEvtPointerDown, 320, 320) == 0);
    assert(handler(kEvtPointerUp, 320, 320) == 0);

    auto swipe = [&](int startY, int endY, bool notification) {
        const int panelsBefore = g_notifications;
        const int homesBefore = g_homes;
        const auto before = g_ebc.fbMem;
        assert(!g_ebc.inA2);
        frame = {};
        finger(0, kW - 55, startY);
        sendFrame();
        assert(g_edgeFlags[0] == 0 && g_edgeFlags[1] == 0);
        frame[0].y = endY;
        sendFrame();
        frame[0] = {};
        sendFrame();
        assert(g_edgeFlags[0] == 0 && g_edgeFlags[1] == 0);
        assert(g_notifications == panelsBefore + notification && g_homes == homesBefore + !notification);
        assert(g_ebc.fbMem == before);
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
        const int before = g_notifications + g_homes;
        frame = {};
        frame[0] = {true, kW - 55, y, 2200, 0, 0, 2, 1, 0};
        sendFrame();
        assert(g_edgeFlags[0] == 0 && g_edgeFlags[1] == 0);
        frame[0].y = (y == 2) ? 200 : kH - 200;
        sendFrame();
        assert(g_edgeFlags[0] == 0 && g_edgeFlags[1] == 0);
        frame = {};
        sendFrame();
        assert(g_edgeFlags[0] == 0 && g_edgeFlags[1] == 0);
        assert(g_notifications + g_homes == before);
        usleep(250 * 1000);
    }
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);
    handler(kEvtKeyPress, 23, 0);

    // Draw with the stylus while a palm rests on the screen, including a
    // batched pen-down container. Never block on WaitForUpdateComplete.
    const uint64_t waitsBeforeStroke = g_ebc.waitCalls;
    const uint64_t hwBeforeStroke = g_ebc.handwriteCalls;
    const int inkBase = countDarkInFb(290, 390, 600, 530);
    const int palmBase = countDarkInFb(880, 1080, 920, 1120);
    for (int i = 0; i < 12; ++i) {
        frame = {};
        frame[0] = {true, 300 + i * 25, 400 + i * 10, 2200, 1200 + i * 10, -800 + i * 20, 2, 1, 1000 + i * 16};
        frame[1] = {true, 900, 1100, 0, 0, 0, 1, 0, 1000 + i * 16};
        frame[2] = {i == 0, 1200, 1400, 1800, 300, -300, 2, 1, 1000 + i * 16};
        if (i == 0) {
            std::vector<std::array<IvPointer, kMtSectionLen>> twoSecs{frame, frame};
            g_assertBatchedDownInk = true;
            dispatchSections(handler, twoSecs);
            g_assertBatchedDownInk = false;
        } else {
            sendFrame();
        }
        if (i == 6) {
            assert(handler(kEvtControlPanelAboutToOpen, 0, 0) == 1);
            frame = {};
            sendFrame();
        }
    }
    frame = {};
    sendFrame();
    assert(g_ebc.waitCalls == waitsBeforeStroke);
    assert(g_ebc.handwriteCalls - hwBeforeStroke >= 8);
    const int inkPixels = countDarkInFb(290, 390, 600, 530) - inkBase;
    const int palmPixels = countDarkInFb(880, 1080, 920, 1120) - palmBase;
    assert(inkPixels > 50 && palmPixels == 0);

    // Simulate a missed panel transition; second stroke + idle tick refreshes earlier ink.
    g_restoredPixel = false;
    g_watchX = -1;
    g_watchY = -1;
    for (int y = 475; y < 515 && g_watchX < 0; ++y)
        for (int x = 480; x < 580; ++x)
            if (g_ebc.fbMem[size_t(y) * kStride + size_t(x)] == 0) {
                g_watchX = x;
                g_watchY = y;
                break;
            }
    assert(g_watchX >= 0);
    for (int x : {610, 645}) {
        frame = {};
        frame[0] = {true, x, 540, 2000, 0, 0, 2, 1, 0};
        sendFrame();
    }
    frame = {};
    sendFrame();
    assert(!g_restoredPixel);
    // Solid black ink does not trigger a mid-writing GC16 flash at 240 ms.
    usleep(240 * 1000);
    for (int i = 0; i < 6; ++i) tickTimerNow();
    assert(!g_restoredPixel);
    // Quiet 1 s full-page 4-slot sync restores missed transitions and aligns all 4 slots.
    usleep(1100 * 1000);
    tickTimerNow();
    assert(g_restoredPixel && g_ebc.allSlotsMatchFb());
    std::printf("[%s PASS] Earlier black ink refreshed after quiet 4-slot sync without mid-writing flash\n", kArchTag);

    // Tap the tool button on the right edge.
    const uint64_t updatesBeforeTap = g_ebc.fastCalls + g_ebc.partialCalls;
    frame = {};
    frame[0] = {true, kW - 54, kH * 86 / 100, 2200, 0, 0, 2, 1, 2000};
    sendFrame();
    frame = {};
    sendFrame();
    assert(g_ebc.fastCalls + g_ebc.partialCalls > updatesBeforeTap && !g_ebc.inA2);

    handler(kEvtKeyPress, 24, 0);
    handler(kEvtKeyPress, 25, 0);

    // Home and resume with the toolbar open, through both event pairs.
    handler(kEvtHide, 0, 0);
    assert(g_attachments == 0);
    handler(kEvtShow, 0, 0);
    handler(kEvtRepaint, 0, 0);
    handler(kEvtBackground, 0, 0);
    assert(g_attachments == 0);
    handler(kEvtForeground, 0, 0);
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);

    handler(kEvtKeyPress, 23, 0);
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);

    // Open and close the brush and settings panels from the toolbar, swiping after each tap.
    handler(kEvtKeyPress, 23, 0);
    const int penSlotY = 448;
    const int gearSlotY = 1222;
    usleep(250 * 1000);
    for (int y : {penSlotY, penSlotY, gearSlotY, gearSlotY}) {
        const uint64_t updates = g_ebc.fastCalls + g_ebc.partialCalls;
        frame = {};
        finger(0, kW - 57, y);
        sendFrame();
        lift();
        assert(g_ebc.fastCalls + g_ebc.partialCalls > updates);
        swipe(2, 200, true);
        swipe(kH - 2, kH - 200, false);
    }

    // Select pencil, retrace the same line, detach framebuffer temporarily, then settle.
    const auto beforePencilPanel = g_ebc.fbMem;
    frame = {};
    finger(0, kW - 57, penSlotY);
    sendFrame();
    lift();
    frame = {};
    finger(0, 641, 767);
    sendFrame();
    lift();
    const uint64_t beforePencil = g_ebc.partialCalls;
    const uint64_t beforeInk = g_ebc.handwriteCalls;
    const uint64_t waitsBeforePencil = g_ebc.waitCalls;
    for (int x : {400, 550, 700, 550, 400}) {
        frame = {};
        frame[0] = {true, x, 250, 3000, 0, 0, 2, 1, 0};
        usleep(10 * 1000);
        sendFrame();
        assert(g_ebc.partialCalls == beforePencil && !g_ebc.inA2);
    }
    assert(g_ebc.waitCalls == waitsBeforePencil);
    assert(g_ebc.handwriteCalls > beforeInk);
    for (int y : {penSlotY, 767}) {
        int begin = (y == penSlotY) ? kW - 80 : 380;
        int end = (y == penSlotY) ? kW - 30 : 890;
        for (int x = begin; x < end; ++x) {
            const uint8_t expected = (y == penSlotY)
                ? uint8_t(255)
                : beforePencilPanel[size_t(y) * kStride + size_t(x)];
            const uint8_t got = g_ebc.fbMem[size_t(y) * kStride + size_t(x)];
            // During active Handwrite motion, InkPreview::restore Bayer-dithers non-white
            // dot-grid pixels (y=767 crosses the 48 px dot row at y=768); white paper stays 255.
            if (expected == 255) {
                assert(got == 255);
            } else {
                assert(got == 0 || got == 255);
            }
        }
    }
    lift();
    const uint64_t afterLift = g_ebc.partialCalls;
    usleep(600 * 1000);
    g_ebc.fb.addr = nullptr;
    tickTimerNow();
    assert(g_ebc.partialCalls == afterLift);
    g_ebc.fb.addr = g_ebc.fbMem.data();
    tickTimerNow();
    assert(g_ebc.partialCalls > afterLift);
    // After idle grayscale settle, the dot-grid row under the dismissed panel matches exactly.
    for (int x = 380; x < 890; ++x)
        assert(g_ebc.fbMem[size_t(767) * kStride + size_t(x)] ==
               beforePencilPanel[size_t(767) * kStride + size_t(x)]);
    int gray = 0;
    for (int x = 405; x < 695; ++x) {
        const uint8_t value = g_ebc.fbMem[size_t(250) * kStride + size_t(x)];
        gray += (value > 0 && value < 255);
    }
    assert(gray > 0);
    std::printf("[%s PASS] Pencil retrace, fb detach/retry, %d gray pixels after idle\n", kArchTag, gray);

    // Two-finger pan must use nonblocking A2 for entry and subsequent frames.
    const uint64_t asyncBeforePan = g_asyncA2Calls;
    const uint64_t fastBeforePan = g_ebc.fastCalls;
    g_a2Pixels = 0;
    for (int i = 0; i < 8; ++i) {
        frame = {};
        finger(0, 500 + i * 20, 900);
        finger(1, 800 + i * 20, 900);
        sendFrame();
        if (i == 3) {
            g_extraPendingEvents = 5;
            usleep(30 * 1000);
        }
        if (i == 4) {
            assert(g_asyncA2Calls == asyncBeforePan + 1);
            g_extraPendingEvents = 0;
            g_ebc.forceBusy = true;
        }
        if (i == 5) {
            assert(g_asyncA2Calls == asyncBeforePan + 1);
            g_ebc.forceBusy = false;
        }
    }
    assert(g_asyncA2Calls >= asyncBeforePan + 2 && g_ebc.inA2);
    assert(g_ebc.fastCalls - fastBeforePan == g_asyncA2Calls - asyncBeforePan);
    const uint64_t panA2Calls = g_asyncA2Calls - asyncBeforePan;
    assert(g_a2Pixels < static_cast<long long>(kW) * kH * static_cast<long long>(panA2Calls));
    std::printf("[%s PASS] Pan preview area %lld of %lld pixels\n", kArchTag, g_a2Pixels,
                static_cast<long long>(kW) * kH * static_cast<long long>(panA2Calls));
    const uint64_t partialBeforeLift = g_ebc.partialCalls;
    lift();
    assert(g_ebc.partialCalls > partialBeforeLift && !g_ebc.inA2);
    swipe(2, 200, true);
    swipe(kH - 2, kH - 200, false);

    // Pen handoff during an active A2 pan must settle A2 immediately.
    for (int i = 0; i < 5; ++i) {
        frame = {};
        finger(0, 500 + i * 25, 900);
        finger(1, 800 + i * 25, 900);
        sendFrame();
    }
    assert(g_ebc.inA2 && !g_ebc.a2Damage.empty());
    const uint64_t partialBeforePen = g_ebc.partialCalls;
    frame = {};
    frame[0] = {true, 400, 1200, 3000, 0, 0, 2, 1, 0};
    sendFrame();
    assert(g_ebc.partialCalls > partialBeforePen && !g_ebc.inA2 && g_ebc.a2Damage.empty());
    lift();
    usleep(250 * 1000);

    // Hold the corner tool button, drag it to the left edge, then swipe.
    if (g_timerProc) {
        int x = kW - 54;
        int y = kH * 86 / 100;
        frame = {};
        finger(0, x, y);
        sendFrame();
        usleep(500 * 1000);
        tickTimerNow();
        const uint64_t duBeforeDrag = g_ebc.handwriteCalls;
        const auto dragStart = std::chrono::steady_clock::now();
        for (int i = 1; i <= 10; ++i) {
            frame = {};
            finger(0, x - i * 120, y - i * 30);
            sendFrame();
            assert(!g_ebc.inA2);
        }
        const int burst = int(g_ebc.handwriteCalls - duBeforeDrag);
        const long dragMs = long(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - dragStart).count());
        assert(burst <= 1 + dragMs / 40);
        for (int i = 1; i <= 3; ++i) {
            usleep(45 * 1000);
            frame = {};
            finger(0, x - 1200 - i * 10, y - 300);
            sendFrame();
        }
        assert(int(g_ebc.handwriteCalls - duBeforeDrag) >= burst + 3);
        const uint64_t partialBeforeDrop = g_ebc.partialCalls;
        lift();
        assert(g_ebc.partialCalls > partialBeforeDrop);
        swipe(2, 200, true);
        swipe(kH - 2, kH - 200, false);
    }

    // Drain any pending scrub passes before testing idle replay once.
    usleep(1550 * 1000);
    for (int i = 0; i < 4; ++i) {
        if (i > 0) usleep(260 * 1000);
        tickTimerNow();
    }

    // Spurious kEvtRepaint after interaction with unchanged framebuffer produces 0 PartialUpdates.
    const uint64_t partialBeforeSpurious = g_ebc.partialCalls;
    handler(kEvtRepaint, 0, 0);
    assert(g_ebc.partialCalls == partialBeforeSpurious);
    std::printf("[%s PASS] Spurious kEvtRepaint after interaction produces 0 PartialUpdates\n", kArchTag);

    // kEvtPointerCancel while a capacitive palm rests must NOT block a subsequent stylus stroke.
    const int cancelInkBase = countDarkInFb(295, 892, 345, 908);
    const int cancelPalmBase = countDarkInFb(935, 1435, 965, 1465);
    frame = {};
    finger(1, 950, 1450);
    sendFrame();
    assert(handler(kEvtPointerCancel, 0, 0) == 0);
    frame = {};
    frame[0] = {true, 300, 900, 2200, 0, 0, 2, 1, 0};
    sendFrame();
    usleep(12 * 1000);
    frame[0] = {true, 340, 900, 2200, 0, 0, 2, 1, 0};
    sendFrame();
    lift();
    assert(countDarkInFb(295, 892, 345, 908) - cancelInkBase > 10 &&
           countDarkInFb(935, 1435, 965, 1465) - cancelPalmBase == 0);
    std::printf("[%s PASS] kEvtPointerCancel with resting palm still registers stylus ink\n", kArchTag);

    // Multi-section kEvtMtSync container: section 0 capacitive-only, section 1 stylus.
    const int splitInkBase = countDarkInFb(395, 952, 435, 968);
    const int splitPalmBase = countDarkInFb(935, 1435, 965, 1465);
    std::array<IvPointer, kMtSectionLen> capSec{};
    std::array<IvPointer, kMtSectionLen> penSec{};
    capSec[0] = {true, 950, 1450, 0, 0, 0, 1, 0, 0};
    penSec[0] = {true, 400, 960, 2200, 0, 0, 2, 1, 0};
    dispatchSections(handler, {capSec, penSec});
    usleep(12 * 1000);
    penSec[0].x = 430;
    dispatchSections(handler, {capSec, penSec});
    lift();
    assert(countDarkInFb(395, 952, 435, 968) - splitInkBase > 10 &&
           countDarkInFb(935, 1435, 965, 1465) - splitPalmBase == 0);
    std::printf("[%s PASS] Split capacitive+stylus container preserves stroke\n", kArchTag);

    // Batched stylus button tap: down + all-inactive release in a single kEvtMtSync container.
    {
        handler(kEvtKeyPress, 23, 0); // Open toolbar before tapping Settings slot.
        const auto beforeTap = g_ebc.fbMem;
        std::array<IvPointer, kMtSectionLen> tapDown{};
        std::array<IvPointer, kMtSectionLen> tapUp{};
        tapDown[0] = {true, 57, 1222, 2200, 0, 0, 2, 1, 0};
        dispatchSections(handler, {tapDown, tapUp});
        const auto afterOpen = g_ebc.fbMem;
        assert(afterOpen != beforeTap);
        // Close the opened Settings panel with another batched tap (proves penDown did not stick).
        dispatchSections(handler, {tapDown, tapUp});
        const auto afterClose = g_ebc.fbMem;
        assert(afterClose != afterOpen);
        // A 3rd tap re-opens the exact same Settings panel (proves clean open/close toggle).
        dispatchSections(handler, {tapDown, tapUp});
        assert(g_ebc.fbMem == afterOpen);
        dispatchSections(handler, {tapDown, tapUp});
        assert(g_ebc.fbMem == afterClose);
        handler(kEvtKeyPress, 23, 0); // Restore hidden toolbar state.
        std::printf("[%s PASS] Batched stylus button tap executes on first press without sticking\n", kArchTag);
    }

    // Batched two-stroke container: stylus(220,600) + all-inactive lift + stylus(520,600).
    // Must NOT draw a connecting jump line across the midpoint (370, 600).
    {
        const int midBase = countDarkInFb(340, 590, 400, 610);
        std::array<IvPointer, kMtSectionLen> s1{};
        std::array<IvPointer, kMtSectionLen> up{};
        std::array<IvPointer, kMtSectionLen> s2{};
        s1[0] = {true, 220, 600, 2200, 0, 0, 2, 1, 0};
        s2[0] = {true, 520, 600, 2200, 0, 0, 2, 1, 0};
        dispatchSections(handler, {s1, up, s2});
        lift();
        assert(countDarkInFb(340, 590, 400, 610) == midBase);
        std::printf("[%s PASS] Batched two-stroke container emits no connecting jump line\n", kArchTag);
    }

    // Drain any idle ink repair before testing off-stroke replay + input deferral.
    usleep(300 * 1000);
    for (int i = 0; i < 6; ++i) tickTimerNow();
    handler(kEvtRepaint, 0, 0);
    for (int i = 0; i < 4; ++i) tickTimerNow();

    g_restoredPixel = false;
    g_watchX = -1;
    g_watchY = -1;
    for (int y = 200; y < kH - 200 && g_watchX < 0; ++y)
        for (int x = 200; x < kW - 200; ++x)
            if (g_ebc.fbMem[size_t(y) * kStride + size_t(x)] == 0) {
                g_watchX = x;
                g_watchY = y;
                break;
            }
    assert(g_watchX >= 0);
    frame = {};
    frame[0] = {true, 400, 400, 2000, 0, 0, 2, 1, 0};
    sendFrame();
    frame = {};
    sendFrame();
    const uint64_t pages = g_pageRepairs;
    usleep(1100 * 1000);
    g_extraPendingEvents = 2;
    tickTimerNow();
    assert(g_pageRepairs == pages);
    g_extraPendingEvents = 0;
    tickTimerNow();
    assert(g_pageRepairs == pages + 4 && g_restoredPixel && g_ebc.allSlotsMatchFb());
    usleep(1100 * 1000);
    tickTimerNow();
    assert(g_pageRepairs == pages + 4);
    std::printf("[%s PASS] Idle replay covers off-stroke loss once and defers to input\n", kArchTag);
    assert(g_ebc.fullCalls == 0);
}

} // namespace

extern "C" {

void OpenScreen() {}
void CloseApp() { g_closed = true; }
int ScreenWidth() { return EbcSim::kWidth; }
int ScreenHeight() { return EbcSim::kHeight; }
int GetCurrentTask() { return 1; }
IvCanvas* GetCanvas() { return &g_ebc.fb; }
IvCanvas* GetTaskFramebuffer(int) { ++g_attachments; return &g_ebc.fb; }
void ReleaseTaskFramebuffer(IvCanvas*) { if (g_attachments > 0) --g_attachments; }

void WaitForUpdateComplete() {
    int64_t now = steadyNowMs();
    g_ebc.waitForUpdateComplete(now, sleepAndAdvance);
}

void PartialUpdateHandwrite(int x, int y, int w, int h) {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::Handwrite, {x, y, x + w, y + h}, now, sleepAndAdvance);
}

void DynamicUpdateA2(int x, int y, int w, int h) {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::FastA2, {x, y, x + w, y + h}, now, sleepAndAdvance);
}

void DynamicUpdateBW(int x, int y, int w, int h) {
    PartialUpdateHandwrite(x, y, w, h);
}

void PartialUpdateBW(int x, int y, int w, int h) {
    PartialUpdateHandwrite(x, y, w, h);
}

void DynamicUpdate(int x, int y, int w, int h) {
    DynamicUpdateA2(x, y, w, h);
}

void PartialUpdate(int x, int y, int w, int h) {
    if (x == 0 && y == 0 && w == EbcSim::kWidth && h == EbcSim::kHeight) ++g_pageRepairs;
    if (g_watchX >= x && g_watchX < x + w && g_watchY >= y && g_watchY < y + h)
        g_restoredPixel = (g_ebc.fbMem[size_t(g_watchY) * EbcSim::kStride + size_t(g_watchX)] == 0);
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::Partial, {x, y, x + w, y + h}, now, sleepAndAdvance);
}

void FullUpdate() {
    int64_t now = steadyNowMs();
    g_ebc.submit(EbcSim::Waveform::Full, {0, 0, EbcSim::kWidth, EbcSim::kHeight}, now, sleepAndAdvance);
}

void UpdateEx(int x, int y, int width, int height, int flags) {
    if (flags == kUpdHandwrite) {
        PartialUpdateHandwrite(x, y, width, height);
        return;
    }
    assert(flags == (g_ebc.inA2 ? 4 : 6));
    DynamicUpdateA2(x, y, width, height);
    ++g_asyncA2Calls;
    g_a2Pixels += static_cast<long long>(width) * height;
}

void ExitUpdateA2() {
    int64_t now = steadyNowMs();
    g_ebc.exitUpdateA2(now, sleepAndAdvance);
}

int IsInA2Update() { return g_ebc.inA2 ? 1 : 0; }
int IsUpdateInProcess() { return g_ebc.isUpdateInProcess(steadyNowMs()) ? 1 : 0; }
int PendingHwEventsCount() { return g_touch.pendingCount() + g_extraPendingEvents; }

unsigned int GetTouchContainerLength(unsigned int index) { return g_touch.length(index); }
IvPointer* GetTouchSection(unsigned int index, unsigned int section) {
    if (g_assertBatchedDownInk && section == 1) {
        assert(g_ebc.handwriteCalls >= 1);
        assert(g_ebc.fbMem[size_t(400) * EbcSim::kStride + 300] < 50);
    }
    return g_touch.section(index, section);
}
IvPointer* GetTouchInfoI(unsigned int index) { return g_touch.firstSection(index); }

void SetWeakTimer(const char*, IvTimerProc proc, int ms) {
    g_timerProc = proc;
    g_lastTimerMs = std::max(0, ms);
    g_timerDueMs = steadyNowMs() + g_lastTimerMs;
    g_timerActive = (proc != nullptr);
}

void SetPanelType(int) {}
void OpenControlPanel(IvControlPanel*) { ++g_notifications; }
void OpenMainMenu() { ++g_homes; }
int iv_global_gesture_get_current_flags(int area, int) {
    return (area >= 0 && area < 2) ? g_edgeFlags[area] : 0;
}
void iv_global_gesture_set_state(int area, int flags) {
    if (area >= 0 && area < 2) {
        g_edgeFlags[area] = flags;
        ++g_edgeSetCalls;
    }
}
void OpenKeyboard(const char*, char* buf, int maxlen, int, void (*cb)(char*)) {
    ++g_keyboardCalls;
    if (buf && maxlen > 16) std::snprintf(buf, size_t(maxlen), "EmuNote");
    if (cb) cb(buf);
}

void InkViewMain(IvHandler handler) {
    assert(handler != nullptr);
    g_ebc.realisticTiming = true;
    g_ebc.logStalls = true;
    g_ebc.poisonPoolWithForeignScreen();
    g_touch.clear();

    // 1. Startup immediately scrubs all 4 LIFO EBC pool buffers (Full + 3 concurrent GC16).
    handler(kEvtInit, 0, 0);
    assert(g_edgeFlags[0] == 0 && g_edgeFlags[1] == 0);
    assert(g_ebc.fullCalls == 1 && g_ebc.partialCalls == 3);
    assert(g_ebc.foreignBufferCount() == 0);
    handler(kEvtShow, 0, 0);
    assert(g_ebc.fullCalls == 1 && g_ebc.partialCalls == 3);
    handler(kEvtRepaint, 0, 0);
    assert(g_ebc.fullCalls == 1 && g_ebc.partialCalls == 3);
    waitIdleMs(800);
    assert(g_ebc.foreignBufferCount() == 0);
    assertClean("startup-scrub");
    std::printf("[%s PASS] Startup scrubbed all 4 foreign-poisoned EBC buffers\n", kArchTag);

    // 2. Dirty-pixel repaint and ARMv7 VFP d8-d15 preservation across display updates.
    g_ebc.realisticTiming = false;
    g_ebc.clearActiveOps();
    const uint64_t partialBeforeDirty = g_ebc.partialCalls;
    g_ebc.fbMem[size_t(42) * EbcSim::kStride + 50] ^= 255;
    handler(kEvtRepaint, 0, 0);
    assert(g_ebc.fullCalls == 1 && g_ebc.partialCalls == partialBeforeDirty + 1);
    assert(g_ebc.fbMem[size_t(42) * EbcSim::kStride + 50] == 255);

    volatile double sentinel = 12345.6789;
    double kept = sentinel;
    const uint64_t partialBeforeVfp = g_ebc.partialCalls;
    handler(kEvtRepaint, 0, 0);
    assert(g_ebc.partialCalls == partialBeforeVfp);
    g_ebc.fbMem[size_t(100) * EbcSim::kStride + 100] ^= 255;
    handler(kEvtRepaint, 0, 0);
    assert(std::fabs(kept - 12345.6789) < 1e-9);
    std::printf("[%s PASS] ARMv7 VFP d8-d15 preserved across InkView display updates\n", kArchTag);

    // 3. Busy menu transition coalescing (Welcome -> Library -> New note -> brush/settings).
    auto tapHome = [&](int x, int y) {
        handler(kEvtPointerDown, x, y);
        handler(kEvtPointerUp, x, y);
    };
    const auto welcome = g_ebc.fbMem;
    const uint64_t beforeHome = g_ebc.partialCalls;
    g_ebc.forceBusy = true;
    tapHome(702, 687); // Welcome -> Start
    tapHome(780, 84);  // Library -> New note
    handler(kEvtRepaint, 0, 0);
    assert(g_ebc.fbMem == welcome && g_ebc.partialCalls == beforeHome);
    assert(g_lastTimerMs == 10); // deferred UI immediately re-armed timer to 10 ms
    g_ebc.forceBusy = false;
    tickTimerNow();
    assert(g_ebc.fbMem != welcome && g_ebc.partialCalls == beforeHome + 4);
    const auto canvasFrame = g_ebc.fbMem;
    tapHome(EbcSim::kWidth - 57, 448);
    const auto brushFrame = g_ebc.fbMem;
    assert(brushFrame != canvasFrame);
    const uint64_t beforeSwitch = g_ebc.partialCalls;
    g_ebc.forceBusy = true;
    tapHome(EbcSim::kWidth - 57, 1222);
    tapHome(EbcSim::kWidth - 57, 1222);
    assert(g_ebc.fbMem == brushFrame && g_ebc.partialCalls == beforeSwitch);
    assert(g_lastTimerMs == 10);
    g_ebc.forceBusy = false;
    tickTimerNow();
    assert(g_ebc.fbMem == canvasFrame && g_ebc.partialCalls == beforeSwitch + 1);
    usleep(1100 * 1000);
    tickTimerNow();
    assert(g_ebc.fbMem == canvasFrame && g_ebc.partialCalls == beforeSwitch + 1 && g_ebc.fullCalls == 1);
    std::printf("[%s PASS] Busy menu transitions preserve shared frame, re-arm 10 ms timer, and present latest view\n", kArchTag);

    // 4. Hardware-timing PB1030 chaos suite (Tests A-E).
    g_ebc.realisticTiming = true;
    g_ebc.logStalls = true;
    g_ebc.resetStats();

    // Test A: Natural writing + panel open/close + spurious kEvtRepaint burst.
    const int inkABase = g_ebc.countDarkInGlass(175, 250, 525, 680);
    tapPoint(handler, EbcSim::kWidth - 57, 448, true); // Open brush panel
    waitIdleMs(550); // Let panel-open GC16 finish before writing
    for (int s = 0; s < 10; ++s) {
        float y = 260.0f + s * 42.0f;
        drawStroke(handler, 180.0f, y, 520.0f, y + 6.0f, 6, 16);
        if (s % 2 == 0) handler(kEvtRepaint, 0, 0);
        usleep(45 * 1000);
        serviceTimerIfDue();
    }
    assertClean("test-A-writing-and-repaints");
    const int inkA = g_ebc.countDarkInGlass(175, 250, 525, 680) - inkABase;
    assert(inkA > 150);
    std::printf("[%s PASS] Test A (writing + panel dismiss + repaints): ink_px=%d du=%llu max_du_stall=%lldms\n",
                kArchTag, inkA, static_cast<unsigned long long>(g_ebc.handwriteCalls),
                static_cast<long long>(g_ebc.maxHandwriteStallMs));

    // Test A2: Canvas -> Home -> Canvas roundtrip writes cleanly without stalling.
    handler(kEvtKeyPress, 23, 0); // Open toolbar
    waitIdleMs(500); // Let 420 ms toolbar-open GC16 finish before tapping Home
    tapPoint(handler, EbcSim::kWidth - 57, 1315, true); // Home icon (slot 9)
    waitIdleMs(500); // Let Home GC16 finish
    tapPoint(handler, 702, 201, true); // ContinueNote banner back to canvas
    waitIdleMs(500); // Let single full-screen Canvas GC16 finish
    for (int s = 0; s < 4; ++s) {
        float y = 420.0f + s * 36.0f;
        drawStroke(handler, 620.0f, y, 880.0f, y, 5, 14);
        usleep(30 * 1000);
        serviceTimerIfDue();
    }
    assertClean("test-A2-home-roundtrip");
    std::printf("[%s PASS] Test A2 (Canvas -> Home -> Canvas -> write): stale_leaks=%llu max_du_stall=%lldms\n",
                kArchTag, static_cast<unsigned long long>(g_ebc.staleLeakEvents),
                static_cast<long long>(g_ebc.maxHandwriteStallMs));

    // Test B: Resting bare palm (1..4 contacts shifting/splitting + MT_SECTION_LEN=3 overflow).
    const int inkBBase = g_ebc.countDarkInGlass(155, 710, 475, 1140);
    const int palmBase = g_ebc.countDarkInGlass(650, 1280, 950, 1580);
    g_hand.barePalm = true;
    for (int s = 0; s < 12; ++s) {
        float y = 720.0f + s * 36.0f;
        drawStroke(handler, 160.0f, y, 470.0f, y + 4.0f, 6, 14);
        usleep(35 * 1000);
        serviceTimerIfDue();
    }
    assertClean("test-B-bare-palm");
    const int inkB = g_ebc.countDarkInGlass(155, 710, 475, 1140) - inkBBase;
    const int palmMarks = g_ebc.countDarkInGlass(650, 1280, 950, 1580) - palmBase;
    assert(inkB > 150 && palmMarks == 0);
    std::printf("[%s PASS] Test B (bare palm 1-4 contacts): ink_px=%d palm_px=%d\n",
                kArchTag, inkB, palmMarks);

    // Test C: T-shirt sleeve flicker + mid-stroke finger taps + cancel with resting palm.
    const int inkCBase = g_ebc.countDarkInGlass(135, 1170, 445, 1580);
    g_hand.tShirtSleeve = true;
    g_hand.fingerTaps = true;
    handler(kEvtPointerCancel, 0, 0);
    for (int s = 0; s < 12; ++s) {
        if (s == 5) {
            handler(kEvtControlPanelAboutToOpen, 0, 0);
            handler(kEvtPointerCancel, 0, 0);
            usleep(20 * 1000);
        }
        float y = 1180.0f + s * 34.0f;
        drawStroke(handler, 140.0f, y, 440.0f, y, 5, 14);
        usleep(30 * 1000);
        serviceTimerIfDue();
    }
    assertClean("test-C-sleeve-fingers-cancel");
    const int inkC = g_ebc.countDarkInGlass(135, 1170, 445, 1580) - inkCBase;
    assert(inkC > 120);
    std::printf("[%s PASS] Test C (sleeve flicker + finger taps + cancel): ink_px=%d\n", kArchTag, inkC);

    g_hand.barePalm = false;
    g_hand.tShirtSleeve = false;
    g_hand.fingerTaps = false;
    sendInput(handler, false, 440.0f, 1560.0f, 0, 0, 0, false);

    // Test D: Sleep / overlay return with freshly poisoned EBC ring (scrubbed immediately).
    handler(kEvtHide, 0, 0);
    g_ebc.poisonPoolWithForeignScreen();
    assert(g_ebc.foreignBufferCount() == EbcSim::kPoolSize);
    handler(kEvtShow, 0, 0);
    assert(g_ebc.foreignBufferCount() == 0);
    waitIdleMs(500);
    for (int s = 0; s < 4; ++s) {
        float y = 1600.0f + s * 28.0f;
        drawStroke(handler, 160.0f, y, 420.0f, y, 5, 14);
        usleep(25 * 1000);
        serviceTimerIfDue();
    }
    waitIdleMs(500);
    assert(g_ebc.foreignBufferCount() == 0);
    assertClean("test-D-resume-poison");
    std::printf("[%s PASS] Test D (sleep/resume poisoned EBC ring scrubbed cleanly)\n", kArchTag);

    // Test E: Intentional 300 px straight line held 550 ms snaps cleanly without stalling.
    const int snapBase = g_ebc.countDarkInGlass(620, 290, 920, 312);
    for (int i = 0; i <= 10; ++i) {
        float u = float(i) / 10.0f;
        sendInput(handler, true, 620.0f + 300.0f * u, 300.0f + (i % 2) * 2.0f, 2200, 0, 0, false);
        usleep(14 * 1000);
        serviceTimerIfDue();
    }
    waitIdleMs(650);
    sendInput(handler, false, 920.0f, 300.0f, 0, 0, 0, false);
    waitIdleMs(120);
    assertClean("test-E-shape-snap");
    const int snapInk = g_ebc.countDarkInGlass(620, 290, 920, 312) - snapBase;
    assert(snapInk > 100);
    std::printf("[%s PASS] Test E (intentional snap): ink_px=%d\n", kArchTag, snapInk);

    // Test F: Inter-word 220 ms writing cadence + 1 s quiet replay 4-slot sync.
    const uint64_t fStallsBefore = g_ebc.stallCount;
    const uint64_t fLeaksBefore = g_ebc.staleLeakEvents;
    for (int w = 0; w < 6; ++w) {
        const float wx = 640.0f + (w % 3) * 180.0f;
        const float wy = 660.0f + (w / 3) * 80.0f;
        drawStroke(handler, wx, wy, wx + 130.0f, wy + 12.0f, 6, 14);
        // Simulate normal 220 ms inter-word pause while timer fires.
        for (int p = 0; p < 4; ++p) {
            usleep(55 * 1000);
            serviceTimerIfDue();
        }
    }
    assert(g_ebc.stallCount == fStallsBefore);
    assert(g_ebc.staleLeakEvents == fLeaksBefore);
    waitIdleMs(1550); // kQuietReplayMs (1000 ms) + GC16 completion (420 ms) + margin
    assert(g_ebc.allSlotsMatchFb());
    drawStroke(handler, 650.0f, 690.0f, 770.0f, 690.0f, 6, 14);
    waitIdleMs(120);
    assert(g_ebc.stallCount == fStallsBefore);
    assert(g_ebc.staleLeakEvents == fLeaksBefore);
    assertClean("test-F-interword-and-replay-sync");
    std::printf("[%s PASS] Test F (inter-word 220 ms cadence + 1 s quiet 4-slot sync): stalls=0 stale_leaks=0\n",
                kArchTag);

    std::printf(
        "[%s PASS] Chaos suite summary (Tests A-F): stalls=%llu max_du_stall=%lldms "
        "max_gc16_stall=%lldms overflows=%llu stale_leaks=%llu foreign=%zu\n",
        kArchTag,
        static_cast<unsigned long long>(g_ebc.stallCount),
        static_cast<long long>(g_ebc.maxHandwriteStallMs),
        static_cast<long long>(g_ebc.maxPartialStallMs),
        static_cast<unsigned long long>(g_touch.overflowCount),
        static_cast<unsigned long long>(g_ebc.staleLeakEvents),
        g_ebc.foreignBufferCount());

    // 5. Deterministic platform regression checks (ported from legacy mock).
    runPlatformRegressions(handler);

    // 6. Clean exit invariants.
    handler(kEvtExit, 0, 0);
    assert(g_attachments == 0 && g_edgeFlags[0] == 1 && g_edgeFlags[1] == 3 && g_edgeSetCalls > 0);

    std::printf(
        "[%s PASS] handwrite=%llu fast=%llu partial=%llu full=%llu wait=%llu "
        "stalls=%llu max_du_stall=%lldms max_gc16_stall=%lldms overflows=%llu "
        "stale_leaks=%llu foreign=%zu\n",
        kArchTag,
        static_cast<unsigned long long>(g_ebc.handwriteCalls),
        static_cast<unsigned long long>(g_ebc.fastCalls),
        static_cast<unsigned long long>(g_ebc.partialCalls),
        static_cast<unsigned long long>(g_ebc.fullCalls),
        static_cast<unsigned long long>(g_ebc.waitCalls),
        static_cast<unsigned long long>(g_ebc.stallCount),
        static_cast<long long>(g_ebc.maxHandwriteStallMs),
        static_cast<long long>(g_ebc.maxPartialStallMs),
        static_cast<unsigned long long>(g_touch.overflowCount),
        static_cast<unsigned long long>(g_ebc.staleLeakEvents),
        g_ebc.foreignBufferCount());
    std::fflush(stdout);
}

} // extern "C"
