#include "test_helpers.hpp"

namespace {

using namespace inkcanvas;

static void testDenseNavigationAtWorldEdges() {
    TestDirectory dir;
    InkCanvasApp app;
    app.init(1404, 1872, dir.path);
    app.ui.hint.clear();
    app.ui.tool = art::Move;
    for (int i = 0; i < 12000; ++i) {
        float x = float(i * 7301 % 5000000 - 2500000);
        float y = float(i * 8879 % 6000000 - 3000000);
        Stroke s;
        s.points = {{x,y}, {x + 25,y + 40}};
        app.canvas.addStroke(std::move(s), false);
    }

    Stroke wide;
    wide.tool = ToolType::Highlighter;
    wide.base_width = Stroke::maxWidth;
    wide.points = {{-95000000, 50}, {95000000, 51}};
    uint32_t wideID = app.canvas.addStroke(std::move(wide));
    const RectF wideBounds = app.canvas.contentBounds();
    assert(wideBounds.x1 > 95000000 && wideBounds.x0 < -95000000);
    assert(app.canvas.undo() && app.canvas.contentBounds().x1 < 2500000);
    assert(app.canvas.redo() && app.canvas.contentBounds().x0 == wideBounds.x0);
    app.canvas.camera = {-100, 0, Camera::kMaxZoom};
    app.rebuildFull();
    assert(app.surface.pixels[300 * app.surface.width + 600] < 255);

    int64_t t = 1000;
    const float edge = std::nextafter(Camera::kWorldLimit, 0.0f);
    for (float direction : {-1.0f, 1.0f}) {
        auto& cam = app.canvas.camera;
        cam = {direction * (edge - 14000), 0, Camera::kMinZoom};
        app.rebuildFull();
        app.consumeRefresh();
        auto pan = [&](float x) {
            app.onPointerFrame({{0, true, x, 800, 2048, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
            t += 90;
            return app.consumeRefresh();
        };
        const float from = direction > 0 ? 1320 : 80;
        const float to = direction > 0 ? 80 : 1320;
        pan(from);
        assert(pan(to).kind == RefreshKind::Fast);
        app.onPointerFrame({}, t);
        t += 90;
        app.consumeRefresh();
        // A second swipe reaches the negative edge; further swipes must not rerender.
        pan(from);
        pan(to);
        app.onPointerFrame({}, t);
        t += 90;
        app.consumeRefresh();
        float stop = cam.x;
        pan(from);
        assert(pan(to).rect.empty());
        app.onPointerFrame({}, t);
        t += 90;
        assert(cam.x == stop);
        auto view = cam.visibleWorld(app.surface.width, app.surface.height);
        assert(Storage::saneCoord(view.x0) && Storage::saneCoord(view.x1));
        const Camera fine{direction * (edge - 300), 0, Camera::kMaxZoom};
        const float step = (fine.screenToWorld(701, 0).x - fine.screenToWorld(700, 0).x) * Camera::kMaxZoom;
        assert(std::abs(step - 1) < 0.25f);
        assert(app.forceSave());
        auto saved = loadSavedCanvas(dir.path);
        assert(saved.camera.x == cam.x && saved.findStroke(wideID));
        pan(to);
        assert(pan(from).kind == RefreshKind::Fast);
        app.onPointerFrame({}, t);
        t += 90;
        assert(cam.x != stop);
    }

    app.canvas.camera = {};
    app.rebuildFull();
    app.consumeRefresh();
    auto move = [&](float x, int64_t now) {
        app.onPointerFrame({{0, true, x, 800, 2048, 0, 0, InputDevKind::Digitizer, kToolPen, now}}, now);
        return app.consumeRefresh();
    };
    move(800, t);
    assert(move(780, t + 10).kind == RefreshKind::Fast);
    assert(move(760, t + 20).rect.empty());
    app.onTick(t + 100);
    assert(app.consumeRefresh().kind == RefreshKind::Fast);
    assert(move(740, t + 105).rect.empty());
    assert(move(720, t + 120).kind == RefreshKind::Fast);
    const Camera finalCamera = app.canvas.camera;
    app.onPointerFrame({}, t + 125);
    assert(app.consumeRefresh().kind == RefreshKind::Partial);
    assert(app.canvas.camera.x == finalCamera.x && finalCamera.x == 80.0f);
    std::puts("[PASS] 12,000-stroke note, extreme highlighter, both pan limits and save/reopen");
}

static void testCancellationInvariantAndErasureRollback() {
    Canvas canvas;
    Stroke source;
    source.points = {{0, 0}, {100, 0}};
    const uint32_t id = canvas.addStroke(std::move(source), false);
    canvas.dirty_flag = false;
    Canvas::Erasure erasure;
    canvas.eraseBatch(erasure, {{50, 0}}, 12.0f, false);
    assert(canvas.findStroke(id) == nullptr);
    canvas.cancelErasure(erasure);
    assert(canvas.findStroke(id) != nullptr);
    assert(!canvas.dirty_flag);
    canvas.dirty_flag = true;
    Canvas::Erasure dirtyErasure;
    canvas.eraseBatch(dirtyErasure, {{50, 0}}, 12.0f, false);
    canvas.cancelErasure(dirtyErasure);
    assert(canvas.findStroke(id) != nullptr && canvas.dirty_flag);

    TestDirectory dir;
    InkCanvasApp app;
    app.init(1404, 1872, dir.path);
    app.ui.tool = art::Move;
    auto finger = [](int slot, Vec2 p, int64_t now) {
        return PointerSample{slot, true, p.x, p.y, 0, 0, 0, InputDevKind::Capacitive, 0, now};
    };
    auto pen = [](float x, float y, int64_t now) {
        return PointerSample{0, true, x, y, 2400, 0, 0, InputDevKind::Digitizer, kToolPen, now};
    };
    const Camera before = app.canvas.camera;
    app.onPointerFrame({finger(0, {400, 500}, 100)}, 100);
    app.onPointerFrame({finger(0, {400, 500}, 120), finger(1, {600, 500}, 120)}, 120);
    app.onPointerFrame({finger(0, {350, 540}, 140), finger(1, {550, 540}, 140)}, 140);
    app.onPointerCancel();
    assert(app.canvas.camera.x == before.x && app.canvas.camera.y == before.y &&
           app.canvas.camera.zoom == before.zoom);

    InkCanvasApp suspended;
    suspended.init(1404, 1872, dir.path);
    suspended.ui.tool = art::Move;
    const Camera savedCamera = suspended.canvas.camera;
    suspended.onPointerFrame({finger(0, {400, 500}, 150)}, 150);
    suspended.onPointerFrame({finger(0, {400, 500}, 170), finger(1, {600, 500}, 170)}, 170);
    suspended.onPointerFrame({finger(0, {350, 540}, 190), finger(1, {550, 540}, 190)}, 190);
    suspended.suspend();
    auto savedAfterSuspend = loadSavedCanvas(dir.path);
    assert(savedAfterSuspend.camera.x == savedCamera.x && savedAfterSuspend.camera.y == savedCamera.y &&
           savedAfterSuspend.camera.zoom == savedCamera.zoom);

    InkCanvasApp continuous;
    continuous.init(1404, 1872, dir.path);
    continuous.ui.tool = art::Move;
    const Camera continuousStart = continuous.canvas.camera;
    continuous.onPointerFrame({finger(0, {400, 500}, 250)}, 250);
    continuous.onPointerFrame({finger(0, {340, 540}, 270)}, 270);
    continuous.onPointerFrame({finger(0, {340, 540}, 290), finger(1, {540, 540}, 290)}, 290);
    continuous.onPointerFrame({finger(0, {300, 580}, 310), finger(1, {500, 580}, 310)}, 310);
    continuous.onPointerCancel();
    assert(continuous.canvas.camera.x == continuousStart.x &&
           continuous.canvas.camera.y == continuousStart.y &&
           continuous.canvas.camera.zoom == continuousStart.zoom &&
           !continuous.canvas.dirty_flag);
    continuous.suspend();
    NotebookDocument continuousDocument;
    assert(Storage::loadDocument(std::string(dir.path) + "/notebook_1.indb", continuousDocument));
    assert(continuousDocument.activePage()->canvas.camera.x == continuousStart.x &&
           continuousDocument.activePage()->canvas.camera.y == continuousStart.y);

    InkCanvasApp draftApp;
    draftApp.init(1404, 1872, dir.path);
    BoardItem accepted{{320, 320}, 1, "Accepted", labelBitmap("Accepted")};
    assert(draftApp.canvas.changeItem(0, &accepted));
    draftApp.ui.panel = Controls::Panel::Pick;
    draftApp.rebuildFull();
    const auto acceptedBox = draftApp.canvas.items[0].screen(draftApp.canvas.camera);
    const Vec2 acceptedCenter{float((acceptedBox.x0 + acceptedBox.x1) / 2),
                              float((acceptedBox.y0 + acceptedBox.y1) / 2)};
    draftApp.onPointerFrame({pen(acceptedCenter.x, acceptedCenter.y, 350)}, 350);
    draftApp.onPointerFrame({}, 370);
    assert(draftApp.ui.panel == Controls::Panel::Place);
    const Vec2 acceptedOrigin = draftApp.canvas.items[0].origin;
    draftApp.onPointerFrame({pen(acceptedCenter.x, acceptedCenter.y, 390)}, 390);
    draftApp.onPointerFrame({pen(acceptedCenter.x + 80, acceptedCenter.y + 40, 410)}, 410);
    draftApp.onPointerCancel();
    assert(draftApp.ui.panel == Controls::Panel::Place &&
           draftApp.canvas.items[0].origin.x == acceptedOrigin.x &&
           draftApp.canvas.items[0].origin.y == acceptedOrigin.y);

    app.ui.tool = art::Pen;
    app.onPointerFrame({pen(200, 200, 200)}, 200);
    app.onPointerCancel(true);
    app.onPointerFrame({pen(260, 260, 220)}, 220);
    app.onPointerFrame({PointerSample{0, false, 260, 260, 0, 0, 0, InputDevKind::Digitizer, 0, 240}}, 240);
    assert(app.canvas.strokeCount() == 0);
    app.onPointerFrame({pen(300, 300, 300)}, 300);
    app.onPointerFrame({}, 320);
    assert(app.canvas.strokeCount() == 1);
    std::puts("[PASS] Cancellation restores navigation, rejects stale contacts and rolls back erasure");
}

static void testPointerCancelDiscardsActiveGesture() {
    TestDirectory temp;
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);

    auto pen = [](float x, float y, int64_t now) {
        return PointerSample{0, true, x, y, 2400, 0, 0, InputDevKind::Digitizer, kToolPen, now};
    };
    app.onPointerFrame({pen(200, 200, 100)}, 100);
    app.onPointerFrame({pen(260, 260, 120)}, 120);
    assert(app.canvas.strokeCount() == 0);

    app.onPointerCancel();
    assert(app.canvas.strokeCount() == 0);
    assert(app.idle() && !app.activeStylus());

    // A normal pointer-up still commits the gesture, so cancellation does
    // not accidentally disable the ordinary input path.
    app.onPointerFrame({pen(300, 300, 200)}, 200);
    app.onPointerFrame({}, 220);
    assert(app.canvas.strokeCount() == 1);
    std::puts("[PASS] Pointer cancellation discards partial gestures");
}

static void testPenHandoffPreservesCanvasRefresh() {
    auto finger = [](int slot, float x, float y, int64_t now) {
        return PointerSample{slot, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, now};
    };
    auto pen = [](int64_t now) {
        return PointerSample{0, true, 600, 700, 3000, 0, 0, InputDevKind::Digitizer, kToolPen, now};
    };
    for (int64_t handoff : {150, 350}) {
        TestDirectory dir;
        InkCanvasApp app;
        app.init(1404, 1872, dir.path);
        app.ui.fingerDraws = false;
        const auto start = app.canvas.camera;
        app.consumeRefresh();
        app.onPointerFrame({finger(0, 400, 500, 100), finger(1, 700, 500, 100)}, 100);
        app.onPointerFrame({finger(0, 460, 500, 130), finger(1, 760, 500, 130)}, 130);
        assert(app.consumeRefresh().kind == RefreshKind::Fast);
        const auto moved = app.canvas.camera;
        assert(moved.x != start.x);
        app.onPointerFrame({pen(handoff), finger(1, 760, 500, handoff)}, handoff);
        assert(app.consumeRefresh().kind == RefreshKind::Partial);
        assert(app.canvas.camera.x == (handoff == 150 ? start.x : moved.x));
    }

    TestDirectory dir;
    InkCanvasApp app;
    app.init(1404, 1872, dir.path);
    app.ui.fingerDraws = true;
    Stroke gray;
    gray.points = {{250, 400}, {450, 400}};
    gray.base_width = 12;
    gray.gray = 128;
    app.canvas.addStroke(gray);
    app.rebuildFull();
    app.consumeRefresh();
    auto pixel = [&] { return app.surface.pixels[400*app.surface.width+350]; };
    const auto original = pixel();
    assert(original > 0 && original < 255);
    app.onPointerFrame({finger(1, 350, 400, 100)}, 100);
    assert(app.consumeRefresh().kind == RefreshKind::Handwrite && pixel() < original);
    app.onPointerFrame({pen(130), finger(1, 350, 400, 130)}, 130);
    const auto refresh = app.consumeRefresh();
    assert(refresh.kind == RefreshKind::Partial && refresh.rect.contains(350, 400) &&
           refresh.rect.contains(600, 700) && pixel() == original);
    std::puts("[PASS] Pen handoff settles a pan or canceled finger ink without waiting for lift");
}

static void testRotatedPalmContacts(bool fingerDrawing) {
    for (int turn = 0; turn < 4; ++turn) {
        TestDirectory temp;
        InkCanvasApp app;
        const int w = turn % 2 ? 1872 : 1404, h = turn % 2 ? 1404 : 1872;
        Storage::writeTextAtomic(std::string(temp.path) + "/finger-draws", fingerDrawing ? "1" : "0");
        app.init(w, h, temp.path);
        app.ui.hint.clear();
        int64_t t = 500;
        auto at = [&](int slot, float x, float y) {
            for (int i = 0; i < turn; ++i) {
                float old = x;
                x = -y;
                y = old;
            }
            return PointerSample{slot, true, w/2+x, h/2+y, 0, 0, 0, InputDevKind::Capacitive, 0, t};
        };
        auto pen = at(0, -250, -300);
        pen.dev = InputDevKind::Digitizer;
        pen.tools = kToolPen;
        pen.pressure = 2000;
        auto pair = [&](int elapsed, float x, float y) {
            app.onPointerFrame({at(1, x, 0), at(2, y, 0)}, t + elapsed);
        };
        auto release = [&](int elapsed) {
            app.onPointerFrame({}, t + elapsed);
            app.onTick(t + elapsed + 100);
            t += elapsed + 400;
        };
        app.onPointerFrame({pen}, t);
        release(40);
        assert(app.ui.fingerDraws == fingerDrawing);
        pair(0, 0, 45);                         // Split contact
        pair(60, 30, 230);
        release(100);
        pair(0, 0, 205);                        // Brief contact
        release(14);
        pair(0, 0, 205);                        // One contact drifts
        pair(45, 80, 207);
        release(100);
        app.onPointerFrame({at(1, 0, 0)}, t);   // Late second contact
        pair(200, 0, 205);
        release(235);
        pair(0, 0, 205);                        // Recycled slot
        app.onPointerFrame({at(2, 205, 0)}, t + 45);
        pair(55, 0, 205);
        release(90);
        pair(0, 0, 205);                        // Hand lifts just before writing
        app.onPointerFrame({}, t + 65);
        app.onPointerFrame({pen}, t + 95);
        release(130);
        assert(app.canvas.strokeCount() == 2);
        pair(0, 0, 205);
        pair(45, 70, 275);
        assert(app.consumeRefresh().kind != RefreshKind::None);
        app.onPointerFrame({pen, at(1, 70, 0), at(2, 275, 0)}, t + 95);
        release(125);
        assert(app.canvas.strokeCount() == 3);
        assert(app.canvas.camera.x == 0 && app.canvas.camera.y == 0 && app.canvas.camera.zoom == 1);
        pair(0, 0, 205);
        release(85);
        assert(app.canvas.strokeCount() == 2);
        app.onPointerFrame({at(1, 0, 0), at(2, 150, 0), at(3, 300, 0)}, t);
        release(85);
        assert(app.canvas.strokeCount() == 3);
        app.consumeRefresh();
        pair(0, 0, 205);
        pair(40, -60, 265);
        assert(app.consumeRefresh().kind == RefreshKind::Fast);
        assert(app.canvas.camera.zoom > 1.5f);
        auto map = app.ui.miniMapRect();
        int white = 0, black = 0;
        for (int y = app.ui.layout.topY(214); y < app.ui.layout.topY(246); ++y)
            for (int x = map.x0 + 20; x < map.x1 - 20; ++x) {
                auto gray = app.surface.pixels[y*w+x];
                white += gray == 255;
                black += gray == 0;
            }
        assert(white > 10 && black > 100);
        release(100);
        app.consumeRefresh();
        auto final = app.surface.pixels;
        app.rebuildFull();
        assert(app.surface.pixels == final);
        assert(app.canvas.strokeCount() == 3);
        // A wide start must allow zoom-out even with a short thumb stroke.
        float before = app.canvas.camera.zoom;
        pair(0, -475, 475);
        pair(45, -465, 250);
        release(110);
        assert(std::abs(app.canvas.camera.zoom - before * 715/950) < 0.001f);
        before = app.canvas.camera.zoom;
        app.onPointerFrame({at(1, -100, 0)}, t);
        pair(170, -100, 100);
        pair(215, -85, 85);
        release(280);
        assert(std::abs(app.canvas.camera.zoom - before * 0.85f) < 0.001f);
        before = app.canvas.camera.zoom;
        pair(0, -200, 200);
        pair(30, -200, 165);
        pair(60, -200, 120);
        assert(app.canvas.camera.zoom == before);
        pair(90, -200, 80);
        release(140);
        assert(std::abs(app.canvas.camera.zoom - before * 0.7f) < 0.001f);
        pair(0, -460, 460);
        release(80);
        assert(app.canvas.strokeCount() == 3);
        pair(0, 0, 205);
        app.resize(h, w);
        release(90);
        assert(app.canvas.strokeCount() == 3);
    }
    std::printf("[PASS] Palm rejection, finger drawing (%s), history and zoom display in four rotations\n",
                fingerDrawing ? "on" : "off");
}

static void testUnifiedGesturesAndPalmRejection() {
    TestDirectory temp;
    std::string dir = temp.path;

    InkCanvasApp app;
    app.init(1404, 1872, dir);
    int64_t t = 1000;

    // The stylus draws while the palm is ignored.
    for (int i = 0; i < 8; ++i) {
        app.onPointerFrame({
            {0, true, 300.0f + i * 20, 400.0f, 2200, 0, 0, InputDevKind::Digitizer, kToolPen, t},
            {1, true, 900.0f, 1100.0f, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        }, t);
        t += 16;
    }
    // Pen lift doesn't turn a resting palm into input.
    app.onPointerFrame({{1, true, 905.0f, 1105.0f, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 50;
    app.onPointerFrame({{1, true, 940.0f, 1130.0f, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    assert(app.canvas.strokeCount() == 1);
    assert(app.canvas.camera.x == 0.0f && app.canvas.camera.y == 0.0f);

    // Lift the palm and wait out the 220 ms cooldown.
    app.onPointerFrame({}, t);
    t += 300;

    // Tap with two fingers to undo.
    app.onPointerFrame({
        {0, true, 400, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {1, true, 600, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
    }, t);
    t += 80;
    app.onPointerFrame({}, t);
    app.onTick(t + 80);
    assert(app.canvas.strokeCount() == 0);

    // Tap with three fingers to redo.
    t += 100;
    app.onPointerFrame({
        {0, true, 400, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {1, true, 550, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {2, true, 700, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
    }, t);
    t += 80;
    app.onPointerFrame({}, t);
    app.onTick(t + 80);
    assert(app.canvas.strokeCount() == 1);

    // Pinch with two fingers to zoom.
    t += 100;
    app.onPointerFrame({
        {0, true, 400, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {1, true, 600, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t},
    }, t);
    t += 40;
    app.onPointerFrame({
        {0, true, 300, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {1, true, 700, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t},
    }, t);
    t += 40;
    app.onPointerFrame({}, t);
    assert(app.canvas.camera.zoom > 1.5f);

    // Once a stylus is seen, ignore a resting hand but allow a two-finger pan.
    float oldX = app.canvas.camera.x;
    t += 100;
    app.onPointerFrame({{0, true, 500, 800, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({{0, true, 620, 860, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == 1);
    assert(app.canvas.camera.x == oldX);

    t += 100;
    app.onPointerFrame({{0, true, 400, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t},
                        {1, true, 600, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({{0, true, 540, 720, 0, 0, 0, InputDevKind::Capacitive, 0, t},
                        {1, true, 740, 720, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({}, t);
    assert(app.canvas.camera.x != oldX);

    // A finger can still open the toolbar from the corner.
    RectI badge = app.ui.badgeRect();
    float bx = float(badge.x0 + badge.x1) * 0.5f;
    float by = float(badge.y0 + badge.y1) * 0.5f;
    t += 100;
    app.onPointerFrame({{0, true, bx, by, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 50;
    app.onPointerFrame({}, t);
    assert(!app.ui.hidden);

    std::puts("[PASS] Undo and redo gestures, pinch, two-finger pan, palm rejection and corner badge");
}

static void testInkPreview() {
    Surface8 surface;
    surface.resize(64, 32);
    constexpr int stride = 68;
    std::vector<uint8_t> fb(stride * 32, 255);
    const RectI clip{3, 5, 37, 29};
    InkPreview preview;
    surface.fillRect(4, 8, 36, 24, 128);
    surface.blitToFramebuffer(fb.data(), 64, 32, stride, 8, clip);
    fb[10*stride+5] = 0;
    surface.setPixel(5, 10, 255);
    auto restored = InkPreview::restore(surface, fb.data(), stride, clip);
    assert(restored.width() == 1 && restored.height() == 1 && restored.contains(5, 10));
    assert(surface.changedBounds(fb.data(), stride, clip).empty());
    assert(InkPreview::restore(surface, fb.data(), stride, clip).empty());
    std::fill(fb.begin(), fb.end(), 255);
    surface.fillRect(4, 8, 36, 24, 195);
    surface.setPixel(3, 7, 100);
    fb[7*stride+3] = 100;
    preview.postpone(100);
    auto damage = preview.paint(surface, fb.data(), stride, clip);
    assert(damage.y0 >= 8 && damage.y1 <= 24 && !damage.empty());
    assert(fb[7*stride+3] == 100);
    assert(preview.paint(surface, fb.data(), stride, clip).empty());
    auto first = fb;
    surface.fillRect(4, 8, 36, 24, 82);
    preview.postpone(400);
    assert(!preview.paint(surface, fb.data(), stride, clip).empty());
    for (size_t i = 0; i < fb.size(); ++i) assert(fb[i] <= first[i]);
    assert(preview.due(400 + InkPreview::kSettleDelayMs - 1).empty());
    auto settle = preview.due(400 + InkPreview::kSettleDelayMs);
    assert(settle.size() == 1);
    assert(settle[0].x0 == 4 && settle[0].x1 == 36 && settle[0].y0 == 8 && settle[0].y1 == 24);
    surface.blitToFramebuffer(fb.data(), 64, 32, stride, 8, settle[0]);
    assert(surface.changedBounds(fb.data(), stride, {0, 0, 64, 32}).empty());
    preview.coveredBy(settle[0]);
    assert(preview.due(1000).empty());
    // Solid black matches fb exactly after DU paint, so no sub-rect GC16 repair is queued
    // (quiet 1 s full-page 4-slot sync handles any missed DU transition instead).
    surface.fillRect(4, 8, 36, 24, 0);
    assert(!preview.paint(surface, fb.data(), stride, clip).empty());
    assert(preview.paint(surface, fb.data(), stride, clip).empty());
    assert(preview.due(2000).empty());

    Surface8 distant;
    distant.resize(160, 32);
    std::vector<uint8_t> distantFb(160 * 32, 255);
    InkPreview separated;
    distant.fillRect(4, 8, 12, 20, 128);
    distant.fillRect(140, 8, 148, 20, 128);
    separated.postpone(3000);
    separated.paint(distant, distantFb.data(), 160, {0, 0, 160, 32});
    auto regions = separated.due(3000 + InkPreview::kSettleDelayMs);
    assert(regions.size() == 2);
    assert(regions[0].x1 < regions[1].x0 || regions[1].x1 < regions[0].x0);
    std::puts("[PASS] Distant handwriting patches settle independently");
    std::puts("[PASS] Stable handwriting preview, unchanged retraces and exact idle shades");
}

static void testGrayRefreshPacing() {
    TestDirectory temp;
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);
    app.ui.inkShade = 128;
    app.consumeRefresh();
    int updates = 0;
    for (int i = 0; i < 50; ++i) {
        int64_t now = 100+i*2;
        app.onPointerFrame({{0, true, float(200+2*i), 400, 2048, 0, 0,
                             InputDevKind::Digitizer, kToolPen, now}}, now);
        auto r = app.consumeRefresh();
        if (i == 0) {
            assert(r.handwrite == HandwriteMode::Ink && r.kind == RefreshKind::Handwrite && r.rect.contains(200, 400));
            app.consumeRefresh();
        }
        if (!r.rect.empty()) {
            assert(r.handwrite == HandwriteMode::Ink && r.kind == RefreshKind::Handwrite && r.rect.width() < 64);
            ++updates;
        }
    }
    assert(updates == 13);
    app.onPointerFrame({}, 200);
    auto tail = app.consumeRefresh();
    assert(tail.handwrite == HandwriteMode::Ink && tail.kind == RefreshKind::Handwrite && tail.rect.contains(298, 400));
    auto live = app.surface.pixels;
    app.rebuildFull();
    assert(live == app.surface.pixels);
    std::puts("[PASS] 50 gray samples, 13 handwriting updates and immediate tail on lift");
}

static void testDensePanShift() {
    TestDirectory temp;
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);
    app.ui.tool = art::Move;
    app.ui.hint.clear();
    app.canvas.bg_template = TemplateType::Blank;
    for (int y = -100; y < 2000; y += 81) {
        Stroke line;
        line.base_width = 4;
        line.points = {{-100, float(y)}, {1500, float(y)}};
        app.canvas.addStroke(line, false);
    }
    app.rebuildFull();
    app.consumeRefresh();
    int64_t now = 100;
    auto move = [&](int x, int y) {
        app.onPointerFrame({{0, true, float(x), float(y), 2000, 0, 0,
                            InputDevKind::Digitizer, kToolPen, now}}, now);
        now += 40;
        return app.consumeRefresh();
    };
    move(500, 700);
    Surface8 reference;
    reference.resize(1404, 1872);
    for (auto [x, y] : {std::pair{540, 770}, {450, 820}, {400, 690}, {530, 650}}) {
        assert(move(x, y).kind == RefreshKind::Fast);
        app.canvas.render(reference, {0, 0, 1404, 1872});
        app.ui.drawMiniMap(reference, app.canvas.contentBounds(), app.canvas.camera);
        assert(app.surface.pixels == reference.pixels);
    }
    app.onPointerFrame({}, now);
    std::puts("[PASS] Dense pan matches a full redraw in all four diagonal directions");
}

static void testSparsePanPreview() {
    TestDirectory temp;
    InkCanvasApp app;
    PlatformHost host;
    bool ready = true;
    host.navigationReady = [&] { return ready; };
    app.init(1404, 1872, temp.path, host);
    app.ui.tool = art::Move;
    Stroke s;
    s.points = {{200, 400}, {300, 400}};
    app.canvas.addStroke(s);
    app.rebuildFull();
    app.consumeRefresh();
    auto pan = [&](float x, int64_t time) {
        app.onPointerFrame({{0, true, x, 500, 2000, 0, 0,
                             InputDevKind::Digitizer, kToolPen, time}}, time);
        return app.consumeRefresh();
    };
    pan(500, 100);
    auto preview = pan(560, 200);
    assert(preview.kind == RefreshKind::Fast && preview.rect.height() < 500);
    auto pixel = [&](int x, int y) { return app.surface.pixels[y*1404+x]; };
    assert(pixel(205,400) == 255 && pixel(355,400) == 0);
    assert(pixel(96,96) < 255);
    ready = false;
    assert(pan(600, 300).rect.empty());
    assert(pan(640, 400).rect.empty());
    ready = true;
    app.onTick(490);
    assert(app.consumeRefresh().kind == RefreshKind::Fast);
    assert(pixel(435,400) == 0 && pixel(96,96) < 255);
    app.onPointerFrame({}, 510);
    assert(app.consumeRefresh().kind == RefreshKind::Partial);
    auto settled = app.surface.pixels;
    app.rebuildFull();
    assert(settled == app.surface.pixels && pixel(96,96) == 255);
    std::puts("[PASS] Sparse pan keeps grid stable, coalesces queued motion and settles on lift");
}

static void testInkPreviewDistantRectsNotMerged() {
    InkPreview preview;
    // Track 20 small rects spaced vertically far apart on a 1404x1872 screen.
    for (int i = 0; i < 20; ++i) {
        int y = i * 90;
        preview.track({100, y, 120, y + 10}, 100);
    }
    auto due = preview.due(100 + InkPreview::kSettleDelayMs);
    assert(due.size() == 20);
    for (const auto& r : due)
        assert(r.width() <= 20 && r.height() <= 10);
    // Push past the 48-rect cap with close horizontal neighbors and confirm minimal waste.
    for (int i = 0; i < 35; ++i)
        preview.track({100 + (i % 5) * 40, i * 35, 110 + (i % 5) * 40, i * 35 + 8}, 200);
    for (const auto& r : preview.due(200 + InkPreview::kSettleDelayMs))
        assert(r.width() * r.height() < 50000);

    // Fill 48 close rects on the left side, then add one distant corner-badge rect.
    // Nearby left-side pairs must merge rather than swallowing the distant badge.
    InkPreview capped;
    for (int i = 0; i < 48; ++i) {
        int x = 100 + (i % 6) * 28;
        int y = 200 + (i / 6) * 28;
        capped.track({x, y, x + 12, y + 10}, 100);
    }
    capped.track({1300, 1560, 1399, 1660}, 100);
    bool sawBadge = false;
    for (const auto& r : capped.due(100 + InkPreview::kSettleDelayMs)) {
        assert(r.width() <= 400);
        if (r.x0 >= 1300 && r.y0 >= 1560) sawBadge = true;
    }
    assert(sawBadge);
    std::puts("[PASS] InkPreview keeps distant pending rects isolated");
}

static void testPenProfile() {
    TestDirectory tmp;
    InkCanvasApp app;
    assert(Storage::writeTextAtomic(std::string(tmp.path) + "/pen-profile", "10"));
    app.init(1404, 1872, tmp.path);
    assert(app.ui.useTilt && app.ui.pressureCurve == 1 && app.ui.predictPen);
    app.consumeRefresh();
    RefreshRequest req;
    for (int i = 0; i < 4; ++i) {
        int64_t t = 500 + i * 8;
        app.onPointerFrame({{0, true, 200.f + 10*i, 300, 1024, 0, 0,
                            InputDevKind::Digitizer, kToolPen, t}}, t);
        req = app.consumeRefresh();
    }
    assert(req.lead.radius > 0 && req.lead.to.x > 230 && req.lead.to.x <= 238);
    app.onPointerFrame({}, 540);
    assert(!app.consumeRefresh().lead.radius && app.forceSave());
    auto saved = loadSavedCanvas(tmp.path);
    auto& pts = saved.findStroke(saved.strokeOrder().front())->points;
    assert(pts.size() == 4 && pts.back().x == 230 && pts.back().pressure == 2048);
    FingerGesture gesture;
    std::vector<PointerSample> fingers{{0, true, 300, 500}, {1, true, 480, 500}};
    assert(gesture.update(fingers, 2, 100, 1404, 1872));
    fingers[1].x = 312;
    assert(!gesture.update(fingers, 2, 110, 1404, 1872));
}

static void testPalmMultiContactSleeveAndFingersWhileDrawing() {
    TestDirectory temp;
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);
    app.ui.hint.clear();
    const Camera startCam = app.canvas.camera;
    auto pen = [](float x, float y, int64_t now) {
        return PointerSample{0, true, x, y, 2200, 0, 0, InputDevKind::Digitizer, kToolPen, now};
    };
    auto cap = [](int slot, float x, float y, int64_t now) {
        return PointerSample{slot, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, now};
    };

    int64_t t = 1000;
    // 1. Resting bare palm with 1, 2, 3, and 4 capacitive contacts shifting, splitting,
    //    and merging while writing 10 consecutive strokes.
    for (int s = 0; s < 10; ++s) {
        const float baseY = 200.0f + s * 60.0f;
        for (int i = 0; i < 6; ++i) {
            std::vector<PointerSample> frame;
            frame.push_back(pen(200.0f + i * 25.0f, baseY, t));
            const int contacts = 1 + ((s + i) % 4);
            for (int c = 0; c < contacts; ++c)
                frame.push_back(cap(1 + c, 850.0f + c * 90.0f + (i % 3) * 14.0f,
                                    1150.0f + c * 35.0f + ((s + i) % 2) * 12.0f, t));
            app.onPointerFrame(frame, t);
            t += 12;
        }
        // Pen lifts while palm contacts remain down; wait past drop grace (20 ms).
        app.onPointerFrame({cap(1, 860, 1160, t), cap(2, 950, 1195, t)}, t);
        t += 40;
        app.onPointerFrame({cap(1, 870, 1165, t), cap(2, 960, 1200, t)}, t);
        t += 40;
    }
    assert(app.canvas.strokeCount() == 10);
    assert(app.canvas.camera.x == startCam.x && app.canvas.camera.y == startCam.y &&
           app.canvas.camera.zoom == startCam.zoom);

    // 2. T-shirt sleeve flickering on and off every 10-30 ms during and between strokes.
    const size_t beforeSleeve = app.canvas.strokeCount();
    for (int s = 0; s < 5; ++s) {
        const float baseY = 850.0f + s * 45.0f;
        for (int i = 0; i < 8; ++i) {
            std::vector<PointerSample> frame;
            frame.push_back(pen(220.0f + i * 22.0f, baseY, t));
            if (i % 2 == 0) frame.push_back(cap(1, 900.0f + i * 15.0f, 1300.0f, t));
            if (i % 3 == 0) frame.push_back(cap(2, 1020.0f, 1340.0f + i * 8.0f, t));
            app.onPointerFrame(frame, t);
            t += 12;
        }
        app.onPointerFrame({}, t);
        t += 15;
        app.onPointerFrame({cap(1, 910, 1310, t)}, t);
        t += 15;
        app.onPointerFrame({}, t);
        t += 20;
    }
    assert(app.canvas.strokeCount() == beforeSleeve + 5);
    assert(app.canvas.camera.x == startCam.x && app.canvas.camera.y == startCam.y);

    // 3. Fingers tapping on and off (1-3 contacts) mid-stroke and between strokes while palm rests.
    const size_t beforeFingers = app.canvas.strokeCount();
    for (int i = 0; i < 10; ++i) {
        std::vector<PointerSample> frame{pen(300.0f + i * 20.0f, 1100.0f, t), cap(1, 920, 1450, t)};
        if (i >= 2 && i <= 4) frame.push_back(cap(2, 550, 700, t));
        if (i >= 3 && i <= 6) frame.push_back(cap(3, 720, 720, t));
        app.onPointerFrame(frame, t);
        t += 12;
    }
    app.onPointerFrame({cap(1, 920, 1450, t)}, t);
    t += 40;
    app.onTick(t);
    assert(app.canvas.strokeCount() == beforeFingers + 1);

    // 4. Interleaved capacitive-only frames (5-16 ms gap) must NOT cut an active stroke;
    //    genuine lift with resting palm commits after >= kStylusDropGraceMs (20 ms);
    //    fast lift + jump (>28 px) while palm rests splits into 2 strokes.
    const size_t beforeInterleave = app.canvas.strokeCount();
    app.onPointerFrame({pen(200, 1250, t), cap(1, 920, 1450, t)}, t);
    t += 10;
    app.onPointerFrame({cap(1, 922, 1452, t)}, t); // interleaved capacitive-only frame
    t += 10;
    app.onPointerFrame({pen(220, 1250, t), cap(1, 922, 1452, t)}, t);
    t += 10;
    app.onPointerFrame({cap(1, 924, 1454, t)}, t); // another interleaved frame
    t += 16;
    app.onPointerFrame({pen(240, 1250, t), cap(1, 924, 1454, t)}, t);
    assert(app.activeStylus());
    assert(app.canvas.strokeCount() == beforeInterleave); // still one unbroken stroke

    // Fast lift + distant (>48 px) touch-down within grace window while palm stays down.
    t += 10;
    app.onPointerFrame({cap(1, 925, 1455, t)}, t);
    t += 10;
    app.onPointerFrame({pen(500, 1250, t), cap(1, 925, 1455, t)}, t);
    assert(app.canvas.strokeCount() == beforeInterleave + 1);
    t += 10;
    app.onPointerFrame({pen(520, 1250, t), cap(1, 925, 1455, t)}, t);
    // Lift pen while palm stays resting; onTick past kStylusDropGraceMs commits stroke.
    t += 10;
    app.onPointerFrame({cap(1, 925, 1455, t)}, t);
    assert(app.activeStylus());
    app.onTick(t + NotesWorkspace::kStylusDropGraceMs);
    assert(!app.activeStylus());
    assert(app.canvas.strokeCount() == beforeInterleave + 2);

    // 4b. Expired drop-grace without onTick(): landing 15 px away after >= kStylusDropGraceMs
    //     MUST commit the previous stroke instead of connecting with a line.
    const size_t beforeExpiredGap = app.canvas.strokeCount();
    t += 30;
    app.onPointerFrame({pen(200, 1250, t), cap(1, 925, 1455, t)}, t);
    t += 10;
    app.onPointerFrame({pen(220, 1250, t), cap(1, 925, 1455, t)}, t);
    t += 10;
    app.onPointerFrame({cap(1, 925, 1455, t)}, t); // pen lifted, palm resting
    t += NotesWorkspace::kStylusDropGraceMs + 5; // >= kStylusDropGraceMs, NO onTick()
    app.onPointerFrame({pen(235, 1250, t), cap(1, 925, 1455, t)}, t);
    assert(app.canvas.strokeCount() == beforeExpiredGap + 1);
    t += 10;
    app.onPointerFrame({pen(255, 1250, t), cap(1, 925, 1455, t)}, t);
    // 4c. Medium jump (36 px > 28 px) within grace window while palm rests splits cleanly.
    t += 10;
    app.onPointerFrame({cap(1, 925, 1455, t)}, t);
    t += 10;
    app.onPointerFrame({pen(291, 1250, t), cap(1, 925, 1455, t)}, t);
    assert(app.canvas.strokeCount() == beforeExpiredGap + 2);
    t += 10;
    app.onPointerFrame({pen(310, 1250, t), cap(1, 925, 1455, t)}, t);
    t += 10;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == beforeExpiredGap + 3);

    // 4d. Stylus button tap while palm rests executes IMMEDIATELY on lift without waiting
    //     for kStylusDropGraceMs or onTick().
    if (app.ui.hidden) {
        RectI br = app.ui.badgeRect();
        const float bx = float((br.x0 + br.x1) / 2);
        const float by = float((br.y0 + br.y1) / 2);
        t += 250; // past rejectUntil
        app.onPointerFrame({pen(bx, by, t), cap(1, 925, 1455, t)}, t);
        t += 12;
        app.onPointerFrame({cap(1, 925, 1455, t)}, t); // stylus lifts while palm remains
        assert(!app.ui.hidden);
        assert(!app.activeStylus());
        t += 250;
        app.onPointerFrame({}, t);
    }

    // 4e. Home stylus tap while palm touches glass executes cleanly on stylus lift.
    {
        TestDirectory homeTemp;
        NotesWorkspace homeApp(true);
        homeApp.init(1404, 1872, homeTemp.path);
        assert(homeApp.ui.panel == Controls::Panel::Menu);
        if (homeApp.ui.screen == Controls::Screen::Welcome) {
            homeApp.onPointerFrame({pen(702, 687, 100), cap(1, 925, 1455, 100)}, 100);
            homeApp.onPointerFrame({cap(1, 925, 1455, 120)}, 120);
            assert(homeApp.ui.screen == Controls::Screen::Library);
        }
        homeApp.onPointerFrame({pen(780, 84, 200), cap(1, 925, 1455, 200)}, 200);
        homeApp.onPointerFrame({cap(1, 925, 1455, 220)}, 220);
        assert(homeApp.ui.panel != Controls::Panel::Menu);
    }

    // 5. onPointerCancel(true) while only a palm rests must NOT block a new stylus stroke.
    const size_t beforeCancelPalm = app.canvas.strokeCount();
    app.onPointerFrame({cap(1, 925, 1455, t)}, t);
    app.onPointerCancel(true);
    t += 16;
    app.onPointerFrame({pen(300, 1380, t), cap(1, 925, 1455, t)}, t);
    t += 16;
    app.onPointerFrame({pen(350, 1380, t), cap(1, 925, 1455, t)}, t);
    t += 16;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == beforeCancelPalm + 1);

    // onPointerCancel(true) while BOTH pen and palm are down ignores stale pen until pen lifts,
    // then allows a fresh stylus stroke even if the palm never lifted.
    const size_t beforeCancelBoth = app.canvas.strokeCount();
    t += 20;
    app.onPointerFrame({pen(400, 1440, t), cap(1, 925, 1455, t)}, t);
    app.onPointerCancel(true);
    t += 16;
    app.onPointerFrame({pen(430, 1440, t), cap(1, 925, 1455, t)}, t); // stale pen ignored
    t += 16;
    app.onPointerFrame({cap(1, 925, 1455, t)}, t); // pen lifted, palm still resting
    t += 16;
    app.onPointerFrame({pen(500, 1440, t), cap(1, 925, 1455, t)}, t); // fresh stroke registers
    t += 16;
    app.onPointerFrame({pen(560, 1440, t), cap(1, 925, 1455, t)}, t);
    t += 16;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == beforeCancelBoth + 1);
    std::puts("[PASS] Multi-contact palm, sleeve flicker, finger taps, interleaving and cancel-with-palm");
}

static void testShapeSnapGuardAgainstStallsAndShortStems() {
    TestDirectory temp;
    InkCanvasApp app;
    PlatformHost host;
    bool stalled = false;
    bool pendingInput = false;
    host.displayStalled = [&] { return stalled; };
    host.hasPendingInput = [&] { return pendingInput; };
    app.init(1404, 1872, temp.path, host);
    app.ui.hint.clear();
    auto drawLine = [&](float x0, float y0, float dx, int steps, int64_t& t) {
        for (int i = 0; i < steps; ++i) {
            app.onPointerFrame({{0, true, x0 + i * dx, y0, 2200, 0, 0,
                                 InputDevKind::Digitizer, kToolPen, t}}, t);
            t += 16;
        }
    };

    // 1. Display stall prevents false snap and lets the stroke continue extending.
    int64_t t = 1000;
    stalled = true;
    drawLine(200.0f, 400.0f, 20.0f, 12, t);
    app.onTick(t + 600);
    assert(app.ui.hint.find("Snapped") == std::string::npos);
    stalled = false;
    t += 620;
    app.onPointerFrame({{0, true, 460.0f, 460.0f, 2200, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
    app.onPointerFrame({}, t + 16);
    assert(app.canvas.strokeCount() == 1);
    const auto& s0 = *app.canvas.findStroke(app.canvas.strokeOrder().back());
    assert(s0.points.size() > 2 && s0.points.back().y == 460.0f);

    // 2. Pending hardware input prevents false snap.
    t += 100;
    pendingInput = true;
    drawLine(200.0f, 600.0f, 20.0f, 12, t);
    app.onTick(t + 600);
    assert(app.ui.hint.find("Snapped") == std::string::npos);
    pendingInput = false;
    app.onPointerFrame({}, t + 620);

    // 3. Short 55 px letter stem held 600 ms with no stall must NOT snap to a line.
    t += 700;
    drawLine(200.0f, 800.0f, 5.5f, 11, t); // 55 px total
    app.onTick(t + 600);
    assert(app.ui.hint.find("Snapped") == std::string::npos);
    app.onPointerFrame({}, t + 620);

    // 4. Intentional 200 px straight line held >= 500 ms DOES snap to Line.
    t += 700;
    drawLine(200.0f, 1000.0f, 20.0f, 11, t); // 200 px total
    app.onTick(t + 550);
    assert(app.ui.hint.find("Snapped to Line") != std::string::npos);
    app.onPointerFrame({}, t + 570);

    // 5. Restoring the hidden badge uses RefreshKind::Handwrite (not GC16 Partial).
    app.ui.hidden = true;
    app.ui.badgeHidden = false;
    app.rebuildFull();
    app.consumeRefresh();
    t += 100;
    app.onPointerFrame({{0, true, 300, 300, 2200, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
    app.onPointerFrame({}, t + 20);
    app.consumeRefresh();
    app.onTick(t + 20 + 900); // NotesWorkspace::kBadgeDelayMs
    auto badgeRestore = app.consumeRefresh();
    assert(!app.ui.badgeHidden && badgeRestore.kind == RefreshKind::Handwrite);
    std::puts("[PASS] Shape snap ignores stalls, pending input and short stems; badge restores in Handwrite");
}

} // namespace

void runInputGestureTests() {
    testInkPreviewDistantRectsNotMerged();
    testPenProfile();
    testDensePanShift();
    testSparsePanPreview();
    testInkPreview();
    testGrayRefreshPacing();
    testDenseNavigationAtWorldEdges();
    testCancellationInvariantAndErasureRollback();
    testPointerCancelDiscardsActiveGesture();
    testPenHandoffPreservesCanvasRefresh();
    testUnifiedGesturesAndPalmRejection();
    testPalmMultiContactSleeveAndFingersWhileDrawing();
    testShapeSnapGuardAgainstStallsAndShortStems();
    testRotatedPalmContacts(false);
    testRotatedPalmContacts(true);
}
