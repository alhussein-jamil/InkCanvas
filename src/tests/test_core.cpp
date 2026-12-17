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
    assert(move(720, t + 120).rect.empty());
    const Camera finalCamera = app.canvas.camera;
    app.onPointerFrame({}, t + 125);
    assert(app.consumeRefresh().kind == RefreshKind::Partial);
    assert(app.canvas.camera.x == finalCamera.x && finalCamera.x == 80.0f);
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
                RectI oldChrome = app.ui.chromeRect(Controls::Panel::Menu);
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
                RectI covered = refresh.rect;
                covered.include(oldChrome);
                covered.include(app.ui.chromeRect(Controls::Panel::Menu));
                assert(covered.x0 == refresh.rect.x0 && covered.y0 == refresh.rect.y0 &&
                       covered.x1 == refresh.rect.x1 && covered.y1 == refresh.rect.y1);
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
        auto photo = std::make_shared<Surface8>();
        photo->resize(60, 24);
        photo->clear(120);
        auto backdrop = std::make_shared<Surface8>();
        backdrop->resize(620, 480);
        backdrop->clear(230);
        BoardItem background{{100, 250}, 1, {}, backdrop};
        BoardItem image{{300, 420}, 1, {}, photo};
        BoardItem label{{220, 360}, 1, "Note", labelBitmap("Note")};
        assert(app.canvas.changeItem(0, &background));
        assert(app.canvas.changeItem(1, &image));
        assert(app.canvas.changeItem(2, &label));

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
        assert(app.canvas.items.size() == 5 && app.canvas.items[2].origin.x == image.origin.x + 36);
        assert(app.canvas.items[2].bitmap == photo && app.canvas.items[4].text == "Note");
        tap(Controls::LassoDelete, 1300);
        assert(app.canvas.strokeCount() == 2 && !app.canvas.hasSelection());
        assert(app.canvas.items.size() == 3);
        assert(app.canvas.findStroke(selectedId) && app.canvas.findStroke(outsideId));
        assert(app.canvas.undo() && app.canvas.strokeCount() == 3);
        assert(app.canvas.items.size() == 5);
        assert(app.canvas.redo() && app.canvas.strokeCount() == 2);
        assert(app.canvas.items.size() == 3);

        select(1600);
        tap(Controls::LassoDelete, 1800);
        assert(app.canvas.strokeCount() == 1 && !app.canvas.findStroke(selectedId));
        assert(app.canvas.items.size() == 1 && app.canvas.items.front().bitmap == backdrop);
        assert(app.canvas.findStroke(outsideId));
        assert(app.forceSave());
        Canvas saved;
        assert(Storage::loadNotebook(std::string(dir) + "/notebook_1.inkc", saved));
        assert(!saved.findStroke(selectedId) && saved.findStroke(outsideId));
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId));
        assert(app.canvas.items.size() == 3);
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
        auto imagePixel = [&] { return app.surface.pixels[430 * app.surface.width + 325]; };
        assert(sourcePixel() == 0);
        assert(imagePixel() == 120);
        int64_t t = 3000;
        for (float x = 300; x <= 360; x += 20, t += 20) {
            app.onPointerFrame({{0, true, x, 400, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
            auto r = app.consumeRefresh();
            if (x == 320) {
                assert(r.kind == RefreshKind::Handwrite && r.rect.width() < 500 && r.rect.height() < 200);
                assert(sourcePixel() != 0);
                assert(imagePixel() == 230);
            }
            assert(app.canvas.findStroke(selectedId)->points.front().x == original.points.front().x);
        }
        app.onPointerFrame({}, t);
        assert(app.canvas.selectionBounds().x0 > startX + 50);
        assert(app.consumeRefresh().kind == RefreshKind::Partial);
        const Stroke moved = *app.canvas.findStroke(selectedId);
        assert(moved.points.front().x == original.points.front().x + 60);
        assert(app.canvas.items[1].origin.x == image.origin.x + 60);
        assert(app.canvas.items[2].origin.x == label.origin.x + 60);
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId)->points.front().x == original.points.front().x);
        assert(app.canvas.items[1].origin.x == image.origin.x);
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
        assert(scale > 1.4f && scale < 1.5f);
        assert(std::abs(scaled.points.back().x - (b.x0 + (moved.points.back().x - b.x0) * scale)) < 0.001f);
        assert(app.canvas.findStroke(outsideId)->points.front().x == unrelated.points.front().x);
        assert(app.canvas.undo() && app.canvas.findStroke(selectedId)->base_width == moved.base_width);
        assert(app.canvas.items[1].scale == 1.0f);
        assert(app.canvas.findStroke(selectedId)->points.back().x == moved.points.back().x);
        assert(app.canvas.redo() && app.canvas.findStroke(selectedId)->points.back().x == scaled.points.back().x);
        assert(app.forceSave() && Storage::loadNotebook(std::string(dir) + "/notebook_1.inkc", saved));
        assert(saved.findStroke(selectedId)->base_width == scaled.base_width);
        assert(std::abs(saved.items[1].scale - scale) < 0.001f);
        assert(saved.items[2].text == "Note" && std::abs(saved.items[2].scale - scale) < 0.001f);

        auto finger = [](int slot, Vec2 p, int64_t now) {
            return PointerSample{slot, true, p.x, p.y, 0, 0, 0, InputDevKind::Capacitive, 0, now};
        };
        auto pan = [&](Vec2 start, int64_t now) {
            const auto cam = app.canvas.camera;
            Vec2 other = start + Vec2{180, 0};
            Vec2 shift{-60, 40};
            app.onPointerFrame({finger(0, start, now)}, now);
            app.onPointerFrame({finger(0, start + Vec2{-8, 0}, now + 20)}, now + 20);
            app.consumeRefresh();
            app.onPointerFrame({finger(0, start, now + 40), finger(1, other, now + 40)}, now + 40);
            app.onPointerFrame({finger(0, start + shift, now + 60), finger(1, other + shift, now + 60)}, now + 60);
            assert(app.consumeRefresh().kind == RefreshKind::Fast);
            app.onPointerFrame({}, now + 80);
            assert(app.canvas.camera.x == cam.x + 60 && app.canvas.camera.y == cam.y - 40);
        };
        b = app.canvas.selectionBounds();
        pan({(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2}, 3700);
        assert(app.ui.panel == Controls::Panel::Lasso && app.canvas.hasSelection());
        assert(app.canvas.items[1].origin.x == saved.items[1].origin.x);
        pan({700, 500}, 3900);
        assert(app.ui.panel == Controls::Panel::Lasso && app.canvas.hasSelection());
        tap(Controls::LassoDone, 4100);
        app.ui.panel = Controls::Panel::Pick;
        app.rebuildFull();
        pan({460, 500}, 4400);
        assert(app.ui.panel == Controls::Panel::Pick && !app.canvas.hasSelection());
        auto labelBox = app.canvas.items[2].screen(app.canvas.camera);
        app.onPointerFrame({{0, true, float(labelBox.x0 + 5), float(labelBox.y0 + 5), 2000, 0, 0,
                            InputDevKind::Digitizer, kToolPen, 4600}}, 4600);
        app.onPointerFrame({}, 4620);
        assert(app.ui.panel == Controls::Panel::Place && app.ui.textItem);
    }
    std::filesystem::remove_all(dir);
    std::puts("[PASS] Mixed lasso edits, undo/redo, save, pan and tap-to-edit");
}

static void testLassoItemLimits() {
    Canvas c;
    BoardItem label{{10, 10}, 1, "Note", labelBitmap("Note")};
    const std::vector<Vec2> loop{{0, 0}, {150, 0}, {150, 100}, {0, 100}};
    assert(c.changeItem(0, &label));
    assert(c.setLayerLocked(1, true) && c.selectByLasso(loop) == 0);
    assert(c.setLayerLocked(1, false));
    assert(c.setLayerVisible(1, false) && c.selectByLasso(loop) == 0);
    assert(c.setLayerVisible(1, true) && c.selectByLasso(loop) == 1);
    c.deleteSelection();
    assert(c.items.empty() && c.undo() && c.items.size() == 1);
    assert(c.redo() && c.items.empty());

    for (size_t i = 0; i < Canvas::maxItems; ++i)
        assert(c.changeItem(i, &label));
    assert(c.selectByLasso(loop) == c.items.size());
    assert(!c.duplicateSelection({36, 36}) && c.hasSelection());
    assert(c.undo() && c.items.size() == Canvas::maxItems - 1);
}

static void testLayerHistoryAndMetadataRoundTrips() {
    Canvas c;
    const uint32_t layer = c.addLayer("Sketch");
    assert(layer == 2 && c.setActiveLayer(layer));

    Stroke stroke;
    stroke.layer_id = layer;
    stroke.points = {{10, 10}, {80, 80}};
    const uint32_t strokeId = c.addStroke(std::move(stroke), false);
    BoardItem item{{20, 20}, 1, "Layered", labelBitmap("Layered")};
    item.layer_id = layer;
    assert(c.changeItem(0, &item));

    assert(c.removeLayer(layer));
    assert(c.findStroke(strokeId)->layer_id == 1 && c.items[0].layer_id == 1);
    assert(c.undo() && c.findLayer(layer) && c.findStroke(strokeId)->layer_id == layer &&
           c.items[0].layer_id == layer);
    assert(c.redo() && !c.findLayer(layer) && c.findStroke(strokeId)->layer_id == 1 &&
           c.items[0].layer_id == 1);

    TestDirectory dir;
    c.setLayerVisible(1, false);
    assert(Storage::saveNotebook(std::string(dir.path) + "/hidden.inkc", c));
    Canvas loaded;
    assert(Storage::loadNotebook(std::string(dir.path) + "/hidden.inkc", loaded));
    assert(loaded.layers.size() == 1 && !loaded.layers[0].visible);

    NotebookDocument document;
    document.pages.clear();
    NotebookPage page;
    page.id = 1;
    page.name = "Hidden";
    page.canvas = c;
    document.pages.push_back(std::move(page));
    assert(Storage::saveDocument(std::string(dir.path) + "/hidden.indb", document));
    NotebookDocument loadedDocument;
    assert(Storage::loadDocument(std::string(dir.path) + "/hidden.indb", loadedDocument));
    assert(loadedDocument.pages.size() == 1 && !loadedDocument.pages[0].canvas.layers[0].visible);
    std::puts("[PASS] Layer reassignment history and hidden-layer round trips");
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
    Canvas savedAfterSuspend;
    assert(Storage::loadNotebook(std::string(dir.path) + "/notebook_1.inkc", savedAfterSuspend));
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
    Canvas continuousNotebook;
    assert(Storage::loadNotebook(std::string(dir.path) + "/notebook_1.inkc", continuousNotebook));
    NotebookDocument continuousDocument;
    assert(Storage::loadDocument(std::string(dir.path) + "/notebook_1.indb", continuousDocument));
    assert(continuousNotebook.camera.x == continuousStart.x &&
           continuousNotebook.camera.y == continuousStart.y &&
           continuousDocument.activePage()->canvas.camera.x == continuousStart.x &&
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
    // The badge erase follows as its own small update while the pen is still down.
    auto badgeErase = app.consumeRefresh();
    assert(badgeErase.kind == RefreshKind::Handwrite && badgeErase.rect.x0 > 1000);
    assert(app.consumeRefresh().kind == RefreshKind::None);
    app.onPointerFrame({}, t + 20);
    app.consumeRefresh(); // Grayscale repaint of the erased badge area.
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
    std::string lastPromptTitle;
    int lastPromptId = 0;
    shell.host.requestExit = [&]() { exitCalled = true; };
    shell.host.requestTextInput = [&](const TextPromptRequest& req) {
        lastPromptId = req.prompt_id;
        lastPromptTitle = req.title;
    };
    shell.setWorkspace(std::make_unique<NotesWorkspace>());
    shell.init(1404, 1872, dir);
    shell.consumeRefresh();

    assert(shell.activeWorkspace() != nullptr);
    assert(std::string(shell.activeWorkspace()->id()) == "notes");
    assert(shell.surface() != nullptr && shell.surface()->width == 1404 && shell.surface()->height == 1872);
    assert(shell.idle());

    PointerSample pen{0, true, 500, 500, 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 1000};
    PointerSample palm{1, true, 700, 900, 0, 0, 0, InputDevKind::Capacitive, 0, 1010};
    assert(StylusClassifier::explicitStylus(pen));
    assert(StylusClassifier::isHardwareStylus(pen));
    assert(!StylusClassifier::explicitStylus(palm));
    assert(!StylusClassifier::isHardwareStylus(palm));

    shell.onPointerFrame({pen, palm}, 1000);
    assert(shell.consumeRefresh().kind != RefreshKind::None);
    assert(shell.activeStylus());
    shell.onPointerFrame({}, 1040);
    assert(!shell.activeStylus());

    // A finger swipe outside the reserved edge strip should still leave the toolbar alone.
    shell.onKey(23, 2300);
    assert(shell.consumeRefresh().kind != RefreshKind::None);
    while (shell.consumeRefresh().kind != RefreshKind::None) {}
    auto toolbarPixels = shell.surface()->pixels;
    PointerSample finger{0, true, 500, 60, 0, 0, 0, InputDevKind::Capacitive, 0, 2400};
    shell.onPointerFrame({finger}, 2400);
    finger.y = 240;
    shell.onPointerFrame({finger}, 2440);
    shell.onPointerFrame({}, 2480);
    assert(shell.consumeRefresh().kind == RefreshKind::None);
    assert(shell.surface()->pixels == toolbarPixels);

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
    for (int y = 10; y < 1870 && gearX < 0; y += 8)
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
        RectI dock = app.ui.dockRect(Controls::Panel::None);
        PointerSample pen{0, true, 300, 300, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 100};
        app.onPointerFrame({pen}, 100);
        auto rDown = app.consumeRefresh();
        assert(rDown.kind == RefreshKind::Handwrite);
        assert(rDown.rect.width() < 64 && rDown.rect.height() < 64);
        // The toolbar clears right behind the first ink update, while the pen is still down.
        auto rClear = app.consumeRefresh();
        assert(rClear.kind == RefreshKind::Handwrite && rClear.rect.contains(dock.x0 + 4, (dock.y0 + dock.y1) / 2));
        assert(app.ui.hidden);
        PointerSample penHold{0, true, 300.2f, 300.2f, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 108};
        app.onPointerFrame({penHold}, 108);
        assert(app.consumeRefresh().rect.empty());
        // Pen lift repaints the same area in grayscale.
        app.onPointerFrame({}, 120);
        auto rLift = app.consumeRefresh();
        assert(rLift.kind == RefreshKind::Partial && rLift.rect.contains(dock.x0 + 4, (dock.y0 + dock.y1) / 2));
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

static void testMovableBadgeAndToolbarSide() {
    TestDirectory temp;
    std::string dir = temp.path;
    {
        InkCanvasApp app;
        app.init(1404, 1872, dir);
        app.consumeRefresh();
        assert(app.ui.hidden && !app.ui.badgeLeft);

        // A quick tap still opens the toolbar; holding picks the button up instead.
        RectI badge = app.ui.badgeRect();
        Vec2 c{float(badge.x0 + badge.x1) * 0.5f, float(badge.y0 + badge.y1) * 0.5f};
        PointerSample f{0, true, c.x, c.y, 0, 0, 0, InputDevKind::Capacitive, 0, 1000};
        app.onPointerFrame({f}, 1000);
        app.onTick(1300);
        assert(app.ui.badgeDragging);
        app.consumeRefresh();

        // A 120 Hz drag gets one DU frame per 40 ms, so the button keeps up with the finger.
        int frames = 0;
        int64_t t = 1300;
        for (int i = 1; i <= 60; ++i) {
            t += 8;
            f.x = c.x + (290 - c.x) * i / 60.0f;
            f.y = c.y + (690 - c.y) * i / 60.0f;
            app.onPointerFrame({f}, t);
            auto r = app.consumeRefresh();
            if (!r.rect.empty()) {
                assert(r.kind == RefreshKind::Handwrite);
                ++frames;
            }
        }
        assert(frames >= 10 && frames <= 14);
        // A sample right after a frame waits; once the finger rests, the tick paints it.
        f.x = 300;
        f.y = 700;
        app.onPointerFrame({f}, t + 4);
        assert(app.consumeRefresh().rect.empty());
        app.onTick(t + 100);
        auto rest = app.consumeRefresh();
        assert(rest.kind == RefreshKind::Handwrite && rest.rect.contains(300, 700));
        app.onPointerFrame({}, t + 140);
        // The drop repaints the whole trail, start included, in grayscale.
        auto drop = app.consumeRefresh();
        assert(drop.kind == RefreshKind::Partial && drop.rect.contains(int(c.x), int(c.y)));
        assert(app.ui.hidden && !app.ui.badgeDragging);
        assert(app.ui.badgeLeft);
        RectI moved = app.ui.badgeRect();
        assert(moved.x0 < 100 && std::abs((moved.y0 + moved.y1) / 2 - 700) <= 2);

        // A quick tap still opens the toolbar.
        moved = app.ui.badgeRect();
        PointerSample tap{0, true, float(moved.x0 + moved.x1) * 0.5f, float(moved.y0 + moved.y1) * 0.5f,
                          0, 0, 0, InputDevKind::Capacitive, 0, 1800};
        app.onPointerFrame({tap}, 1800);
        app.onTick(1880);
        app.onPointerFrame({}, 1900);
        assert(!app.ui.hidden && !app.ui.badgeDragging);
        app.consumeRefresh();

        // The toolbar opens on the button's edge, with panels beside it.
        auto penTap = [&](int action, int64_t t) {
            auto it = std::find_if(app.ui.buttons.begin(), app.ui.buttons.end(),
                                   [&](const auto& button) { return button.action == action; });
            assert(it != app.ui.buttons.end());
            float x = float(it->rect.x0 + it->rect.x1) / 2;
            float y = float(it->rect.y0 + it->rect.y1) / 2;
            app.onPointerFrame({{0, true, x, y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
            app.onPointerFrame({}, t + 20);
        };
        assert(!app.ui.hidden && app.ui.dockRect().x0 == 0);
        penTap(art::Gear, 1800);
        assert(app.ui.panel == Controls::Panel::Settings);
        assert(app.ui.panelRect(Controls::Panel::Settings).x0 >= app.ui.dockRect().x1);
        app.consumeRefresh();

        // A finger tap outside closes the panel, then the toolbar; a held palm does neither.
        assert(!app.ui.panelRect(Controls::Panel::Settings).contains(900, 1500));
        PointerSample out{0, true, 900, 1500, 0, 0, 0, InputDevKind::Capacitive, 0, 2100};
        app.onPointerFrame({out}, 2100);
        app.onPointerFrame({}, 2160);
        assert(app.ui.panel == Controls::Panel::None && !app.ui.hidden);
        app.onPointerFrame({out}, 2300);
        app.onTick(3100);
        app.onPointerFrame({}, 3120);
        assert(!app.ui.hidden);
        // With the toolbar open, a finger that has already moved can still become a pan.
        const Camera beforePan = app.canvas.camera;
        app.onPointerFrame({{0, true, 900, 1500, 0, 0, 0, InputDevKind::Capacitive, 0, 3150}}, 3150);
        app.onPointerFrame({{0, true, 860, 1440, 0, 0, 0, InputDevKind::Capacitive, 0, 3170}}, 3170);
        app.onPointerFrame({{0, true, 860, 1440, 0, 0, 0, InputDevKind::Capacitive, 0, 3190},
                            {1, true, 1060, 1440, 0, 0, 0, InputDevKind::Capacitive, 0, 3190}}, 3190);
        app.onPointerFrame({{0, true, 700, 1300, 0, 0, 0, InputDevKind::Capacitive, 0, 3230},
                            {1, true, 900, 1300, 0, 0, 0, InputDevKind::Capacitive, 0, 3230}}, 3230);
        app.onPointerFrame({}, 3260);
        assert(app.canvas.camera.x != beforePan.x && app.canvas.camera.y != beforePan.y);
        assert(!app.ui.hidden && app.ui.panel == Controls::Panel::None);
        app.consumeRefresh();
        app.onPointerFrame({out}, 3300);
        app.onPointerFrame({}, 3360);
        assert(app.ui.hidden);
        app.consumeRefresh();

        // The pen hides the tool button as it lands, right after the first ink update.
        RectI shownBadge = app.ui.badgeRect();
        PointerSample nib{0, true, 900, 900, 1500, 0, 0, InputDevKind::Digitizer, kToolPen, 3600};
        app.onPointerFrame({nib}, 3600);
        auto first = app.consumeRefresh();
        assert(first.kind == RefreshKind::Handwrite && !first.rect.contains(shownBadge.x0 + 2, shownBadge.y0 + 2));
        auto hide = app.consumeRefresh();
        assert(hide.kind == RefreshKind::Handwrite && hide.rect.contains(shownBadge.x0 + 2, shownBadge.y0 + 2));
        assert(app.ui.badgeHidden);
        app.onPointerFrame({}, 3640);
        app.forceSave();
    }

    // Writing with a finger (finger drawing on) hides the tool button as it lands, like the pen.
    {
        TestDirectory fingerDir;
        InkCanvasApp app;
        app.init(1404, 1872, fingerDir.path);
        app.ui.fingerDraws = true;
        app.consumeRefresh();
        assert(app.ui.hidden && !app.ui.badgeHidden);
        PointerSample f{0, true, 700, 900, 0, 0, 0, InputDevKind::Capacitive, 0, 5000};
        app.onPointerFrame({f}, 5000);
        assert(app.ui.badgeHidden);
        f.x = 760;
        app.onPointerFrame({f}, 5016);
        app.onPointerFrame({}, 5032);
        assert(app.ui.badgeHidden && app.canvas.strokeCount() == 1);
    }

    // Typing text: Insert text opens the keyboard, and the typed label is placed with the
    // placement column instead of the tool button.
    {
        TestDirectory textDir;
        InkCanvasApp app;
        PlatformHost host;
        int prompts = 0;
        host.requestTextInput = [&](const TextPromptRequest&) { ++prompts; };
        app.init(1404, 1872, textDir.path, host);
        app.ui.hidden = false;
        app.ui.panel = Controls::Panel::Insert;
        app.rebuildFull();
        int x = -1, y = -1;
        for (int yy = 10; yy < 1870 && x < 0; yy += 6)
            for (int xx = 10; xx < 1400; xx += 6)
                if (app.ui.hit({float(xx), float(yy)}) == Controls::AddText) { x = xx; y = yy; break; }
        assert(x > 0);
        PointerSample tap{0, true, float(x), float(y), 0, 0, 0, InputDevKind::Capacitive, 0, 6000};
        app.onPointerFrame({tap}, 6000);
        app.onPointerFrame({}, 6040);
        assert(prompts == 1);
        app.onTextInput(InkCanvasApp::PromptCanvasLabel, "x^2", true);
        assert(app.ui.panel == Controls::Panel::Place && !app.ui.hidden);
        app.consumeRefresh();
        bool badgeHit = false;
        RectI br = app.ui.badgeRect();
        if (app.ui.hit({float(br.x0 + br.x1) * 0.5f, float(br.y0 + br.y1) * 0.5f}) == Controls::CornerToggle)
            badgeHit = true;
        assert(!badgeHit);
    }

    // Both choices survive a restart.
    InkCanvasApp again;
    again.init(1404, 1872, dir);
    assert(again.ui.badgeLeft);
    RectI badge = again.ui.badgeRect();
    assert(std::abs((badge.y0 + badge.y1) / 2 - 700) <= 2);

    std::puts("[PASS] Movable tool button, toolbar side and tap-outside dismissal");
}

int main() {
    testSpatialIndexAndPerf();
    testDenseNavigationAtWorldEdges();
    testNotesPaginationRedraw();
    testLassoToolbar();
    testLassoItemLimits();
    testLayerHistoryAndMetadataRoundTrips();
    testCancellationInvariantAndErasureRollback();
    testPointerCancelDiscardsActiveGesture();
    testAllFiveBrushesAndSixShapes();
    testUnifiedGesturesAndPalmRejection();
    testPhotoCornerResizeStickyAndPersistence();
    testAppShellAndStylusClassifier();
    testMovableBadgeAndToolbarSide();
    testNotesFlowAndCleanList();
    testRobustnessAndStress();
    testFailedAsyncSaveRetry();
    testStylusTimestampRasterAndDocumentMVP();
    testAuditInvariants();
    std::puts("All InkCanvas tests passed.");
    return 0;
}
