#include "test_helpers.hpp"

#include "platform/display_presenter.hpp"

namespace {

using namespace inkcanvas;

// Simulated 4-buffer LIFO Rockchip /dev/ebc ring enforcing non-blocking pen,
// touch, and Partial paths, WaitForUpdateComplete only when busy on Full
// updates or resetMode(), stall detection, and concurrent 4-slot scrubbing.
struct FakeEbcPanel {
    static constexpr int kWidth = 240;
    static constexpr int kHeight = 160;
    static constexpr int kStride = 244; // padded stride (matches real RK3566)
    static constexpr uint8_t kForeignSentinel = 0x55;
    static constexpr size_t kPoolSize = 4;

    Surface8 surface;
    std::vector<uint8_t> fbMem;
    IvCanvas fb{};
    std::vector<NativeLabel> labels;
    InkViewAPI iv{};
    FrameTelemetry telemetry;

    std::array<std::vector<uint8_t>, kPoolSize> pool;
    std::array<bool, kPoolSize> poolForeign{};
    std::vector<size_t> freeSlots;
    std::vector<size_t> busySlots;

    int64_t nowMs = 1000;
    int64_t nowUs = 1000000;
    bool contactDown = false;
    bool idle = true;
    bool activeStylus = false;
    bool hasTimer = true;
    bool updateInProcess = false;
    bool inA2 = false;
    int pendingHwEvents = 0;

    int handwriteCalls = 0;
    int fastCalls = 0;
    int partialCalls = 0;
    int fullCalls = 0;
    int waitCalls = 0;
    int exitA2Calls = 0;
    int reconcileCalls = 0;
    int acquireCalls = 0;
    int releaseCalls = 0;

    std::vector<RectI> handwriteRects;
    std::vector<RectI> partialRects;
    std::vector<RectI> fastRects;
    std::vector<std::string> events;
    std::vector<uint8_t> fbAtLastWait;
    std::function<void()> onWaitHook;
    std::function<void(RefreshKind, RectI)> onSubmitHook;

    static inline FakeEbcPanel* g_active = nullptr;

    FakeEbcPanel() {
        surface.resize(kWidth, kHeight);
        surface.clear(255);
        fbMem.assign(size_t(kStride) * kHeight, 255);
        fb.width = kWidth;
        fb.height = kHeight;
        fb.scanline = kStride;
        fb.depth = 8;
        fb.addr = fbMem.data();
        resetPool();

        iv.WaitForUpdateComplete = &cbWait;
        iv.DynamicUpdateBW = &cbHandwrite;
        iv.PartialUpdateBW = &cbHandwrite;
        iv.PartialUpdateHandwrite = &cbHandwrite;
        iv.DynamicUpdateA2 = &cbFast;
        iv.PartialUpdate = &cbPartial;
        iv.FullUpdate = &cbFull;
        iv.ExitUpdateA2 = &cbExitA2;
        iv.IsUpdateInProcess = &cbIsUpdateInProcess;
        iv.IsInA2Update = &cbIsInA2;
        iv.PendingHwEventsCount = &cbPendingHwEvents;
        g_active = this;
    }

    ~FakeEbcPanel() {
        if (g_active == this) g_active = nullptr;
    }

    FakeEbcPanel(const FakeEbcPanel&) = delete;
    FakeEbcPanel& operator=(const FakeEbcPanel&) = delete;

    void resetPool() {
        for (auto& buf : pool) buf.assign(size_t(kStride) * kHeight, kForeignSentinel);
        poolForeign.fill(true);
        freeSlots = {3, 2, 1, 0};
        busySlots.clear();
    }

    void releaseBusySlots() {
        while (!busySlots.empty()) {
            freeSlots.push_back(busySlots.back());
            busySlots.pop_back();
        }
    }

    size_t foreignBufferCount() const {
        size_t count = 0;
        for (bool dirty : poolForeign)
            if (dirty) ++count;
        return count;
    }

    bool anySentinelRemaining() const {
        for (const auto& buf : pool) {
            for (int y = 0; y < kHeight; ++y) {
                for (int x = 0; x < kWidth; ++x) {
                    if (buf[size_t(y) * kStride + x] == kForeignSentinel) return true;
                }
            }
        }
        return false;
    }

    void checkSubmit(DisplayMode mode) {
        if (updateInProcess && mode == DisplayMode::Full) {
            std::fprintf(stderr, "EBC VIOLATION: mode %d submitted while updateInProcess without wait\n",
                         int(mode));
            assert(false);
        }
    }

    void copyToNextPoolSlot(int x, int y, int w, int h) {
        if (!updateInProcess) releaseBusySlots();
        if (freeSlots.empty()) releaseBusySlots();
        const size_t idx = freeSlots.back();
        freeSlots.pop_back();
        busySlots.push_back(idx);
        auto& dst = pool[idx];
        const int x0 = std::max(0, x), y0 = std::max(0, y);
        const int x1 = std::min(kWidth, x + w), y1 = std::min(kHeight, y + h);
        for (int row = y0; row < y1; ++row) {
            std::memcpy(dst.data() + size_t(row) * kStride + x0,
                        fbMem.data() + size_t(row) * kStride + x0,
                        size_t(std::max(0, x1 - x0)));
        }
        if (x0 == 0 && y0 == 0 && x1 == kWidth && y1 == kHeight)
            poolForeign[idx] = false;
    }

    DisplayPresenter::Backend backend() {
        DisplayPresenter::Backend b;
        b.iv = &iv;
        b.telemetry = &telemetry;
        b.nowMs = [this] { return nowMs; };
        b.nowUs = [this] { return nowUs; };
        b.acquireFramebuffer = [this] { ++acquireCalls; return &fb; };
        b.releaseFramebuffer = [this] { ++releaseCalls; };
        b.surface = [this] { return &surface; };
        b.nativeLabels = [this]() -> const std::vector<NativeLabel>& { return labels; };
        b.reconcileDisplay = [this] { ++reconcileCalls; };
        b.contactDown = [this] { return contactDown; };
        b.idle = [this] { return idle; };
        b.activeStylus = [this] { return activeStylus; };
        b.hasTimer = [this] { return hasTimer; };
        return b;
    }

    void advanceMs(int64_t delta) {
        nowMs += delta;
        nowUs += delta * 1000;
    }

    static void cbWait() {
        assert(g_active);
        ++g_active->waitCalls;
        g_active->fbAtLastWait = g_active->fbMem;
        g_active->updateInProcess = false;
        g_active->releaseBusySlots();
        g_active->events.emplace_back("wait");
        if (g_active->onWaitHook) g_active->onWaitHook();
    }

    static void cbHandwrite(int x, int y, int w, int h) {
        assert(g_active);
        RectI r{x, y, x + w, y + h};
        g_active->checkSubmit(DisplayMode::Handwrite);
        g_active->copyToNextPoolSlot(x, y, w, h);
        ++g_active->handwriteCalls;
        g_active->handwriteRects.push_back(r);
        g_active->inA2 = false;
        g_active->events.emplace_back("handwrite");
        if (g_active->onSubmitHook) g_active->onSubmitHook(RefreshKind::Handwrite, r);
    }

    static void cbFast(int x, int y, int w, int h) {
        assert(g_active);
        RectI r{x, y, x + w, y + h};
        g_active->checkSubmit(DisplayMode::FastA2);
        g_active->copyToNextPoolSlot(x, y, w, h);
        ++g_active->fastCalls;
        g_active->fastRects.push_back(r);
        g_active->inA2 = true;
        g_active->events.emplace_back("fast");
        if (g_active->onSubmitHook) g_active->onSubmitHook(RefreshKind::Fast, r);
    }

    static void cbPartial(int x, int y, int w, int h) {
        assert(g_active);
        RectI r{x, y, x + w, y + h};
        g_active->checkSubmit(DisplayMode::Partial);
        g_active->copyToNextPoolSlot(x, y, w, h);
        ++g_active->partialCalls;
        g_active->partialRects.push_back(r);
        g_active->inA2 = false;
        g_active->events.emplace_back("partial");
        if (g_active->onSubmitHook) g_active->onSubmitHook(RefreshKind::Partial, r);
    }

    static void cbFull() {
        assert(g_active);
        g_active->checkSubmit(DisplayMode::Full);
        g_active->copyToNextPoolSlot(0, 0, kWidth, kHeight);
        ++g_active->fullCalls;
        g_active->inA2 = false;
        g_active->events.emplace_back("full");
        if (g_active->onSubmitHook) g_active->onSubmitHook(RefreshKind::Full, {0, 0, kWidth, kHeight});
    }

    static void cbExitA2() {
        assert(g_active);
        ++g_active->exitA2Calls;
        g_active->inA2 = false;
        g_active->events.emplace_back("exitA2");
    }

    static int cbIsUpdateInProcess() {
        assert(g_active);
        return g_active->updateInProcess ? 1 : 0;
    }

    static int cbIsInA2() {
        assert(g_active);
        return g_active->inA2 ? 1 : 0;
    }

    static int cbPendingHwEvents() {
        assert(g_active);
        return g_active->pendingHwEvents;
    }
};

// 1. Startup FullUpdate and resume PartialUpdate concurrently scrub all 4 LIFO EBC buffers.
void testStartupAndResumeConcurrentlyScrubAllLifoBuffers() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());
    const RectI full{0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight};

    // Mark the driver busy during back-to-back submissions so LIFO allocates 0, 1, 2, 3.
    panel.onSubmitHook = [&](RefreshKind, RectI) { panel.updateInProcess = true; };

    presenter.schedulePoolScrub();
    assert(presenter.poolScrubPending());
    assert(DisplayPresenter::kEbcPoolScrubPasses == 4);
    assert(panel.foreignBufferCount() == 4);

    panel.surface.clear(240);
    presenter.present({RefreshKind::Full, full}, Presentation::Force);
    assert(!presenter.poolScrubPending());
    assert(panel.fullCalls == 1);
    assert(panel.partialCalls == 3);
    assert(panel.foreignBufferCount() == 0);
    assert(!panel.anySentinelRemaining());
    assert(panel.waitCalls == 0);

    // Simulate OS resume re-poisoning all 4 LIFO slots; forced resume scrubs all 4 immediately.
    panel.updateInProcess = false;
    panel.resetPool();
    assert(panel.foreignBufferCount() == 4);
    panel.partialCalls = 0;
    panel.partialRects.clear();
    presenter.schedulePoolScrub();
    presenter.present({RefreshKind::Partial, full}, Presentation::Force);
    assert(!presenter.poolScrubPending());
    assert(panel.partialCalls == 4);
    assert(panel.foreignBufferCount() == 0);
    assert(!panel.anySentinelRemaining());
    assert(panel.waitCalls == 0);

    // Extra idle ticks do not submit redundant scrub updates.
    panel.updateInProcess = false;
    panel.advanceMs(2000);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 4);
    std::puts("[PASS] DisplayPresenter: startup and resume concurrently scrub all 4 LIFO EBC buffers");
}

// 2. Settled in-app full-screen transitions scrub all 4 LIFO slots; sub-rects and Repair stay single-pass.
void testInAppFullTransitionScrubsPoolWhileSubrectDoesNot() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());
    const RectI full{0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight};
    panel.onSubmitHook = [&](RefreshKind, RectI) { panel.updateInProcess = true; };

    panel.surface.clear(248);
    presenter.present({RefreshKind::Partial, full}, Presentation::Normal);
    assert(panel.partialCalls == 4);
    assert(panel.foreignBufferCount() == 0);
    assert(!panel.anySentinelRemaining());

    // Sub-rect UI update stays single-pass.
    panel.updateInProcess = false;
    panel.partialCalls = 0;
    panel.surface.fillRect(10, 10, 50, 50, 120);
    presenter.present({RefreshKind::Partial, {10, 10, 50, 50}}, Presentation::Normal);
    assert(panel.partialCalls == 1);

    // Presentation::Repair (idle replay) stays single-pass when poolScrubPending is false.
    panel.updateInProcess = false;
    panel.partialCalls = 0;
    panel.surface.clear(250);
    presenter.present({RefreshKind::Partial, full}, Presentation::Repair);
    assert(panel.partialCalls == 1);

    // Presentation::Repaint (OS repaint) stays single-pass when poolScrubPending is false.
    panel.updateInProcess = false;
    panel.partialCalls = 0;
    panel.surface.fillRect(5, 5, 25, 25, 200);
    presenter.present({RefreshKind::Partial, full}, Presentation::Repaint);
    assert(panel.partialCalls == 1);
    std::puts("[PASS] DisplayPresenter: in-app full transition scrubs all 4 LIFO slots; sub-rect/Repair/Repaint stay 1 pass");
}

// 3. Handwrite never calls WaitForUpdateComplete (even after Partial, disjoint rects, or while busy).
void testHandwriteNeverBlocks() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    // After Partial (even with IsUpdateInProcess == 1).
    panel.surface.fillRect(10, 10, 30, 30, 128);
    presenter.present({RefreshKind::Partial, {10, 10, 30, 30}});
    panel.updateInProcess = true;

    // Disjoint strokes and badge hide (> 64 px apart).
    const std::array<RectI, 4> rects = {
        RectI{10, 10, 26, 26},
        RectI{180, 10, 210, 40},   // far badge hide
        RectI{20, 120, 36, 136},   // disjoint stroke
        RectI{190, 120, 210, 140}, // disjoint stroke
    };
    for (const auto& r : rects) {
        panel.surface.fillRect(r.x0, r.y0, r.x1, r.y1, 0);
        presenter.present({RefreshKind::Handwrite, r, HandwriteMode::Ink});
    }

    assert(panel.handwriteCalls == 4);
    assert(panel.waitCalls == 0);
    assert(presenter.lastMode() == DisplayMode::Handwrite);
    std::puts("[PASS] DisplayPresenter: Handwrite never blocks on WaitForUpdateComplete");
}

// 4. Handwrite, FastA2, and Partial never block; only Full drains when busy,
//    and slow submissions trigger stalledRecently().
void testWaitOnlyWhenBusyOnFullAndStallDetection() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    // Idle controller: zero waits across mode transitions.
    panel.surface.fillRect(10, 10, 30, 30, 0);
    presenter.present({RefreshKind::Handwrite, {10, 10, 30, 30}, HandwriteMode::Direct});
    panel.surface.fillRect(50, 50, 80, 80, 120);
    presenter.present({RefreshKind::Partial, {50, 50, 80, 80}});
    panel.surface.fillRect(90, 90, 120, 120, 64);
    presenter.present({RefreshKind::Partial, {90, 90, 120, 120}});
    assert(panel.waitCalls == 0);

    // Busy controller on FastA2 -> Partial never blocks.
    panel.contactDown = true;
    panel.updateInProcess = true;
    panel.surface.fillRect(130, 10, 160, 40, 20);
    presenter.present({RefreshKind::Fast, {130, 10, 160, 40}});
    assert(panel.waitCalls == 0);
    assert(presenter.lastMode() == DisplayMode::FastA2);

    panel.updateInProcess = true;
    panel.contactDown = false;
    panel.surface.fillRect(130, 60, 160, 90, 180);
    presenter.present({RefreshKind::Partial, {130, 60, 160, 90}}, Presentation::Force);
    assert(panel.waitCalls == 0);
    assert(panel.fbMem[size_t(70) * FakeEbcPanel::kStride + 140] == 180);

    // Busy controller on forced Partial still never blocks.
    panel.updateInProcess = true;
    panel.surface.fillRect(10, 10, 30, 30, 50);
    presenter.present({RefreshKind::Partial, {10, 10, 30, 30}}, Presentation::Force);
    assert(panel.waitCalls == 0);
    assert(panel.fbMem[size_t(15) * FakeEbcPanel::kStride + 15] == 50);

    // Busy controller on Partial -> Full drains before mutating shared RAM.
    panel.updateInProcess = true;
    const std::vector<uint8_t> fbBeforeFull = panel.fbMem;
    panel.surface.clear(200);
    presenter.present({RefreshKind::Full, {0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight}});
    assert(panel.waitCalls == 1);
    assert(panel.fbAtLastWait == fbBeforeFull);
    assert(panel.fbMem[0] == 200);
    assert(presenter.lastMode() == DisplayMode::Full);

    // Slow InkView submission (>= kStallDetectUs) sets stalledRecently() for kStallHoldoffMs.
    assert(!presenter.stalledRecently(panel.nowMs));
    panel.onSubmitHook = [&](RefreshKind, RectI) { panel.advanceMs(150); };
    panel.surface.fillRect(20, 20, 40, 40, 0);
    presenter.present({RefreshKind::Handwrite, {20, 20, 40, 40}, HandwriteMode::Direct});
    panel.onSubmitHook = nullptr;
    assert(presenter.stalledRecently(panel.nowMs));
    assert(presenter.stalledRecently(panel.nowMs + DisplayPresenter::kStallHoldoffMs - 1));
    assert(!presenter.stalledRecently(panel.nowMs + DisplayPresenter::kStallHoldoffMs));
    std::puts("[PASS] DisplayPresenter: WaitForUpdateComplete runs only when busy on Full; stall detection works");
}

// 5. flush() coalesces nearby/overlapping Partial requests while keeping distant rects separate.
void testFlushCoalescesConsecutivePartials() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    // Nearby / overlapping consecutive Partial rects coalesce into one update.
    panel.surface.fillRect(10, 10, 30, 25, 40);
    panel.surface.fillRect(25, 10, 50, 25, 80);
    panel.surface.fillRect(45, 12, 70, 28, 160);

    std::vector<RefreshRequest> queue = {
        {RefreshKind::Partial, {10, 10, 30, 25}},
        {RefreshKind::Partial, {25, 10, 50, 25}},
        {RefreshKind::Partial, {45, 12, 70, 28}},
    };
    size_t idx = 0;
    presenter.flush([&]() -> RefreshRequest {
        if (idx >= queue.size()) return {};
        return queue[idx++];
    }, false);

    assert(panel.partialCalls == 1);
    assert(panel.acquireCalls == 1);
    assert(panel.partialRects[0].x0 == 0 && panel.partialRects[0].y0 == 0 &&
           panel.partialRects[0].x1 == 80 && panel.partialRects[0].y1 == 32);
    assert(panel.fbMem[size_t(15) * FakeEbcPanel::kStride + 15] == 40);
    assert(panel.fbMem[size_t(15) * FakeEbcPanel::kStride + 35] == 80);
    assert(panel.fbMem[size_t(20) * FakeEbcPanel::kStride + 60] == 160);

    // Distant Partial rects remain separate so empty canvas between them is untouched.
    panel.partialCalls = 0;
    panel.partialRects.clear();
    panel.surface.fillRect(10, 10, 25, 25, 30);
    panel.surface.fillRect(180, 120, 210, 145, 90);
    queue = {
        {RefreshKind::Partial, {10, 10, 25, 25}},
        {RefreshKind::Partial, {180, 120, 210, 145}},
    };
    idx = 0;
    presenter.flush([&]() -> RefreshRequest {
        if (idx >= queue.size()) return {};
        return queue[idx++];
    }, false);
    assert(panel.partialCalls == 2);
    assert(panel.partialRects[0].x0 == 0 && panel.partialRects[0].x1 == 32 &&
           panel.partialRects[1].x0 == 176 && panel.partialRects[1].x1 == 224);

    // Mixed Partial + Handwrite + Partial sequence flushes in order.
    panel.partialCalls = 0;
    panel.handwriteCalls = 0;
    panel.surface.fillRect(20, 20, 30, 30, 10);
    panel.surface.fillRect(30, 20, 40, 30, 20);
    panel.surface.fillRect(60, 60, 70, 70, 0);
    panel.surface.fillRect(150, 130, 160, 140, 50);
    panel.surface.fillRect(160, 130, 170, 140, 60);
    queue = {
        {RefreshKind::Partial, {20, 20, 30, 30}},
        {RefreshKind::Partial, {30, 20, 40, 30}},
        {RefreshKind::Handwrite, {60, 60, 70, 70}, HandwriteMode::Direct},
        {RefreshKind::Partial, {150, 130, 160, 140}},
        {RefreshKind::Partial, {160, 130, 170, 140}},
    };
    idx = 0;
    presenter.flush([&]() -> RefreshRequest {
        if (idx >= queue.size()) return {};
        return queue[idx++];
    }, false);
    assert(panel.partialCalls == 2);
    assert(panel.handwriteCalls == 1);
    std::puts("[PASS] DisplayPresenter: flush() coalesces nearby Partial requests and keeps distant ones separate");
}

// 6. Busy deferral holds settled Partial updates without mutating RAM until release or timeout.
void testBusyDeferralReleaseAndTimeout() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    panel.updateInProcess = true;
    panel.surface.fillRect(10, 10, 30, 30, 90);
    panel.surface.fillRect(50, 50, 70, 70, 110);
    presenter.present({RefreshKind::Partial, {10, 10, 30, 30}});
    panel.advanceMs(50);
    presenter.present({RefreshKind::Partial, {50, 50, 70, 70}});

    assert(panel.partialCalls == 0);
    assert(panel.acquireCalls == 0);
    assert(panel.fbMem[size_t(15) * FakeEbcPanel::kStride + 15] == 255);
    assert(panel.fbMem[size_t(55) * FakeEbcPanel::kStride + 55] == 255);
    assert(presenter.tickDelay() == 10);

    panel.advanceMs(100);
    presenter.settle();
    assert(panel.partialCalls == 0);

    panel.updateInProcess = false;
    panel.advanceMs(20);
    presenter.settle();
    assert(panel.partialCalls == 1);
    assert(panel.partialRects[0].x0 == 0 && panel.partialRects[0].y0 == 0 &&
           panel.partialRects[0].x1 == 80 && panel.partialRects[0].y1 == 80);
    assert(panel.fbMem[size_t(15) * FakeEbcPanel::kStride + 15] == 90);
    assert(panel.fbMem[size_t(55) * FakeEbcPanel::kStride + 55] == 110);

    // Controller stays busy past kBusyDeferLimitMs -> emits without blocking wait.
    panel.updateInProcess = true;
    panel.surface.fillRect(80, 80, 100, 100, 70);
    presenter.present({RefreshKind::Partial, {80, 80, 100, 100}});
    assert(panel.partialCalls == 1);
    assert(panel.fbMem[size_t(85) * FakeEbcPanel::kStride + 85] == 255);

    panel.advanceMs(DisplayPresenter::kBusyDeferLimitMs - 1);
    presenter.settle();
    assert(panel.partialCalls == 1);

    panel.advanceMs(1);
    presenter.settle();
    assert(panel.partialCalls == 2);
    assert(panel.waitCalls == 0);
    assert(panel.partialRects[1].contains(85, 85));
    assert(panel.fbMem[size_t(85) * FakeEbcPanel::kStride + 85] == 70);
    std::puts("[PASS] DisplayPresenter: busy deferral holds settled Partial until release or timeout");
}

// 7. Pen-lift leadDamage restores in HandwriteMode::Restore (no Handwrite -> Partial collision).
void testPenLiftLeadRestoresInHandwriteMode() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    panel.activeStylus = true;
    panel.contactDown = true;
    panel.surface.fillRect(40, 40, 44, 44, 0);
    PenLead lead{{43.0f, 42.0f}, {50.0f, 42.0f}, 2.0f};
    presenter.present({RefreshKind::Handwrite, {40, 40, 44, 44}, HandwriteMode::Ink, lead});
    assert(panel.handwriteCalls == 1);
    assert(panel.partialCalls == 0);
    assert(panel.waitCalls == 0);
    assert(panel.fbMem[size_t(42) * FakeEbcPanel::kStride + 49] == 0);
    assert(panel.surface.pixels[size_t(42) * FakeEbcPanel::kWidth + 49] == 255);

    panel.activeStylus = false;
    panel.contactDown = false;
    presenter.settle();

    assert(panel.partialCalls == 0);
    assert(panel.handwriteCalls == 2);
    assert(panel.waitCalls == 0);
    assert(presenter.lastMode() == DisplayMode::Handwrite);
    assert(panel.fbMem[size_t(42) * FakeEbcPanel::kStride + 49] == 255);
    std::puts("[PASS] DisplayPresenter: pen-lift leadDamage restores in Handwrite mode");
}

// 8. resetMode() drains only when IsUpdateInProcess() is true and resets lastMode() to Idle.
void testResetModeDrainsOnlyWhenBusy() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    presenter.resetMode();
    assert(panel.waitCalls == 0);
    assert(presenter.lastMode() == DisplayMode::Idle);

    // Idle controller: resetMode() clears state without blocking.
    panel.surface.fillRect(10, 10, 20, 20, 0);
    presenter.present({RefreshKind::Handwrite, {10, 10, 20, 20}, HandwriteMode::Direct});
    assert(presenter.lastMode() == DisplayMode::Handwrite);
    presenter.resetMode();
    assert(panel.waitCalls == 0);
    assert(presenter.lastMode() == DisplayMode::Idle);

    // Busy controller: resetMode() drains via WaitForUpdateComplete.
    panel.updateInProcess = true;
    panel.contactDown = true;
    panel.surface.fillRect(20, 20, 40, 40, 30);
    presenter.present({RefreshKind::Fast, {20, 20, 40, 40}});
    assert(presenter.lastMode() == DisplayMode::FastA2);
    presenter.resetMode();
    assert(panel.waitCalls == 1);
    assert(presenter.lastMode() == DisplayMode::Idle);
    std::puts("[PASS] DisplayPresenter: resetMode() drains only when busy and resets to Idle");
}

// 9. serviceIdle() submits at most 1 repair region per idle tick.
void testServiceIdleSubmitsOneRepairPerTick() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());

    const std::array<RectI, 3> patches = {
        RectI{10, 10, 26, 22},
        RectI{110, 70, 126, 82},
        RectI{200, 130, 216, 142},
    };
    for (const auto& r : patches) {
        panel.surface.fillRect(r.x0, r.y0, r.x1, r.y1, 128);
        presenter.present({RefreshKind::Handwrite, r, HandwriteMode::Ink});
    }
    assert(panel.handwriteCalls == 3);
    assert(panel.partialCalls == 0);
    for (const auto& hr : panel.handwriteRects) {
        assert(hr.x0 % DisplayPresenter::kEbcRectAlign == 0);
        assert(hr.y0 % DisplayPresenter::kEbcRectAlign == 0);
        assert(hr.x1 % DisplayPresenter::kEbcRectAlign == 0 || hr.x1 == FakeEbcPanel::kWidth);
        assert(hr.y1 % DisplayPresenter::kEbcRectAlign == 0 || hr.y1 == FakeEbcPanel::kHeight);
    }

    panel.advanceMs(InkPreview::kSettleDelayMs - 1);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 0);

    panel.advanceMs(1);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 1);
    assert(panel.partialRects[0].width() < FakeEbcPanel::kWidth);
    assert(panel.partialRects[0].height() < FakeEbcPanel::kHeight);

    panel.advanceMs(80);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 2);

    panel.advanceMs(80);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 3);

    panel.advanceMs(80);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 3);

    for (const auto& r : patches) {
        assert(panel.fbMem[size_t(r.y0 + 4) * FakeEbcPanel::kStride + r.x0 + 4] == 128);
    }
    std::puts("[PASS] DisplayPresenter: serviceIdle() submits at most 1 repair region per tick");
}

// 10. Spurious Repaint while busy does not widen pendingPartial_; non-ink HandwriteMode::Restore
//     defers while busy while HandwriteMode::Ink still submits immediately.
void testRepaintDoesNotWidenAndRestoreDefersWhenBusy() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());
    const RectI full{0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight};

    panel.updateInProcess = true;
    panel.surface.fillRect(10, 10, 30, 30, 100);
    presenter.present({RefreshKind::Partial, {10, 10, 30, 30}}, Presentation::Normal);
    presenter.present({RefreshKind::Partial, full}, Presentation::Repaint);

    panel.updateInProcess = false;
    presenter.settle();
    assert(panel.partialCalls == 1);
    assert(panel.partialRects[0].x0 == 0 && panel.partialRects[0].y0 == 0 &&
           panel.partialRects[0].x1 == 32 && panel.partialRects[0].y1 == 32);

    // Non-ink HandwriteMode::Restore defers while GC16/Partial is active,
    // and submits immediately when only DU (Handwrite) is active.
    panel.updateInProcess = true;
    panel.contactDown = true;
    panel.activeStylus = true;
    panel.surface.fillRect(180, 120, 210, 145, 220);
    presenter.present({RefreshKind::Handwrite, {180, 120, 210, 145}, HandwriteMode::Restore},
                      Presentation::Normal);
    assert(panel.handwriteCalls == 0);

    panel.surface.fillRect(40, 40, 46, 46, 0);
    presenter.present({RefreshKind::Handwrite, {40, 40, 46, 46}, HandwriteMode::Ink},
                      Presentation::Normal);
    assert(panel.handwriteCalls == 1);
    assert(panel.waitCalls == 0);

    // Now lastMode_ is Handwrite: Restore must NOT defer into pendingPartials_.
    panel.surface.fillRect(140, 100, 160, 120, 220);
    presenter.present({RefreshKind::Handwrite, {140, 100, 160, 120}, HandwriteMode::Restore},
                      Presentation::Normal);
    assert(panel.handwriteCalls == 2);

    panel.contactDown = false;
    panel.activeStylus = false;
    panel.updateInProcess = false;
    presenter.settle();
    assert(panel.partialCalls == 2);
    assert(panel.partialRects[1].x0 == 176 && panel.partialRects[1].x1 == 224);

    // Distant deferred Partial rects release separately instead of spanning empty canvas.
    panel.partialCalls = 0;
    panel.partialRects.clear();
    panel.updateInProcess = true;
    panel.surface.fillRect(10, 10, 30, 30, 60);
    panel.surface.fillRect(180, 120, 210, 145, 90);
    presenter.present({RefreshKind::Partial, {10, 10, 30, 30}}, Presentation::Normal);
    presenter.present({RefreshKind::Partial, {180, 120, 210, 145}}, Presentation::Normal);
    assert(panel.partialCalls == 0);
    panel.updateInProcess = false;
    presenter.settle();
    assert(panel.partialCalls == 2);
    assert(panel.partialRects[0].x1 == 32 && panel.partialRects[1].x0 == 176);
    std::puts("[PASS] DisplayPresenter: Repaint preserves queued rect, Restore defers, distant deferred rects stay separate");
}

void testPendingFullFlushBeforeInkAndIdleDirectDefer() {
    FakeEbcPanel panel;
    DisplayPresenter presenter(panel.backend());
    const RectI full{0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight};
    panel.onSubmitHook = [&](RefreshKind, RectI) { panel.updateInProcess = true; };

    // 1. A deferred full-screen Home -> Canvas update in pendingPartials_ must flush
    //    (and scrub all 4 LIFO slots) BEFORE a Handwrite stroke paints onto fbMem.
    panel.fbMem.assign(size_t(FakeEbcPanel::kStride) * FakeEbcPanel::kHeight, 40);
    panel.surface.fillRect(0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight, 255);
    panel.updateInProcess = true;
    panel.contactDown = false;
    panel.idle = true;
    presenter.present({RefreshKind::Partial, full}, Presentation::Normal);
    assert(panel.partialCalls == 0);
    assert(presenter.tickDelay() == DisplayPresenter::kActiveTickMs);
    assert(DisplayPresenter::kBusyDeferLimitMs == 250);

    panel.contactDown = true;
    panel.idle = false;
    panel.activeStylus = true;
    panel.surface.fillRect(50, 50, 56, 56, 0);
    PenLead lead{{55.0f, 52.0f}, {62.0f, 52.0f}, 2.0f};
    presenter.present({RefreshKind::Handwrite, {50, 50, 56, 56}, HandwriteMode::Ink, lead},
                      Presentation::Normal);
    assert(panel.partialCalls == 4);
    assert(panel.foreignBufferCount() == 0);
    assert(panel.partialRects[0].width() == FakeEbcPanel::kWidth &&
           panel.partialRects[0].height() == FakeEbcPanel::kHeight);
    assert(panel.fbMem[size_t(10) * FakeEbcPanel::kStride + 10] == 255);
    assert(panel.fbMem[size_t(52) * FakeEbcPanel::kStride + 52] == 0);
    assert(panel.handwriteCalls == 0);
    panel.activeStylus = false;
    panel.contactDown = false;
    panel.idle = true;

    // 2. Idle HandwriteMode::Direct chrome restore defers while GC16/Partial is active
    //    and releases cleanly in settle().
    panel.partialCalls = 0;
    panel.partialRects.clear();
    panel.handwriteCalls = 0;
    panel.updateInProcess = true;
    panel.surface.fillRect(180, 120, 210, 150, 180);
    presenter.present({RefreshKind::Handwrite, {180, 120, 210, 150}, HandwriteMode::Direct},
                      Presentation::Normal);
    assert(panel.handwriteCalls == 0);
    assert(panel.partialCalls == 0);
    assert(presenter.tickDelay() == DisplayPresenter::kActiveTickMs);
    panel.updateInProcess = false;
    presenter.settle();
    assert(panel.handwriteCalls == 0);
    assert(panel.partialCalls == 1);
    assert(panel.partialRects[0].x0 == 176 && panel.partialRects[0].x1 == 224);
    assert(panel.fbMem[size_t(130) * FakeEbcPanel::kStride + 190] == 180);

    // 3. Settled in-app full-screen Partial concurrently scrubs all 4 slots immediately.
    panel.updateInProcess = false;
    panel.resetPool();
    panel.partialCalls = 0;
    panel.surface.fillRect(0, 0, FakeEbcPanel::kWidth, FakeEbcPanel::kHeight, 248);
    presenter.present({RefreshKind::Partial, full}, Presentation::Normal);
    assert(panel.partialCalls == 4 && panel.foreignBufferCount() == 0);

    // 4. kQuietReplayMs triggers a full-page 4-slot sync so secondary LIFO slots
    //    cannot remain stuck on an earlier blank canvas.
    panel.updateInProcess = false;
    panel.resetPool();
    panel.partialCalls = 0;
    panel.contactDown = true;
    panel.idle = false;
    panel.surface.fillRect(20, 20, 36, 36, 0);
    presenter.present({RefreshKind::Handwrite, {20, 20, 36, 36}, HandwriteMode::Ink});
    panel.contactDown = false;
    panel.idle = true;
    panel.updateInProcess = false;
    panel.advanceMs(DisplayPresenter::kQuietReplayMs);
    presenter.serviceIdle(panel.nowMs);
    assert(panel.partialCalls == 4 && panel.foreignBufferCount() == 0);
    std::puts("[PASS] DisplayPresenter: pending full flush before ink, idle Direct defer, 16-px align, and quiet 4-slot sync");
}

} // namespace

void runDisplayPresenterTests() {
    testStartupAndResumeConcurrentlyScrubAllLifoBuffers();
    testInAppFullTransitionScrubsPoolWhileSubrectDoesNot();
    testHandwriteNeverBlocks();
    testWaitOnlyWhenBusyOnFullAndStallDetection();
    testFlushCoalescesConsecutivePartials();
    testBusyDeferralReleaseAndTimeout();
    testPenLiftLeadRestoresInHandwriteMode();
    testResetModeDrainsOnlyWhenBusy();
    testServiceIdleSubmitsOneRepairPerTick();
    testRepaintDoesNotWidenAndRestoreDefersWhenBusy();
    testPendingFullFlushBeforeInkAndIdleDirectDefer();
}
