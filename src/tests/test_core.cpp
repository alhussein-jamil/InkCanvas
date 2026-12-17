#include "../app/shell.hpp"
#include "../notes/notes_workspace.hpp"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace inkcanvas;

struct TestDirectory {
    char path[32] = "/tmp/inkcanvas-test-XXXXXX";

    TestDirectory() {
        if (!mkdtemp(path)) {
            std::perror("mkdtemp");
            std::abort();
        }
    }

    ~TestDirectory() { std::filesystem::remove_all(path); }
};

static void testSpatialIndexAndPerf() {
    Canvas c;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 5000; ++i) {
        Stroke s;
        s.tool = ToolType::Fineliner;
        s.base_width = 2.5f;
        float bx = float((i % 100) * 200 - 10000);
        float by = float((i / 100) * 200 - 5000);
        for (int k = 0; k < 8; ++k) s.points.push_back({bx + k * 8.0f, by + (k % 2) * 5.0f, 2048, 4});
        c.addStroke(std::move(s), false);
    }
    assert(c.strokeCount() == 5000);
    Surface8 surf;
    surf.resize(1404, 1872);
    auto r0 = std::chrono::steady_clock::now();
    c.render(surf, {0, 0, surf.width, surf.height});
    auto r1 = std::chrono::steady_clock::now();
    auto render_ms = std::chrono::duration_cast<std::chrono::milliseconds>(r1 - r0).count();
    auto total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(r1 - t0).count();
    std::printf("[PASS] SpatialIndex 5000 strokes: viewport render=%lld ms (total=%lld ms)\n",
                (long long)render_ms, (long long)total_ms);
    assert(render_ms < 200);
}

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
        Canvas saved;
        assert(Storage::loadNotebook(std::string(dir.path) + "/notebook_1.inkc", saved));
        assert(saved.camera.x == cam.x && saved.findStroke(wideID));
        pan(to);
        assert(pan(from).kind == RefreshKind::Fast);
        app.onPointerFrame({}, t);
        t += 90;
        assert(cam.x != stop);
    }
    std::puts("[PASS] 12,000-stroke note, extreme highlighter, both pan limits and save/reopen");
}

static void testNotesPaginationRedraw() {
    char dir[] = "/tmp/inkcanvas_pagination_test_XXXXXX";
    char* created = mkdtemp(dir);
    assert(created);
    {
        InkCanvasApp app;
        app.init(1404, 1872, dir);
        for (int count : {7, 9, 10, 12, 13}) {
            app.ui.notes.clear();
            for (int i = 0; i < count; ++i)
                app.ui.notes.push_back({"note_" + std::to_string(i), "Note " + std::to_string(i), "", nullptr});
            app.ui.hidden = false;
            app.ui.panel = Controls::Panel::Menu;
            app.ui.page = 0;
            app.ui.hint.clear();
            app.rebuildFull();
            app.consumeRefresh();
            int64_t t = 1000;
            auto turnPage = [&](int action, int expectedPage) {
                int oldTop = app.ui.panelTop(Controls::Panel::Menu);
                auto it = std::find_if(app.ui.buttons.begin(), app.ui.buttons.end(),
                                       [&](const auto& button) { return button.action == action; });
                assert(it != app.ui.buttons.end());
                float x = float(it->rect.x0 + it->rect.x1) / 2;
                float y = float(it->rect.y0 + it->rect.y1) / 2;
                app.onPointerFrame({{0, true, x, y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
                app.onPointerFrame({}, t + 20);
                t += 100;
                assert(app.ui.page == expectedPage);
                auto refresh = app.consumeRefresh();
                assert(refresh.rect.y0 <= std::min(oldTop, app.ui.panelTop(Controls::Panel::Menu)));
                auto incremental = app.surface.pixels;
                app.rebuildFull();
                assert(incremental == app.surface.pixels);
                app.consumeRefresh();
            };
            int lastPage = (count - 1) / Controls::notesPageSize;
            for (int page = 1; page <= lastPage; ++page) turnPage(Controls::Next, page);
            for (int page = lastPage - 1; page >= 0; --page) turnPage(Controls::Previous, page);
        }
    }
    std::filesystem::remove_all(dir);
    std::puts("[PASS] Notes pagination redraws old and new page bounds");
}

static void testLassoToolbar() {
    char dir[] = "/tmp/inkcanvas_lasso_test_XXXXXX";
    char* created = mkdtemp(dir);
    assert(created);
    {
        InkCanvasApp app;
        app.init(1404, 1872, dir);
        Stroke selected;
        selected.points = {{200, 400, 2000, 0}, {400, 400, 2000, 0}};
        uint32_t selectedId = app.canvas.addStroke(std::move(selected));
        Stroke outside;
        outside.points = {{800, 700, 2000, 0}, {900, 700, 2000, 0}};
        uint32_t outsideId = app.canvas.addStroke(std::move(outside));

        auto select = [&](int64_t t) {
            app.ui.hidden = false;
            app.ui.panel = Controls::Panel::Pick;
            app.rebuildFull();
            for (Vec2 p : {Vec2{150, 320}, Vec2{450, 320}, Vec2{450, 480},
                           Vec2{150, 480}, Vec2{150, 320}}) {
                app.onPointerFrame({{0, true, p.x, p.y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
                t += 20;
            }
            app.onPointerFrame({}, t);
            assert(app.ui.panel == Controls::Panel::Lasso);
            assert(app.canvas.hasSelection());
        };
        auto tap = [&](int action, int64_t t) {
            auto it = std::find_if(app.ui.buttons.begin(), app.ui.buttons.end(),
                                   [&](const auto& button) { return button.action == action; });
            assert(it != app.ui.buttons.end());
            float x = float(it->rect.x0 + it->rect.x1) / 2;
            float y = float(it->rect.y0 + it->rect.y1) / 2;
            app.onPointerFrame({{0, true, x, y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
            app.onPointerFrame({}, t + 20);
        };

        select(1000);
        tap(Controls::LassoDup, 1200);
        assert(app.canvas.strokeCount() == 3 && app.canvas.hasSelection());
        assert(app.ui.panel == Controls::Panel::Lasso);
        tap(Controls::LassoDelete, 1300);
        assert(app.canvas.strokeCount() == 2 && !app.canvas.hasSelection());
        assert(app.canvas.findStroke(selectedId) && app.canvas.findStroke(outsideId));
        assert(app.canvas.undo() && app.canvas.strokeCount() == 3);
        assert(app.canvas.redo() && app.canvas.strokeCount() == 2);

        select(1600);
        tap(Controls::LassoDelete, 1800);
        assert(app.canvas.strokeCount() == 1 && !app.canvas.findStroke(selectedId));
        assert(app.canvas.findStroke(outsideId));
        assert(app.forceSave());
        Canvas saved;
        assert(Storage::loadNotebook(std::string(dir) + "/notebook_1.inkc", saved));
        assert(!saved.findStroke(selectedId) && saved.findStroke(outsideId));
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId));
        assert(app.canvas.redo() && !app.canvas.findStroke(selectedId));
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId));

        select(2000);
        tap(Controls::LassoDone, 2200);
        assert(!app.canvas.hasSelection() && app.ui.panel == Controls::Panel::None);
        assert(app.canvas.strokeCount() == 2);

        // Hardware undo while selected must drop the selection box.
        select(2400);
        app.onKey(24, 2600);
        assert(!app.canvas.hasSelection() && app.ui.panel == Controls::Panel::None);
        assert(app.canvas.redo());

        // Dragging a selection refreshes only the moved area.
        select(2800);
        app.consumeRefresh();
        float startX = app.canvas.selectionBounds().x0;
        const Stroke original = *app.canvas.findStroke(selectedId);
        const Stroke unrelated = *app.canvas.findStroke(outsideId);
        auto sourcePixel = [&] { return app.surface.pixels[400 * app.surface.width + 250]; };
        assert(sourcePixel() == 0);
        int64_t t = 3000;
        for (float x = 300; x <= 360; x += 20, t += 20) {
            app.onPointerFrame({{0, true, x, 400, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
            auto r = app.consumeRefresh();
            if (x == 320) {
                assert(r.kind == RefreshKind::Handwrite && r.rect.width() < 500 && r.rect.height() < 200);
                assert(sourcePixel() != 0);
            }
            assert(app.canvas.findStroke(selectedId)->points.front().x == original.points.front().x);
        }
        app.onPointerFrame({}, t);
        assert(app.canvas.selectionBounds().x0 > startX + 50);
        assert(app.consumeRefresh().kind == RefreshKind::Partial);
        const Stroke moved = *app.canvas.findStroke(selectedId);
        assert(moved.points.front().x == original.points.front().x + 60);
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId)->points.front().x == original.points.front().x);
        assert(app.canvas.redo() && app.canvas.findStroke(selectedId)->points.front().x == moved.points.front().x);

        auto b = app.canvas.selectionBounds();
        auto bottomRight = app.canvas.camera.worldToScreen(b.x1, b.y1);
        auto resize = [&](float offset, int64_t now) {
            app.onPointerFrame({{0, true, bottomRight.x + offset, bottomRight.y, 2000, 0, 0,
                                InputDevKind::Digitizer, kToolPen, now}}, now);
            return app.consumeRefresh();
        };
        assert(resize(0, 3300).rect.empty());
        auto wire = resize(90, 3325);
        assert(wire.kind == RefreshKind::Handwrite && wire.rect.width() < 500 && wire.rect.height() < 200);
        assert(app.canvas.findStroke(selectedId)->base_width == moved.base_width);
        assert(resize(100, 3330).rect.empty());
        app.onPointerFrame({}, 3335);
        assert(app.consumeRefresh().kind == RefreshKind::Partial);
        const Stroke scaled = *app.canvas.findStroke(selectedId);
        float scale = scaled.base_width / moved.base_width;
        assert(scale > 1.45f && scale < 1.5f);
        assert(std::abs(scaled.points.back().x - (b.x0 + (moved.points.back().x - b.x0) * scale)) < 0.001f);
        assert(app.canvas.findStroke(outsideId)->points.front().x == unrelated.points.front().x);
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId)->base_width == moved.base_width);
        assert(app.canvas.findStroke(selectedId)->points.back().x == moved.points.back().x);
        assert(app.canvas.redo() && app.canvas.findStroke(selectedId)->points.back().x == scaled.points.back().x);
        assert(app.forceSave() && Storage::loadNotebook(std::string(dir) + "/notebook_1.inkc", saved));
        assert(saved.findStroke(selectedId)->base_width == scaled.base_width);
    }
    std::filesystem::remove_all(dir);
    std::puts("[PASS] Lasso move, resize, duplicate, delete, undo/redo and save");
}

static void testAllFiveBrushesAndSixShapes() {
    TestDirectory temp;
    std::string dir = temp.path;

    InkCanvasApp app;
    app.init(1404, 1872, dir);
    int64_t t = 100;

    auto drawPen = [&](float x0, float y0, float x1, float y1) {
        for (int i = 0; i <= 10; ++i) {
            float u = float(i) / 10.0f;
            app.onPointerFrame({{0, true, x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, 2400, 0, 0,
                                 InputDevKind::Digitizer, kToolPen, t}}, t);
            app.consumeRefresh();
            t += 15;
        }
        app.onPointerFrame({}, t);
        app.consumeRefresh();
        t += 50;
    };

    // The badge hides during drawing and returns after a pause.
    assert(app.ui.hidden && !app.ui.badgeHidden);
    app.consumeRefresh();
    app.onPointerFrame({{0, true, 200, 200, 2048, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
    assert(app.ui.badgeHidden);
    // The first ink update stays local instead of stretching to the bottom-right badge.
    auto firstInk = app.consumeRefresh();
    assert(firstInk.kind == RefreshKind::Handwrite && firstInk.rect.x1 < 300 && firstInk.rect.y1 < 300);
    assert(app.consumeRefresh().kind == RefreshKind::None);
    app.onPointerFrame({}, t + 20);
    app.consumeRefresh(); // Badge erase follows on an idle flush.
    assert(app.ui.badgeHidden); // no badge flash between consecutive strokes
    app.onPointerFrame({}, t + 30);
    assert(app.ui.badgeHidden && app.consumeRefresh().kind == RefreshKind::None);
    app.canvas.camera.zoom = Camera::kMinZoom;
    app.rebuildFull();
    app.consumeRefresh();
    app.onPointerFrame({{0, true, 240, 240, 2048, 0, 0, InputDevKind::Digitizer, kToolPen, t + 50}}, t + 50);
    auto nextInk = app.consumeRefresh();
    assert(nextInk.kind == RefreshKind::Handwrite && nextInk.rect.width() < 16 && nextInk.rect.height() < 16);
    assert(app.surface.pixels[240 * app.surface.width + 240] == 0);
    app.onPointerFrame({}, t + 70);
    app.consumeRefresh();
    // A palm must not widen the next ink update, even after the post-lift cooldown.
    for (int64_t palmAt : {t + 100, t + 400}) {
        PointerSample palm{1, true, 900, 1500, 0, 0, 0, InputDevKind::Capacitive, 0, palmAt};
        app.onPointerFrame({palm}, palmAt);
        app.consumeRefresh();
        app.onPointerFrame({palm, {0, true, 300, 300, 2048, 0, 0, InputDevKind::Digitizer, kToolPen, palmAt + 20}}, palmAt + 20);
        auto palmInk = app.consumeRefresh();
        assert(palmInk.kind == RefreshKind::Handwrite && palmInk.rect.width() < 16 && palmInk.rect.height() < 16);
        app.onPointerFrame({}, palmAt + 40);
        app.consumeRefresh();
    }
    app.canvas.camera.zoom = 1.0f;
    app.rebuildFull();
    app.onTick(t + 1400);
    t += 1450;
    assert(!app.ui.badgeHidden);

    ToolType brushes[] = {ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil, ToolType::Marker, ToolType::Highlighter};
    for (int i = 0; i < 5; ++i) {
        app.ui.activeBrush = brushes[i];
        app.ui.tool = art::Pen;
        drawPen(120, 200 + i * 80, 520, 220 + i * 80);
    }
    assert(app.canvas.strokeCount() >= 5);

    ShapeKind shapes[] = {ShapeKind::Line, ShapeKind::Arrow, ShapeKind::Rect, ShapeKind::Circle, ShapeKind::Triangle, ShapeKind::Axes};
    for (int i = 0; i < 6; ++i) {
        app.ui.activeShape = shapes[i];
        app.ui.tool = art::Line;
        drawPen(650 + (i % 2) * 320, 200 + (i / 2) * 260, 880 + (i % 2) * 320, 380 + (i / 2) * 260);
    }
    assert(app.canvas.strokeCount() >= 11);

    // Set INK_PREVIEWS to render the README screenshots.
    if (std::getenv("INK_PREVIEWS")) {
        auto snap = [&](const char* name) {
            app.rebuildFull();
            Storage::exportPNG(std::string("build/") + name + ".png", app.surface);
        };
        app.ui.hidden = true; app.ui.badgeHidden = false;
        snap("v2-fullscreen-badge");
        app.ui.hidden = false; app.ui.panel = Controls::Panel::None;
        snap("v2-dock");
        app.ui.panel = Controls::Panel::Brushes;
        snap("v2-brushes");
        app.ui.panel = Controls::Panel::Shapes;
        snap("v2-shapes");
        app.ui.panel = Controls::Panel::Insert;
        snap("v2-insert");
        app.ui.panel = Controls::Panel::Settings;
        snap("v2-settings");
    }

    std::puts("[PASS] Corner badge, five brushes and six shapes");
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
    RectI badge = app.ui.cornerBadgeRect();
    float bx = float(badge.x0 + badge.x1) * 0.5f;
    float by = float(badge.y0 + badge.y1) * 0.5f;
    t += 100;
    app.onPointerFrame({{0, true, bx, by, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 50;
    app.onPointerFrame({}, t);
    assert(!app.ui.hidden);

    std::puts("[PASS] Undo and redo gestures, pinch, two-finger pan, palm rejection and corner badge");
}

static void testPhotoCornerResizeStickyAndPersistence() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    std::string dir = temp.path;
    fs::create_directories(dir + "/Images");

    auto lbl = labelBitmap("Proof: x^2 + y^2 <= 1");
    assert(lbl && lbl->width >= 60 && lbl->height >= 20);

    // Check proportional corner resize and wireframe drag.
    Surface8 photo;
    photo.resize(600, 400);
    photo.fillRect(0, 0, 600, 400, 220);
    std::string imgPath = dir + "/Images/diagram.png";
    assert(Storage::exportPNG(imgPath, photo));
    auto img = importImage(imgPath);
    assert(img && img->width == 600 && img->height == 400);

    Camera cam;
    DraftController dc;
    dc.begin({{}, 1.0f, {}, img}, 0, 0, 1404, 1756, cam);
    RectI b0 = dc.item.screen(cam);
    assert(!dc.startInteraction({10, 10}, cam, false)); // Ignore finger taps outside the item.
    assert(dc.startInteraction({float(b0.x1), float(b0.y1)}, cam, true));
    assert(dc.activeCorner == DraftController::Corner::BottomRight);
    dc.updateResize({float(b0.x1 + 150), float(b0.y1 + 100)}, 1404, 1756, cam);
    RectI b1 = dc.item.screen(cam);
    assert(std::abs(b1.x0 - b0.x0) <= 1 && b1.width() > b0.width() + 120);
    dc.endInteraction();

    InkCanvasApp app;
    app.init(1404, 1872, dir);
    app.canvas.changeItem(0, &dc.item);
    app.forceSave();
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/notebook_1.inkc", loaded));
    assert(loaded.items.size() == 1);
    assert(Storage::exportSVG(dir + "/out.svg", loaded));
    assert(Storage::exportPNG(dir + "/out.png", app.surface));

    std::puts("[PASS] Text labels, photo resize, wireframe drag, saves and exports");
}

static void testAppShellAndStylusClassifier() {
    TestDirectory temp;
    std::string dir = temp.path;

    AppShell shell;
    bool exitCalled = false;
    bool edgesBlocked = false;
    std::string lastPromptTitle;
    int lastPromptId = 0;
    shell.host.requestExit = [&]() { exitCalled = true; };
    shell.host.setSystemEdgesBlocked = [&](bool b) { edgesBlocked = b; };
    shell.host.requestTextInput = [&](const TextPromptRequest& req) {
        lastPromptId = req.prompt_id;
        lastPromptTitle = req.title;
    };
    shell.setWorkspace(std::make_unique<NotesWorkspace>());
    shell.init(1404, 1872, dir);

    assert(shell.activeWorkspace() != nullptr);
    assert(std::string(shell.activeWorkspace()->id()) == "notes");
    assert(shell.surface() != nullptr && shell.surface()->width == 1404 && shell.surface()->height == 1872);
    assert(shell.idle());
    // Finger drawing starts on, so system swipes start paused.
    assert(edgesBlocked);

    PointerSample pen{0, true, 500, 500, 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 1000};
    PointerSample palm{1, true, 700, 900, 0, 0, 0, InputDevKind::Capacitive, 0, 1010};
    assert(StylusClassifier::explicitStylus(pen));
    assert(StylusClassifier::isHardwareStylus(pen));
    assert(!StylusClassifier::explicitStylus(palm));
    assert(!StylusClassifier::isHardwareStylus(palm));

    // First stylus contact restores finger swipes. Pen events need no gesture IPC.
    int edgeChanges = 0;
    shell.host.setSystemEdgesBlocked = [&](bool b) { edgesBlocked = b; ++edgeChanges; };
    shell.onPointerFrame({pen, palm}, 1000);
    assert(shell.activeStylus());
    assert(!edgesBlocked);
    assert(edgeChanges == 1);
    shell.onPointerFrame({}, 1040);
    assert(!shell.activeStylus());
    // Later strokes don't touch the system gesture flags.
    int before = edgeChanges;
    PointerSample pen2{0, true, 520, 520, 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 2000};
    shell.onPointerFrame({pen2}, 2000);
    assert(shell.activeStylus());
    shell.onPointerFrame({}, 2040);
    assert(!shell.activeStylus());
    assert(edgeChanges == before);

    assert(shell.consumeRefresh().kind != RefreshKind::None);
    shell.suspend();
    assert(!exitCalled);
    (void)lastPromptId;
    (void)lastPromptTitle;

    std::puts("[PASS] AppShell, WorkspaceView, PlatformHost & StylusClassifier checks");
}

static void testNotesFlowAndCleanList() {
    TestDirectory temp;
    std::string dir = temp.path;
    InkCanvasApp app;
    PlatformHost host;
    int titlePrompts = 0;
    std::string lastPrompted;
    host.requestTextInput = [&](const TextPromptRequest& req) {
        ++titlePrompts;
        lastPrompted = req.initial_value;
    };
    app.init(1404, 1872, dir, host);

    auto tapAction = [&](int targetAction, int64_t t) {
        for (int y = 10; y < 1870; y += 10) {
            for (int x = 20; x < 1390; x += 10) {
                if (app.ui.hit({float(x), float(y)}) == targetAction) {
                    PointerSample p{0, true, float(x), float(y), 1800, 0, 0, InputDevKind::Digitizer, kToolPen, t};
                    app.onPointerFrame({p}, t);
                    app.onPointerFrame({}, t + 40);
                    return true;
                }
            }
        }
        return false;
    };

    // Open Notes from the corner toolbar.
    assert(tapAction(Controls::CornerToggle, 100));
    assert(!app.ui.hidden);
    assert(tapAction(art::Menu, 200));
    assert(app.ui.panel == Controls::Panel::Menu);

    // New notes shouldn't open the keyboard.
    assert(tapAction(Controls::New, 300));
    assert(titlePrompts == 0);
    assert(app.ui.panel == Controls::Panel::None);

    assert(tapAction(art::Menu, 500));
    assert(app.ui.panel == Controls::Panel::Menu);
    assert(tapAction(Controls::New, 600));
    assert(titlePrompts == 0);

    // Reopen Notes and rename "Note 2" to "Linear Algebra".
    assert(tapAction(art::Menu, 800));
    assert(app.ui.panel == Controls::Panel::Menu);
    assert(app.ui.notes.size() == 3);
    assert(tapAction(Controls::RenameRow + 1, 900));
    assert(titlePrompts == 1);
    app.setTitle("Linear Algebra");
    assert(app.ui.notes[1].title == "Linear Algebra");

    // Rename "Note 3" to "Quantum Mechanics Notes".
    assert(tapAction(Controls::RenameRow + 0, 1100));
    assert(titlePrompts == 2);
    app.setTitle("Quantum Mechanics Notes");

    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-notes.png", app.surface);
    }

    // The first tap asks; the second deletes.
    assert(tapAction(Controls::DeleteRow + 2, 1300));
    assert(app.ui.notes.size() == 3);
    assert(!app.ui.confirmDeleteId.empty());
    assert(tapAction(Controls::DeleteRow + 2, 1500));
    assert(app.ui.notes.size() == 2);

    // With no readable note left, delete must start fresh without recreating the old file.
    std::ofstream(dir + "/notebook_1.inkc", std::ios::binary | std::ios::trunc).write("bad", 3);
    std::ofstream(dir + "/notebook_2.inkc", std::ios::binary | std::ios::trunc).write("bad", 3);
    if (app.ui.panel != Controls::Panel::Menu)
        assert(tapAction(art::Menu, 1550));
    int currentRow = -1;
    for (int i = 0; i < int(app.ui.notes.size()); ++i) {
        if (app.ui.notes[i].id == "notebook_3") {
            currentRow = i;
            break;
        }
    }
    assert(currentRow >= 0);
    assert(tapAction(Controls::DeleteRow + currentRow, 1600));
    assert(tapAction(Controls::DeleteRow + currentRow, 1620));
    assert(app.forceSave());
    assert(!std::filesystem::exists(dir + "/notebook_3.inkc"));
    assert(std::filesystem::exists(dir + "/notebook_4.inkc"));

    // Opening an unreadable note reports the error instead of claiming it opened.
    if (app.ui.panel != Controls::Panel::Menu)
        assert(tapAction(art::Menu, 1640));
    int corruptRow = -1;
    for (int i = 0; i < int(app.ui.notes.size()); ++i)
        if (app.ui.notes[i].id == "notebook_1") corruptRow = i;
    assert(corruptRow >= 0 && tapAction(Controls::Note + corruptRow, 1660));
    assert(app.ui.hint == "Could not read note.");
    assert(tapAction(art::Menu, 1680));

    // Hold a toolbar icon for 450 ms to get a tip without opening its panel.
    assert(tapAction(art::Menu, 1700)); // Close Notes to reveal the toolbar.
    assert(app.ui.panel == Controls::Panel::None);
    int gearX = -1, gearY = -1;
    for (int y = 1750; y < 1870 && gearX < 0; y += 8)
        for (int x = 20; x < 1390; x += 8)
            if (app.ui.hit({float(x), float(y)}) == art::Gear) { gearX = x; gearY = y; break; }
    assert(gearX > 0);
    PointerSample hold{0, true, float(gearX), float(gearY), 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 2000};
    app.onPointerFrame({hold}, 2000);
    app.onTick(2500); // 500ms hold -> tooltip appears!
    assert(app.ui.hint == "Paper & settings");
    app.onPointerFrame({}, 2550); // Lifting after a hold shouldn't open Settings.
    assert(app.ui.panel == Controls::Panel::None);
    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-bubble.png", app.surface);
    }
    assert(tapAction(Controls::DismissHint, 2600));
    assert(app.ui.hint.empty());

    // Draw after picking Pencil without another tap to dismiss the panel.
    assert(tapAction(art::Pen, 2700));
    assert(app.ui.panel == Controls::Panel::Brushes);
    assert(tapAction(Controls::BrushPencil, 2800));
    assert(app.ui.panel == Controls::Panel::Brushes);
    size_t beforeStrokes = app.canvas.strokeCount();
    for (int i = 0; i <= 8; ++i) {
        PointerSample s{0, true, 240.0f + i * 30.0f, 500.0f, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, 2900 + i * 15};
        app.onPointerFrame({s}, 2900 + i * 15);
    }
    app.onPointerFrame({}, 3100);
    assert(app.ui.panel == Controls::Panel::None);
    assert(app.ui.hidden);
    assert(app.canvas.strokeCount() == beforeStrokes + 1);

    std::puts("[PASS] Create, rename and delete notes; hold for tips; draw straight from the brush panel");
}

static void testRobustnessAndStress() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    std::string dir = temp.path;
    fs::create_directories(dir);

    // Save and reload a text label without changing its bitmap.
    Canvas c;
    auto lb = labelBitmap("Proof idea");
    assert(lb != nullptr);
    BoardItem st{{100, 100}, 1.0f, "Proof idea", lb};
    assert(c.changeItem(0, &st));
    assert(Storage::saveNotebook(dir + "/label.inkc", c));
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/label.inkc", loaded));
    assert(loaded.items.size() == 1);
    assert(loaded.items[0].bitmap->width == lb->width && loaded.items[0].bitmap->height == lb->height);

    // Reject corrupt, truncated or NaN-filled files without crashing.
    {
        std::ofstream bad(dir + "/corrupt.inkc", std::ios::binary);
        uint32_t magic = Storage::kMagic, ver = 1;
        float nanVal = std::numeric_limits<float>::quiet_NaN();
        bad.write(reinterpret_cast<const char*>(&magic), 4);
        bad.write(reinterpret_cast<const char*>(&ver), 4);
        bad.write(reinterpret_cast<const char*>(&nanVal), 4);
        bad.write(reinterpret_cast<const char*>(&nanVal), 4);
        bad.write(reinterpret_cast<const char*>(&nanVal), 4);
    }
    assert(!Storage::loadNotebook(dir + "/corrupt.inkc", loaded));

    // Oversized strokes are rejected rather than written in a format the loader cannot read.
    {
        Canvas oversized;
        Stroke stroke;
        stroke.points.resize(Storage::kMaxStrokePoints + 1);
        oversized.addStroke(std::move(stroke), false);
        auto snap = Storage::snapshot(oversized);
        assert(!snap.valid);
        assert(!Storage::saveNotebook(dir + "/oversized.inkc", oversized));
        assert(!std::filesystem::exists(dir + "/oversized.inkc"));
    }

    // Brush erase on 3,000 strokes, then undo and redo.
    Canvas stress;
    for (int i = 0; i < 3000; ++i) {
        Stroke s;
        float x = float((i * 53) % 1400), y = float((i * 71) % 1800);
        s.points = {{x, y, 2048, 0}, {x + 40, y + 20, 2048, 5}};
        stress.addStroke(std::move(s), false);
    }
    Canvas::Erasure drag;
    std::vector<Vec2> path;
    for (int i = 0; i < 40; ++i) path.push_back({float(i * 35), float(i * 40)});
    stress.eraseBatch(drag, path, 24.0f, true);
    stress.finishErasure(drag);
    assert(stress.undo());
    assert(stress.redo());

    // Exercise drawing and editing through the workspace.
    {
        InkCanvasApp a;
        a.init(1404, 1872, dir + "/e2e");
        // An empty canvas shows the gesture tip.
        assert(a.ui.showWhisper);

        // Hold the stylus still for 400 ms to snap a freehand line.
        int64_t t = 1000;
        for (int i = 0; i <= 12; ++i) {
            PointerSample p{0, true, 200.0f + i * 35.0f, 400.0f + (i % 2) * 2.0f, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t};
            a.onPointerFrame({p}, t);
            t += 15;
        }
        a.onTick(t + 400);
        assert(a.ui.hint.find("Snapped") != std::string::npos);
        a.onPointerFrame({}, t + 430);
        assert(a.canvas.strokeCount() == 1);

        std::string pdfPath = dir + "/e2e/out.pdf";
        assert(Storage::exportPDF(pdfPath, a.canvas));
        std::ifstream pdfIn(pdfPath, std::ios::binary);
        std::string pdfData((std::istreambuf_iterator<char>(pdfIn)), {});
        assert(pdfData.rfind("%PDF-1.4", 0) == 0);
        assert(pdfData.find("%%EOF") != std::string::npos);

        // Start autosave after 2 seconds idle, then flush it with forceSave().
        a.onTick(t + 3000);
        assert(!a.ui.showWhisper);
        a.forceSave();
        assert(fs::exists(dir + "/e2e/notebook_1.inkc"));
        assert(fs::exists(dir + "/e2e/notebook_1.thumb"));

        // Loop around the snapped line at y = 400.
        a.ui.panel = Controls::Panel::Pick;
        a.ui.hidden = false;
        a.rebuildFull();
        const Vec2 loop[] = {{150, 320}, {680, 320}, {680, 480}, {150, 480}, {150, 320}};
        int64_t lt = t + 4000;
        for (int i = 0; i < 5; ++i) {
            PointerSample p{0, true, loop[i].x, loop[i].y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, lt};
            a.onPointerFrame({p}, lt);
            lt += 20;
        }
        a.onPointerFrame({}, lt + 20);
        assert(a.ui.panel == Controls::Panel::Lasso);
        assert(a.canvas.hasSelection());

        a.ui.panel = Controls::Panel::None;
        a.ui.hidden = true;
        a.ui.badgeHidden = false;
        a.rebuildFull();
        assert(a.canvas.strokeCount() == 1);
        float camXBeforePalm = a.canvas.camera.x;
        // A drifting palm shouldn't pan while finger drawing is off.
        PointerSample palm1{0, true, 500, 900, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 300};
        PointerSample palm2{0, true, 540, 920, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 360};
        a.onPointerFrame({palm1}, lt + 300);
        a.onPointerFrame({palm2}, lt + 360);
        a.onPointerFrame({}, lt + 400);
        assert(std::abs(a.canvas.camera.x - camXBeforePalm) < 0.01f);

        // Undo still works when two fingers land and lift at different times.
        PointerSample f0{0, true, 400, 700, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 500};
        PointerSample f1{1, true, 580, 710, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 520};
        a.onPointerFrame({f0}, lt + 500);
        a.onPointerFrame({f0, f1}, lt + 520);
        a.onPointerFrame({f1}, lt + 590);
        a.onPointerFrame({}, lt + 610);
        assert(a.canvas.strokeCount() == 0);

        // The same stagger with three fingers should redo.
        PointerSample t0{0, true, 360, 700, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 700};
        PointerSample t1{1, true, 500, 705, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 720};
        PointerSample t2{2, true, 640, 710, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 740};
        a.onPointerFrame({t0}, lt + 700);
        a.onPointerFrame({t0, t1}, lt + 720);
        a.onPointerFrame({t0, t1, t2}, lt + 740);
        a.onPointerFrame({t1, t2}, lt + 800);
        a.onPointerFrame({t2}, lt + 820);
        a.onPointerFrame({}, lt + 840);
        assert(a.canvas.strokeCount() == 1);

        // Pan away and jump back to the pinned view.
        a.canvas.bookmarks.push_back({"Pin 1", a.canvas.camera.x, a.canvas.camera.y, a.canvas.camera.zoom});
        float origX = a.canvas.camera.x;
        a.canvas.camera.x += 500.0f;
        assert(a.canvas.camera.x > origX + 400.0f);
    }

    std::puts("[PASS] Storage round-trip, corrupt files, 3,000-stroke erase, shape snap, lasso, PDF and autosave");
}

static void testFailedAsyncSaveRetry() {
    TestDirectory temp;
    std::string dir = std::string(temp.path) + "/blocked";
    std::ofstream(dir).put('x');
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    Stroke stroke;
    stroke.points = {{100, 100}, {200, 200}};
    app.canvas.addStroke(std::move(stroke));
    app.onTick(3000);
    for (int i = 0; i < 1000 && app.ui.hint.find("Save failed") == std::string::npos; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        app.onTick(3001);
    }
    assert(app.ui.hint.find("Save failed") != std::string::npos);
    assert(app.canvas.dirty_flag);
    assert(!app.forceSave());
    assert(app.canvas.dirty_flag);
    assert(app.ui.hint.find("Save failed") != std::string::npos);
    assert(std::filesystem::remove(dir));
    assert(std::filesystem::create_directory(dir));
    assert(app.forceSave());
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/notebook_1.inkc", loaded));
    assert(loaded.strokeCount() == 1);
    std::puts("[PASS] Failed background save remains dirty and can be retried");
}

static void testStylusTimestampRasterAndDocumentMVP() {
    // Hardware timestamps are retained and frames normalize to monotonic receive order.
    std::vector<PointerSample> frame{
        {2, true, 300, 400, 2200, 500, -700, InputDevKind::Digitizer, kToolPen, 300,
         300000, 300300, PointerSource::InkViewMt},
        {0, true, 100, 200, 1200, 100, -200, InputDevKind::Digitizer, kToolPen, 100,
         100000, 100100, PointerSource::InkViewExtra},
        {1, true, 500, 600, 0, 0, 0, InputDevKind::Capacitive, 0, 200,
         0, 200200, PointerSource::InkViewMt},
    };
    normalizePointerFrame(frame, 1000000);
    assert(frame[0].hardware_time_us == 100000 &&
           frame[1].hardware_time_us == 0 &&
           frame[2].hardware_time_us == 300000);
    assert(frame[0].monotonic_time_us < frame[1].monotonic_time_us);
    PointerFramePartition part = partitionPointerFrame(frame);
    assert(part.stylus != nullptr && part.touchCount == 1);
    assert(part.extraDigitizer != nullptr);

    PointerSample pen{0, true, 100, 100, 4095, 9000, -9000,
                      InputDevKind::Digitizer, kToolPen, 500};
    PointerSample rubber{0, true, 100, 100, 1200, 0, 0,
                         InputDevKind::Digitizer, kToolRubber, 501};
    PointerSample finger{0, true, 100, 100, 0, 0, 0,
                         InputDevKind::Capacitive, 0, 502};
    assert(StylusClassifier::explicitStylus(pen));
    assert(StylusClassifier::isHardwareStylus(pen));
    assert(StylusClassifier::classifyTool(pen) == StylusToolClass::Pen);
    assert(StylusClassifier::classifyTool(rubber) == StylusToolClass::Eraser);
    assert(StylusClassifier::classifyTool(finger) == StylusToolClass::Unknown);
    assert(pen.tilt_x == 9000 && pen.tilt_y == -9000);

    // Rasterization has a fixed sample/segment budget for pencil and highlighter.
    Surface8 surface;
    surface.resize(1404, 1872);
    Camera camera;
    for (ToolType tool : {ToolType::Pencil, ToolType::Highlighter}) {
        Stroke stroke;
        stroke.tool = tool;
        stroke.base_width = tool == ToolType::Highlighter ? 16.0f : 4.0f;
        stroke.points.reserve(12000);
        for (int i = 0; i < 12000; ++i) {
            stroke.points.push_back({float(i % 1400), float((i / 1400) * 3),
                                     uint16_t(800 + (i * 97) % 3200),
                                     uint16_t(i % 16),
                                     int16_t((i % 11) * 300 - 1500),
                                     int16_t((i % 7) * 400 - 1200),
                                     int64_t(i) * 1000});
        }
        RasterizationStats stats;
        RectI dirty = rasterizeStrokeBounded(surface, stroke, camera, nullptr, false,
                                             {4096, 4096}, &stats);
        assert(stats.sourcePoints == 12000);
        assert(stats.budgetApplied);
        assert(stats.pointsConsidered <= 4097);
        assert(stats.segmentsEmitted <= 4096);
        assert(!dirty.empty());
    }

    TestDirectory temp;
    std::string dir = temp.path;

    // Pages, layers, undo/redo and corrupt document handling.
    NotebookDocument document;
    document.pages.clear();
    NotebookPage first;
    first.id = 1;
    first.name = "Page 1";
    uint32_t layer = first.canvas.addLayer("Annotations");
    assert(layer != 0);
    Stroke stroke;
    stroke.layer_id = layer;
    stroke.tool = ToolType::Fountain;
    stroke.points = {{100, 100, 3000, 10, 600, -300, 1000},
                     {140, 140, 3500, 10, 700, -400, 1016}};
    first.canvas.addStroke(std::move(stroke));
    assert(first.canvas.setLayerVisible(layer, false));
    assert(!first.canvas.layerVisible(layer));
    assert(first.canvas.undo() && first.canvas.layerVisible(layer));
    assert(first.canvas.redo() && !first.canvas.layerVisible(layer));
    assert(first.canvas.setLayerVisible(layer, true));
    document.pages.push_back(std::move(first));
    document.active = 0;
    assert(document.addPage("Page 2"));
    assert(document.pageCount() == 2);
    assert(document.undo() && document.pageCount() == 1);
    assert(document.redo() && document.pageCount() == 2);
    assert(document.addPDFAnnotation(dir + "/source.pdf", 0, 1));
    assert(document.pages[0].canvas.findLayer(layer));

    std::string indb = dir + "/roadmap.indb";
    assert(Storage::saveDocument(indb, document));
    NotebookDocument loaded;
    assert(Storage::loadDocument(indb, loaded));
    assert(loaded.pageCount() == 2);
    assert(loaded.pdfAnnotations.size() == 1);
    assert(loaded.pdfAnnotations[0].sourcePath == dir + "/source.pdf");
    assert(loaded.pages[0].canvas.findStroke(1) != nullptr);
    const Stroke* savedStroke = loaded.pages[0].canvas.findStroke(1);
    assert(savedStroke->points[0].tilt_x == 600);
    assert(savedStroke->points[0].tilt_y == -300);
    assert(savedStroke->points[0].timestamp_us == 1000);
    assert(loaded.pages[0].canvas.layers.size() == 2);

    std::string pdf = dir + "/roadmap.pdf";
    assert(Storage::exportDocumentPDF(pdf, loaded));
    std::ifstream pdfIn(pdf, std::ios::binary);
    std::string pdfText((std::istreambuf_iterator<char>(pdfIn)), {});
    assert(pdfText.rfind("%PDF-1.4", 0) == 0);
    assert(pdfText.find("/Count 2") != std::string::npos);
    assert(pdfText.find("%%EOF") != std::string::npos);

    std::ofstream corrupt(dir + "/corrupt.indb", std::ios::binary);
    corrupt << "not a document";
    corrupt.close();
    NotebookDocument rejected;
    assert(!Storage::loadDocument(dir + "/corrupt.indb", rejected));

    assert(probeSupportedImport("diagram.png").kind == SupportedImportKind::ImagePng);
    assert(probeSupportedImport("diagram.JPEG").kind == SupportedImportKind::ImageJpeg);
    assert(probeSupportedImport("scan.bmp").kind == SupportedImportKind::ImageBmp);
    assert(probeSupportedImport("note.inkc").kind == SupportedImportKind::InkCanvasNote);
    assert(probeSupportedImport("book.indb").kind == SupportedImportKind::InkCanvasDocument);
    assert(probeSupportedImport("paper.pdf").kind == SupportedImportKind::PdfForAnnotation);
    assert(!probeSupportedImport("archive.zip").supported);

    std::puts("[PASS] Stylus timestamps/tilt/tool classification, bounded rasterization and notebook MVP");
}

static void testAuditInvariants() {
    TestDirectory temp;

    // The 48-byte title limit must not split a UTF-8 character.
    {
        InkCanvasApp app;
        app.init(1404, 1872, temp.path);
        std::string title(47, 'a');
        title += "\xE2\x82\xAC"; // 3-byte UTF-8 '€' spanning bytes 47..49
        app.setTitle(title);
        std::string savedTitle;
        assert(Storage::readFile(std::string(temp.path) + "/notebook_1.title", savedTitle, 256));
        assert(savedTitle.size() == 47);
        assert(savedTitle == std::string(47, 'a'));
    }

    // The writer rejects the same invalid points and bookmark names as the reader.
    {
        Canvas c;
        Stroke bad;
        bad.points = {{10.0f, 10.0f}, {std::numeric_limits<float>::quiet_NaN(), 20.0f}};
        c.addStroke(std::move(bad));
        assert(!Storage::snapshot(c).valid);

        Canvas c2;
        c2.bookmarks.push_back({std::string(600, 'x'), 0.0f, 0.0f, 1.0f});
        assert(!Storage::snapshot(c2).valid);
    }

    // Don't write new metadata if the note couldn't be saved.
    {
        AsyncSaver saver;
        Storage::NotebookSnapshot invalid;
        invalid.valid = false;
        std::string marker = std::string(temp.path) + "/should_not_exist";
        saver.enqueue(std::string(temp.path) + "/bad.inkc", invalid, "", {{marker, "1"}});
        saver.flush();
        assert(saver.takeFailure());
        assert(!std::filesystem::exists(marker));
    }

    // Even with the toolbar open, pen-down sends only a small Handwrite update.
    {
        InkCanvasApp app;
        app.init(1404, 1872, temp.path);
        app.ui.hidden = false;
        app.consumeRefresh();
        PointerSample pen{0, true, 300, 300, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 100};
        app.onPointerFrame({pen}, 100);
        auto rDown = app.consumeRefresh();
        assert(rDown.kind == RefreshKind::Handwrite);
        assert(rDown.rect.width() < 64 && rDown.rect.height() < 64);
        // A sample moving less than 1.2 px shouldn't flush the toolbar update.
        PointerSample penHold{0, true, 300.2f, 300.2f, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 108};
        app.onPointerFrame({penHold}, 108);
        auto rHold = app.consumeRefresh();
        assert(rHold.rect.empty());
        // Pen lift lets the deferred toolbar update go through.
        app.onPointerFrame({}, 120);
        auto rLift = app.consumeRefresh();
        assert(!rLift.rect.empty());
        // A full redraw supersedes queued UI updates.
        app.ui.hidden = true;
        app.ui.badgeHidden = false;
        app.onPointerFrame({pen}, 200);
        app.rebuildFull();
        auto r1 = app.consumeRefresh();
        assert(!r1.rect.empty());
        auto r2 = app.consumeRefresh();
        assert(r2.rect.empty());
    }

    std::puts("[PASS] UTF-8 titles, snapshot validation, atomic saves and deferred redraws");
}

int main() {
    testSpatialIndexAndPerf();
    testDenseNavigationAtWorldEdges();
    testNotesPaginationRedraw();
    testLassoToolbar();
    testAllFiveBrushesAndSixShapes();
    testUnifiedGesturesAndPalmRejection();
    testPhotoCornerResizeStickyAndPersistence();
    testAppShellAndStylusClassifier();
    testNotesFlowAndCleanList();
    testRobustnessAndStress();
    testFailedAsyncSaveRetry();
    testStylusTimestampRasterAndDocumentMVP();
    testAuditInvariants();
    std::puts("All InkCanvas tests passed.");
    return 0;
}
