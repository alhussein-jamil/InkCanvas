#include "../app/shell.hpp"
#include "../platform/ink_preview.hpp"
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

static Canvas loadSavedCanvas(const std::string& dir) {
    NotebookDocument document;
    assert(Storage::loadDocument(dir + "/notebook_1.indb", document));
    return std::move(document.activePage()->canvas);
}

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
                app.ui.notes.push_back({"note_" + std::to_string(i), "Note " + std::to_string(i), {}, nullptr});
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
        auto saved = loadSavedCanvas(dir);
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
        assert(app.forceSave());
        saved = loadSavedCanvas(dir);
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

    Canvas selection;
    const uint32_t second = selection.addLayer("Second");
    assert(selection.setActiveLayer(1));
    Stroke recent;
    recent.points = {{10, 10}, {20, 20}};
    uint32_t recentId = selection.addStroke(recent);
    assert(selection.setActiveLayer(second));
    assert(selection.undo() && !selection.findStroke(recentId));
    assert(selection.activeLayerId == second);

    Canvas clear;
    Stroke base;
    base.layer_id = 1;
    base.points = {{10, 10}, {20, 20}};
    uint32_t baseId = clear.addStroke(base);
    BoardItem baseItem{{40, 40}, 1, "Base", labelBitmap("Base")};
    baseItem.layer_id = 1;
    assert(clear.changeItem(0, &baseItem));
    uint32_t visible = clear.addLayer("Visible");
    Stroke other;
    other.layer_id = visible;
    other.points = {{50, 50}, {60, 60}};
    uint32_t otherId = clear.addStroke(other);
    uint32_t hidden = clear.addLayer("Hidden");
    Stroke hiddenInk;
    hiddenInk.layer_id = hidden;
    hiddenInk.points = {{70, 70}, {80, 80}};
    uint32_t hiddenId = clear.addStroke(hiddenInk);
    assert(clear.setLayerVisible(hidden, false));
    uint32_t locked = clear.addLayer("Locked");
    Stroke lockedInk;
    lockedInk.layer_id = locked;
    lockedInk.points = {{90, 90}, {100, 100}};
    uint32_t lockedId = clear.addStroke(lockedInk);
    assert(clear.setLayerLocked(locked, true));
    assert(!clear.clearLayer(hidden) && !clear.clearLayer(locked));
    assert(clear.setActiveLayer(1) && clear.clearLayer(1));
    assert(!clear.findStroke(baseId) && clear.items.empty());
    assert(clear.findStroke(otherId) && clear.findStroke(hiddenId) && clear.findStroke(lockedId));
    assert(clear.undo() && clear.findStroke(baseId) && clear.items.size() == 1);
    assert(clear.redo() && !clear.findStroke(baseId) && clear.items.empty());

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

    Surface8 replay;
    replay.resize(app.surface.width, app.surface.height);
    ShapeKind shapes[] = {ShapeKind::Line, ShapeKind::Arrow, ShapeKind::Rect, ShapeKind::Circle, ShapeKind::Triangle, ShapeKind::Axes};
    for (int i = 0; i < 6; ++i) {
        app.ui.activeShape = shapes[i];
        app.ui.tool = art::Line;
        drawPen(650 + (i % 2) * 320, 200 + (i / 2) * 260, 880 + (i % 2) * 320, 380 + (i / 2) * 260);
        app.canvas.render(replay, {0, 0, replay.width, replay.height});
        assert(replay.pixels == app.surface.pixels);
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
    std::puts("[PASS] Palm rejection, finger drawing, history and zoom display in four rotations");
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
    Surface8 scan;
    scan.resize(1793, 5);
    scan.fillRect(0, 0, 1793, 5, 147);
    const auto scanPath = dir + "/scan.png";
    assert(Storage::exportPNG(scanPath, scan));
    auto fitted = importImage(scanPath);
    assert(fitted && fitted->width == 1792 && fitted->height == 5);
    assert(std::all_of(fitted->pixels.begin(), fitted->pixels.end(), [](auto p) { return p == 147; }));
    fs::remove(scanPath);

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
    auto loaded = loadSavedCanvas(dir);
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
    assert(tapAction(Controls::SearchNotes, 1250));
    app.onTextInput(NotesWorkspace::PromptSearch, "aLGeBra", true);
    assert(app.ui.notes.size() == 1 && app.ui.notes.front().title == "Linear Algebra");
    assert(tapAction(Controls::SearchNotes, 1290) && app.ui.notes.size() == 3);

    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-notes.png", app.surface);
    }

    // The action menu keeps deletion away from the title.
    assert(tapAction(Controls::MoreRow + 2, 1310));
    assert(tapAction(Controls::DeleteRow + 2, 1340));
    assert(app.ui.notes.size() == 3);
    assert(app.ui.screen == Controls::Screen::Delete);
    assert(tapAction(Controls::Back, 1400));
    assert(app.ui.notes.size() == 3 && app.ui.deletingNote.empty());
    assert(tapAction(Controls::MoreRow + 2, 1420));
    assert(tapAction(Controls::DeleteRow + 2, 1450));
    assert(tapAction(Controls::ConfirmDelete, 1500));
    assert(app.ui.notes.size() == 2);

    // Deleting the last readable note must not silently create a replacement.
    std::ofstream(dir + "/notebook_1.indb", std::ios::binary | std::ios::trunc).write("bad", 3);
    std::ofstream(dir + "/notebook_2.indb", std::ios::binary | std::ios::trunc).write("bad", 3);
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
    assert(tapAction(Controls::MoreRow + currentRow, 1570));
    assert(tapAction(Controls::DeleteRow + currentRow, 1600));
    assert(tapAction(Controls::ConfirmDelete, 1620));
    assert(app.forceSave());
    assert(!std::filesystem::exists(dir + "/notebook_3.indb"));
    assert(!std::filesystem::exists(dir + "/notebook_4.indb"));
    assert(app.ui.notes.size() == 2);

    // Opening an unreadable note reports the error instead of claiming it opened.
    if (app.ui.panel != Controls::Panel::Menu)
        assert(tapAction(art::Menu, 1640));
    int corruptRow = -1;
    for (int i = 0; i < int(app.ui.notes.size()); ++i)
        if (app.ui.notes[i].id == "notebook_1") corruptRow = i;
    assert(corruptRow >= 0 && tapAction(Controls::Note + corruptRow, 1660));
    assert(app.ui.hint == "Could not read note.");
    assert(app.ui.panel == Controls::Panel::Menu);

    // Hold a toolbar icon for 450 ms to get a tip without opening its panel.
    assert(tapAction(Controls::New, 1700));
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

    Canvas split;
    Stroke longLine;
    for (int i = 0; i < 7; ++i) longLine.points.push_back({float(i), 50});
    assert(split.commitInk(std::move(longLine), 3) && split.strokeCount() == 3);
    for (int i = 0; i < 3; ++i) {
        auto piece = split.findStroke(split.strokeOrder()[i]);
        assert(piece->points.front().x == i*2 && piece->points.back().x == i*2+2);
    }
    assert(split.undo() && split.strokeCount() == 0);
    assert(split.redo() && split.strokeCount() == 3);
    assert(Storage::snapshot(split).valid);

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

        // Start autosave after 2 seconds idle, then flush it with forceSave().
        a.onTick(t + 3000);
        a.forceSave();
        assert(fs::exists(dir + "/e2e/notebook_1.indb"));
        assert(!fs::exists(dir + "/e2e/notebook_1.inkc"));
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
        a.onTick(lt + 690);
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
        a.onTick(lt + 920);
        assert(a.canvas.strokeCount() == 1);

        // Pan away and jump back to the pinned view.
        a.canvas.bookmarks.push_back({"Pin 1", a.canvas.camera.x, a.canvas.camera.y, a.canvas.camera.zoom});
        float origX = a.canvas.camera.x;
        a.canvas.camera.x += 500.0f;
        assert(a.canvas.camera.x > origX + 400.0f);
    }

    std::puts("[PASS] Storage round-trip, corrupt files, 3,000-stroke erase, shape snap, lasso and autosave");
}

static void testNotebookSafety() {
    SpatialIndex index;
    for (unsigned i = 1; i <= 500; ++i) index.insert(i, {0,0,500,500});
    std::vector<uint32_t> hits;
    index.query({1,1,499,499}, hits);
    assert(hits.size() == 500);
    for (unsigned i = 0; i < hits.size(); ++i) assert(hits[i] == i+1);
    index.insert(UINT32_MAX-1, {0,0,500,500});
    index.remove(1);
    index.query({1,1,499,499}, hits);
    assert(hits.size() == 500 && hits.front() == 2 && hits.back() == UINT32_MAX-1);
    TestDirectory temp;
    const std::string dir = temp.path;
    NotebookDocument doc;
    Stroke ink;
    for (int i = 0; i < 256; ++i) ink.points.push_back({float(i),float(i+8)});
    doc.activePage()->canvas.addStroke(ink);
    doc.addPage();
    Storage::InactivePages cache;
    auto first = cache.capture(doc);
    doc.activePage()->canvas.addStroke(ink);
    auto second = cache.capture(doc);
    assert(first.pages[0].note == second.pages[0].note);
    assert(first.pages[1].note != second.pages[1].note);
    assert(Storage::writeDocument(dir+"/old.indb", first));
    NotebookDocument old;
    assert(Storage::loadDocument(dir+"/old.indb", old));
    assert(old.pages[1].canvas.strokeCount() == 0);
    assert(doc.switchTo(0));
    cache.checkout(1);
    doc.activePage()->canvas.addStroke(ink);
    assert(doc.switchTo(1));
    auto third = cache.capture(doc);
    assert(first.pages[0].note != third.pages[0].note);
    assert(Storage::writeDocument(dir+"/new.indb", third));
    assert(Storage::loadDocument(dir+"/new.indb", old, true));
    assert(old.pages.front().encoded && Storage::unpack(old.pages.front()));
    assert(old.pages.front().canvas.strokeCount() == 2 && old.activePage()->canvas.strokeCount() == 1);
    Storage::InactivePages tiny(1);
    assert(tiny.capture(doc).pages[0].note != tiny.capture(doc).pages[0].note);
    // A failed commit and a cancelled export must preserve existing data.
    std::string bytes;
    assert(Storage::readFile(dir+"/new.indb", bytes, 50000));
    third.pages.back().id = third.pages.front().id;
    assert(!Storage::writeDocument(dir+"/new.indb", third));
    std::string after;
    assert(Storage::readFile(dir+"/new.indb", after, 50000) && bytes == after);
    std::atomic<bool> cancel{true};
    assert(!exportPDF(dir+"/stop.pdf",dir+"/new.indb",1,2,cancel));
    assert(!std::filesystem::exists(dir+"/stop.pdf") && !std::filesystem::exists(dir+"/stop.pdf.tmp"));
    assert(Storage::writeTextAtomic(dir+"/new.title","École في باريس"));
    assert(Storage::writeTextAtomic(dir+"/new.folder","Term"));
    assert(Storage::writeTextAtomic(dir+"/new.indb.journal","journal"));
    // A shutdown after the title moved must reunite it with the original notebook.
    std::filesystem::create_directory(dir + "/.trash");
    const auto pending = dir + "/.trash/pending";
    const auto interrupted = dir + "/.trash/123-new";
    assert(Storage::writeTextAtomic(pending, "10001101\nnew\n123-new"));
    std::filesystem::rename(dir + "/new.title", interrupted + ".title");
    assert(Trash::recover(dir) && Trash::recover(dir));
    assert(std::filesystem::exists(dir + "/new.title") && !std::filesystem::exists(pending));
    assert(Trash::put(dir,"new"));
    auto files = Trash::list(dir);
    assert(files.size() == 1);
    // An interrupted restore leaves the primary in trash. Recovery must reverse the sidecar move.
    assert(Storage::writeTextAtomic(pending, "10001101\nnew\n" + files.front()));
    std::filesystem::rename(dir + "/.trash/" + files.front() + ".title", dir + "/new.title");
    assert(Trash::recover(dir) && !std::filesystem::exists(dir + "/new.title"));
    assert(Storage::saveDocument(dir+"/new.indb",NotebookDocument{}));
    assert(Trash::restore(dir,files.front(),"restored"));
    assert(Storage::readFile(dir+"/restored.indb",after,50000) && bytes == after);
    assert(Storage::readFile(dir+"/restored.indb.journal",after,50) && after=="journal");
    NoteLibrary library;
    std::vector<NoteLibrary::FolderInfo> folders;
    assert(library.scan(dir, folders));
    int matches = 0;
    library.filter("", "école في", false, [&](const auto& id, const auto&, const auto& folder) {
        assert(id=="restored" && folder=="Term");
        ++matches;
    });
    assert(matches == 1);
    // Only completed strokes may cross the autosave deadline.
    TestDirectory scratch;
    InkCanvasApp app;
    app.init(1404,1872,scratch.path);
    for (int i = 0; i <= 10; ++i) {
        int64_t now = 100 + i*1000;
        app.onPointerFrame({{0,true,100.f+i,350,2048,0,0,InputDevKind::Digitizer,kToolPen,now}}, now);
        if (i == 10) assert(!std::filesystem::exists(std::string(scratch.path)+"/notebook_1.indb"));
        app.onPointerFrame({},now+10);
    }
    assert(!app.canvas.dirty_flag);
    assert(app.forceSave() && loadSavedCanvas(scratch.path).strokeCount() == 11);
    std::puts("[PASS] Immutable captures, cold pages, failed commit, cancellation, restore collision and save deadline");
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
    assert(app.ui.screen == Controls::Screen::SaveError && app.canvas.dirty_flag);
    assert(!app.forceSave());
    assert(app.canvas.dirty_flag);
    assert(app.ui.hint.find("Save failed") != std::string::npos);
    assert(std::filesystem::remove(dir));
    assert(std::filesystem::create_directory(dir));
    assert(app.forceSave());
    auto loaded = loadSavedCanvas(dir);
    assert(loaded.strokeCount() == 1);
    std::puts("[PASS] Failed background save remains dirty and can be retried");
}

static void testStylusTimestampRasterAndDocument() {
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
    assert(document.pages[0].canvas.findLayer(layer));

    std::string indb = dir + "/notebook.indb";
    assert(Storage::saveDocument(indb, document));
    NotebookDocument loaded;
    assert(Storage::loadDocument(indb, loaded));
    assert(loaded.pageCount() == 2);
    assert(loaded.pages[0].canvas.findStroke(1) != nullptr);
    const Stroke* savedStroke = loaded.pages[0].canvas.findStroke(1);
    assert(savedStroke->points[0].tilt_x == 600);
    assert(savedStroke->points[0].tilt_y == -300);
    assert(savedStroke->points[0].timestamp_us == 1000);
    assert(loaded.pages[0].canvas.layers.size() == 2);

    std::string svg = dir + "/notebook.svg";
    loaded.pages[1].canvas.items.push_back({{100, 100}, 1, "Note", labelBitmap("Note")});
    assert(Storage::exportSVG(svg, loaded.pages[1].canvas));
    std::string svgText;
    assert(Storage::readFile(svg, svgText, 4000000));
    assert(svgText.find("<svg") == 0);

    std::ofstream corrupt(dir + "/corrupt.indb", std::ios::binary);
    corrupt << "not a document";
    corrupt.close();
    NotebookDocument rejected;
    assert(!Storage::loadDocument(dir + "/corrupt.indb", rejected));

    // Reject notebooks carrying a newer format version or trailing sections.
    std::string futureBytes;
    assert(Storage::readFile(indb, futureBytes, 4000000) && futureBytes.size() >= 12);
    futureBytes[4] = 2;
    std::string futurePath = dir + "/future.indb";
    std::ofstream(futurePath, std::ios::binary) << futureBytes;
    assert(!Storage::loadDocument(futurePath, rejected));
    futureBytes[4] = 1;
    futureBytes[futureBytes.size() - 4] = 1;
    std::string sectionPath = dir + "/section.indb";
    std::ofstream(sectionPath, std::ios::binary) << futureBytes;
    assert(!Storage::loadDocument(sectionPath, rejected));

    for (auto file : {"diagram.png", "diagram.JPEG", "scan.bmp"})
        assert(classifyImport(file) == ImportKind::Image);
    assert(classifyImport("note.inkc") == ImportKind::Page);
    assert(classifyImport("folder/book.indb") == ImportKind::Notebook);
    assert(classifyImport("paper.pdf") == ImportKind::Unknown);
    assert(classifyImport("archive.zip") == ImportKind::Unknown);
    assert(classifyImport("folder.pdf/README") == ImportKind::Unknown);

    std::puts("[PASS] Stylus timestamps, tilt, tool classification, bounded rasterization and document storage");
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
        Storage::DocumentSnapshot invalid;
        Storage::NotebookSnapshot bad;
        bad.valid = false;
        invalid.pages.emplace_back(1, "Page 1", std::move(bad));
        std::string marker = std::string(temp.path) + "/should_not_exist";
        saver.enqueue(std::string(temp.path) + "/bad.indb", std::move(invalid), "", {{marker, "1"}});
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

static void testStableInkShade() {
    TestDirectory temp;
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);
    app.ui.hidden = false;
    app.ui.activeBrush = ToolType::Highlighter;
    app.ui.panel = Controls::Panel::Brushes;
    app.rebuildFull();
    assert(!app.ui.buttons.empty());
    assert(std::none_of(app.ui.buttons.begin(), app.ui.buttons.end(), [](const auto& target) {
        return target.action >= Controls::Shade0 && target.action <= Controls::Shade5;
    }));

    Canvas canvas;
    Surface8 image;
    image.resize(240, 160);
    RectI full{0, 0, 240, 160};
    auto pixel = [&](int x, int y) { return image.pixels[y * image.width + x]; };
    auto render = [&] { canvas.render(image, full); };
    Stroke line;
    line.gray = 160;
    line.base_width = 6;
    line.points = {{10, 60}, {80, 60}, {80, 60}, {220, 60}};
    canvas.addStroke(line);
    render();
    assert(pixel(80, 60) == 160);
    Stroke cross = line;
    cross.points = {{80, 20}, {80, 100}};
    canvas.addStroke(cross);
    render();
    assert(pixel(80, 60) == 160 && pixel(100, 60) == 160);
    auto crossed = image.pixels;
    assert(canvas.undo());
    render();
    assert(pixel(80, 60) == 160);
    assert(canvas.redo());
    render();
    assert(image.pixels == crossed);
    assert(canvas.undo());
    Stroke retrace = line;
    retrace.points = {{220, 60}, {10, 60}, {18, 60}, {10, 60}};
    canvas.addStroke(retrace);
    render();
    assert(pixel(100, 60) == 160 && pixel(14, 60) == 160);
    for (Camera view : {Camera{}, Camera{-3, -7, Camera::kMinZoom},
                        Camera{10, 50, Camera::kMaxZoom}}) {
        canvas.camera = view;
        render();
        auto expected = image.pixels;
        image.clear(33);
        RectI clip{-20, 2, 91, 83};
        canvas.render(image, clip);
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x)
                assert(pixel(x, y) == (clip.contains(x, y) ? expected[y*image.width+x] : 33));
        render();
        assert(image.pixels == expected);
    }
    canvas.camera = {};
    render();
    auto expected = image.pixels;
    auto bytes = Storage::serializeSnapshot(Storage::snapshot(canvas));
    Canvas loaded;
    assert(Storage::parseNotebook(bytes, loaded, true));
    loaded.render(image, full);
    assert(image.pixels == expected);
    assert(!Storage::parseNotebook(bytes + "x", loaded, true));
    assert(!Storage::parseNotebook(bytes.substr(0, bytes.size()-1), loaded, true));
    auto bad = bytes;
    bad[4] = Storage::kVersion + 1;
    assert(!Storage::parseNotebook(bad, loaded, true));
    size_t mode = bytes.size() - 4 - retrace.points.size()*sizeof(StrokePoint) - 4 - 5;
    bad = bytes;
    bad[mode] = 2;
    assert(!Storage::parseNotebook(bad, loaded, true));
    bad = bytes;
    std::memset(bad.data()+mode+1, 0, 4);
    assert(!Storage::parseNotebook(bad, loaded, true));

    Canvas single;
    single.addStroke(retrace);
    auto v4 = Storage::serializeSnapshot(Storage::snapshot(single));
    assert(v4[4] == 5);
    v4[4] = 4;
    v4.erase(v4.size() - 12 - retrace.points.size()*sizeof(StrokePoint), 4);
    assert(Storage::parseNotebook(v4, loaded, true));
    assert(loaded.findStroke(1)->polyline && loaded.findStroke(1)->order == 1);
    auto upgraded = Storage::serializeSnapshot(Storage::snapshot(loaded));
    assert(upgraded[4] == 5 && Storage::parseNotebook(upgraded, loaded, true));

    std::string old = "INKC";
    auto put = [&](const auto& value) {
        old.append(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    put(uint32_t{1});
    put(0.0f); put(0.0f); put(1.0f);
    put(uint8_t(TemplateType::Blank));
    put(uint32_t{0}); // Bookmarks.
    put(uint32_t{2}); // Strokes.
    for (uint32_t id : {1u, 2u}) {
        put(id);
        put(uint8_t(line.tool)); put(line.gray); put(line.base_width);
        put(uint32_t(line.points.size()));
        for (const auto& p : line.points) {
            put(p.x); put(p.y); put(p.pressure); put(p.dt_ms);
        }
    }
    assert(Storage::parseNotebook(old, loaded, true));
    loaded.render(image, full);
    assert(pixel(80, 60) == 160);
    loaded.addStroke(cross);
    auto mixed = Storage::serializeSnapshot(Storage::snapshot(loaded));
    assert(Storage::parseNotebook(mixed, loaded, true));
    loaded.render(image, full);
    assert(pixel(80, 60) == 160 && !loaded.findStroke(1)->polyline);

    old[4] = 2;
    put(uint32_t{1}); // Items.
    put(100.0f); put(100.0f); put(1.0f);
    put(uint32_t{7});
    old += "[S]text";
    assert(Storage::parseNotebook(old, loaded, true) && loaded.items.front().text == "text");
    loaded.items.front().text = "[S]text";
    const auto current = Storage::serializeSnapshot(Storage::snapshot(loaded));
    assert(Storage::parseNotebook(current, loaded, true) && loaded.items.front().text == "[S]text");

    Canvas cuts;
    cross.layer_id = cuts.addLayer("Upper");
    auto parent = cuts.addStroke(cross);
    Canvas::Erasure erase;
    cuts.eraseBatch(erase, {{80, 60}}, 5, true);
    cuts.finishErasure(erase);
    assert(cuts.strokeCount() == 2);
    for (auto id : cuts.strokeOrder()) {
        auto piece = cuts.findStroke(id);
        assert(piece->layer_id == cross.layer_id && piece->order == parent && piece->polyline);
    }
    assert(cuts.undo() && cuts.strokeCount() == 1);
    assert(cuts.redo() && cuts.strokeCount() == 2);
    NotebookDocument doc;
    doc.pages.resize(1);
    doc.pages.front().canvas = canvas;
    auto path = std::string(temp.path) + "/overlap";
    assert(Storage::saveFittedThumbnail(path+".thumb", canvas));
    auto thumb = Storage::loadThumbnail(path+".thumb");
    assert(thumb && thumb->pixels[120*thumb->width+90] == 160);
    assert(Storage::saveDocument(path+".indb", doc));
    NotebookDocument reopened;
    assert(Storage::loadDocument(path+".indb", reopened));
    reopened.pages.front().canvas.render(image, full);
    assert(image.pixels == expected);
    assert(Storage::exportSVG(path+".svg", canvas));
    assert(Storage::exportPNG(path+".png", image));
    std::string svg;
    assert(Storage::readFile(path+".svg", svg, 4000000));
    assert(svg.find("data:image/png;base64,") == std::string::npos);
    assert(Storage::exportSVG(path+".svg", canvas));
    std::string repeated;
    assert(Storage::readFile(path+".svg", repeated, 4000000) && repeated == svg);

    Stroke invalid;
    invalid.points = {{std::numeric_limits<float>::infinity(), 2}, {40, 50}};
    assert(rasterizeStrokeBounded(image, invalid, {}).empty());
    RectI empty{INT32_MAX, 0, INT32_MIN, 1};
    assert(rasterizeStrokeBounded(image, cross, {}, &empty).empty());

    Stroke dense;
    dense.gray = 160;
    for (int i = 0; i <= 8000; ++i) {
        dense.points.push_back({10 + i/40.f, 60});
        if (i == 4001) dense.points.push_back({105, 60});
    }
    image.clear();
    RasterizationStats stats;
    rasterizeStrokeBounded(image, dense, {}, nullptr, false, {}, &stats);
    assert(stats.budgetApplied && stats.pointsConsidered <= 4096 && stats.segmentsEmitted <= 4096);
    assert(pixel(108, 60) == 160 && pixel(120, 60) == 160);
    std::puts("[PASS] Ink overlap, retraces, clips, history, layer cuts, storage and exports");
}

static void testLiveInk() {
    for (auto tool : {ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil,
                      ToolType::Marker, ToolType::Highlighter}) {
        TestDirectory temp;
        InkCanvasApp app;
        app.init(1404, 1872, temp.path);
        app.ui.activeBrush = tool;
        app.ui.inkShade = 128;
        app.consumeRefresh();
        int64_t t = 100;
        auto pen = [&](float x, float y, int pressure) {
            t += 20;
            app.onPointerFrame({{0, true, x, y, pressure, 0, 0,
                                 InputDevKind::Digitizer, kToolPen, t}}, t);
            auto update = app.consumeRefresh();
            assert(update.handwrite == HandwriteMode::Ink && update.kind == RefreshKind::Handwrite && update.rect.contains(int(x), int(y)));
            assert(update.rect.width() < 400 && update.rect.height() < 400);
            auto live = app.surface.pixels;
            app.rebuildFull();
            app.consumeRefresh();
            assert(app.surface.pixels == live);
        };
        pen(200, 300, 0);
        pen(420, 300, 4095);
        pen(200, 300, 2000);
        pen(250, 300, 2000);
        pen(249, 300, 2000);
        pen(250, 300, 2000);
        auto live = app.surface.pixels;
        app.onPointerFrame({}, t+5);
        app.rebuildFull();
        app.consumeRefresh();
        assert(app.surface.pixels == live);
        if (tool == ToolType::Pencil) {
            int grain = 0;
            for (int x = 210; x < 410; ++x)
                grain += live[300*1404+x] < 255;
            assert(grain > 0 && grain < 200);
        }
        pen(300, 200, 1200);
        pen(300, 400, 1200);
        app.onPointerCancel();
        assert(app.canvas.strokeCount() == 1);
        for (int y = 190; y < 410; ++y)
            assert(std::equal(live.begin()+1404*y+190, live.begin()+1404*y+430,
                              app.surface.pixels.begin()+1404*y+190));
    }
    std::puts("[PASS] Live gray ink matches redraw and cancellation across all brushes");
}

static void testNotebookWorkspace() {
    TestDirectory temp;
    const std::string dir = temp.path;
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    app.consumeRefresh();
    int64_t now = 100;
    auto tap = [&](int action) {
        now += 100;
        for (int y = 10; y < 1870; y += 10)
            for (int x = 10; x < 1400; x += 10) {
                if (app.ui.hit({float(x), float(y)}) != action) continue;
                app.onPointerFrame({{0, true, float(x), float(y), 1800, 0, 0,
                                     InputDevKind::Digitizer, kToolPen, now}}, now);
                app.onPointerFrame({}, now + 30);
                assert(app.consumeRefresh().kind != RefreshKind::Full);
                return;
            }
        std::fprintf(stderr, "Missing notebook action %d\n", action);
        assert(false);
    };
    Stroke line;
    line.points = {{60, 300}, {200, 300}};
    app.canvas.addStroke(line);
    app.rebuildFull();
    app.consumeRefresh();
    tap(Controls::CornerToggle);
    tap(art::Gear);
    tap(Controls::DocumentOpen);
    assert(app.ui.panel == Controls::Panel::Document);
    tap(Controls::DocumentAddPage);
    assert(app.ui.pageNumber == 2 && app.canvas.strokeCount() == 0);
    tap(Controls::LayersTab);
    tap(Controls::DocumentAddLayer);
    assert(app.ui.layerNumber == 2 && app.ui.layerCount == 2);
    line.layer_id = app.canvas.activeLayerId;
    line.gray = 128;
    app.canvas.addStroke(line);
    assert(!app.canvas.contentBounds().empty());
    tap(Controls::LayerEye+1);
    assert(app.canvas.contentBounds().empty());
    assert(app.surface.pixels[300*1404+120] == 255);
    tap(Controls::LayerEye+1);
    assert(app.surface.pixels[300*1404+120] == 128);
    tap(Controls::LayerLock+1);
    assert(app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::DocumentLayerPrev);
    assert(app.ui.layerNumber == 1 && !app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::DocumentLayerNext);
    assert(app.ui.layerNumber == 2 && app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::LayersTab);
    tap(Controls::DocumentPagePrev);
    assert(app.ui.pageNumber == 1 && app.canvas.strokeCount() == 1);
    tap(Controls::DocumentPageNext);
    assert(app.ui.pageNumber == 2 && app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(art::Menu);
    tap(Controls::New);
    tap(art::Menu);
    auto row = std::find_if(app.ui.notes.begin(), app.ui.notes.end(),
                            [](const auto& note) { return note.id == "notebook_1"; });
    assert(row != app.ui.notes.end());
    tap(Controls::Note + int(row - app.ui.notes.begin()));
    tap(art::Gear);
    tap(Controls::DocumentOpen);
    assert(app.ui.pageCount == 2 && app.ui.pageNumber == 2 && app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::DocumentAddPage);
    app.onTick(now + 3000);
    assert(app.forceSave());
    NotebookDocument persisted;
    assert(Storage::openBoard(dir+"/notebook_1", persisted));
    assert(persisted.pageCount() == 3 && persisted.active == 2);
    assert(persisted.pages[0].canvas.strokeCount() == 1);
    assert(persisted.pages[1].canvas.layerLocked(2));

    // An older active-page copy must not replace a damaged multi-page file.
    assert(Storage::saveNotebook(dir+"/notebook_1.inkc", persisted.pages[0].canvas));
    std::ofstream(dir+"/notebook_1.indb", std::ios::trunc) << "damaged";
    assert(!Storage::openBoard(dir+"/notebook_1", persisted));
    assert(persisted.pageCount() == 3);
    std::puts("[PASS] Notebook panel, layer visibility, board switching and empty-page persistence");
}

static void testStandaloneMigration() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    const std::string base = std::string(temp.path) + "/notebook_1";
    Canvas page;
    Stroke line;
    line.points = {{5, 5}, {20, 20}};
    page.addStroke(line);
    assert(Storage::saveNotebook(base + ".inkc", page));
    std::string original;
    assert(Storage::readFile(base + ".inkc", original, 4096));
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);
    assert(app.canvas.strokeCount() == 1);
    app.canvas.addStroke(line);
    assert(app.forceSave() && loadSavedCanvas(temp.path).strokeCount() == 2);
    std::string remaining;
    assert(Storage::readFile(base + ".inkc", remaining, 4096) && remaining == original);
    assert(Storage::listNotebooks(temp.path) == std::vector<std::string>{"notebook_1"});

    fs::remove(base + ".inkc");
    fs::create_directory(base + ".inkc");
    std::ofstream(base + ".inkc/blocked") << "leave alone";
    assert(!Storage::deleteNotebook(temp.path, "notebook_1") && fs::exists(base + ".indb"));
    fs::remove(base + ".inkc/blocked");
    fs::remove(base + ".inkc");
    assert(Storage::saveNotebook(base + ".inkc", page));
    assert(Storage::deleteNotebook(temp.path, "notebook_1"));
    assert(Storage::listNotebooks(temp.path).empty());
    std::puts("[PASS] Standalone note migration, original bytes and safe deletion");
}

static void testDocumentHistoryAndFailure() {
    NotebookDocument doc;
    assert(doc.addPage() && doc.addPage());
    assert(doc.switchTo(1));
    assert(doc.removeActive());
    assert(doc.pageCount() == 2);
    assert(doc.undo() && doc.pageCount() == 3);
    assert(doc.redo() && doc.pageCount() == 2);
    assert(doc.renameActive("Sheet") && doc.undo() && doc.activePage()->name == "Page 3");
    assert(doc.redo() && doc.activePage()->name == "Sheet");

    TestDirectory temp;
    std::string dir = temp.path;
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    assert(std::filesystem::create_directory(dir+"/notebook_1.indb"));
    Stroke stroke;
    stroke.points = {{1,1}, {100,100}};
    app.canvas.addStroke(stroke);
    app.onTick(3000);
    assert(!app.forceSave() && app.canvas.dirty_flag);
    assert(std::filesystem::remove(dir+"/notebook_1.indb"));
    assert(app.forceSave() && Storage::openBoard(dir+"/notebook_1", doc));
    assert(doc.activePage()->canvas.strokeCount() == 1);
    std::puts("[PASS] Page history and failed document write retry");
}

static void testClippedReplay() {
    constexpr int w = 257, h = 193;
    Surface8 full, patch;
    full.resize(w,h);
    patch.resize(w,h);
    for (auto paper : {TemplateType::Blank, TemplateType::DotGrid, TemplateType::Ruled,
                       TemplateType::SquareGrid, TemplateType::Isometric}) {
        for (float zoom : {Camera::kMinZoom, 0.75f, 1.37f, Camera::kMaxZoom}) {
            Canvas c;
            c.camera = {-73.125f, -39.5f, zoom};
            c.bg_template = paper;
            int n = 0;
            for (auto tool : {ToolType::Pencil, ToolType::Marker, ToolType::Highlighter,
                              ToolType::Fineliner, ToolType::Fountain}) {
                Stroke line;
                line.tool = tool;
                line.base_width = 3 + n++;
                for (int i = 0; i < 13; ++i) {
                    auto p = c.camera.screenToWorld(i * 24 - 12, (i * 73 + n * 59) % 234 - 20);
                    line.points.push_back({p.x,p.y,uint16_t(i * 317)});
                }
                c.addStroke(line);
            }
            c.render(full,{0,0,w,h});
            patch.clear(17);
            const RectI narrow{19, 13, 20, h};
            c.render(patch, narrow);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    assert(patch.pixels[y*w+x] == (narrow.contains(x,y) ? full.pixels[y*w+x] : 17));
            for (int y = -4; y < h; y += 31)
                for (int x = -7; x < w; x += 33)
                    c.render(patch,{x,y,x+33,y+31});
            assert(full.pixels == patch.pixels);
            for (int bytes : {1,3,4}) {
                const int stride = w * bytes + 7;
                std::vector<uint8_t> fb(stride*h,17);
                RectI clip{-2,11,w-1,h+1};
                full.blitToFramebuffer(fb.data(),w,h,w*bytes-1,bytes*8,clip);
                assert(std::all_of(fb.begin(), fb.end(), [](auto v) { return v == 17; }));
                full.blitToFramebuffer(fb.data(),w,h,stride,bytes*8,clip);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < stride; ++x) {
                        int expected = 17;
                        if (clip.contains(x/bytes,y))
                            expected = x%bytes == 3 ? 255 : full.pixels[y*w+x/bytes];
                        assert(fb[y*stride+x] == expected);
                    }
            }
        }
    }
    std::puts("[PASS] Tiled replay and padded framebuffer clipping across templates and zooms");
}

static void testDamageAndInkTail() {
    Surface8 live, fresh;
    live.resize(256, 192);
    fresh.resize(256, 192);
    RectI full{0, 0, 256, 192};
    std::vector<uint8_t> fb(260*192, 255);
    assert(live.changedBounds(fb.data(), 260, full).empty());
    fb[70*260+186] = 0;
    auto changed = live.changedBounds(fb.data(), 260, full);
    assert(changed.contains(186,70) && changed.height() == 1 && changed.width() <= 64);
    for (auto tool : {ToolType::Fountain, ToolType::Fineliner, ToolType::Marker, ToolType::Pencil, ToolType::Highlighter}) {
        Canvas c;
        c.camera = {-3, 5, 1.25f};
        c.bg_template = TemplateType::DotGrid;
        c.render(live, full);
        Stroke s;
        s.gray = 142;
        s.tool = tool;
        s.base_width = 5;
        for (int i = 0; i < 160; ++i) {
            StrokePoint pt{float(90+65*std::sin(i*.28)), float(68+45*std::cos(i*.18)),
                           uint16_t(i*177%4096)};
            c.appendInk(live, s, pt, true);
            c.render(fresh, full, &s);
            assert(live.pixels == fresh.pixels);
        }
    }
    // A second stroke may cross several earlier marks inside its update box.
    // Compare every committed frame with a clean replay at several scales.
    for (float zoom : {Camera::kMinZoom, 1.f, 1.3f, 4.f}) {
        Canvas c;
        c.camera = {-123, 144, zoom};
        c.render(live, full);
        for (int n = 0; n < 30; ++n) {
            Stroke line;
            line.base_width = 1 + n%6;
            for (int i = 0; i < 10; ++i) {
                auto p = c.camera.screenToWorld(30 + i*20, 20 + (i*37 + n*13)%150);
                c.appendInk(live, line, {p.x, p.y}, true);
            }
            c.addStroke(line);
            c.render(fresh, full);
            assert(live.pixels == fresh.pixels);
        }
    }
    std::puts("[PASS] Padded framebuffer damage and incremental ink match full redraw");
}

static void testDrawingDismissesTools() {
    using Panel = Controls::Panel;
    for (bool left : {false, true}) {
        for (auto panel : {Panel::None, Panel::Brushes, Panel::Eraser, Panel::Shapes,
                           Panel::Insert, Panel::Scale, Panel::Settings, Panel::Document}) {
            TestDirectory dir;
            InkCanvasApp app;
            app.init(1404, 1872, dir.path);
            Stroke under;
            under.gray = 128;
            under.base_width = 12;
            under.points = {{0, 936}, {1404, 936}};
            app.canvas.addStroke(under);
            app.ui.hidden = false;
            app.ui.badgeLeft = left;
            app.ui.panel = panel;
            app.rebuildFull();
            app.consumeRefresh();
            auto fb = app.surface;
            const auto dock = app.ui.dockRect();
            const auto popup = app.ui.panelRect(panel);
            const auto oldButton = app.ui.buttons.front().rect;
            PointerSample pen{0, true, 300, 300, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, 100};
            app.onPointerFrame({pen}, 100);
            auto ink = app.consumeRefresh();
            assert(ink.handwrite == HandwriteMode::Ink && ink.rect.width() < 64);
            InkPreview preview;
            preview.paint(app.surface, fb.pixels.data(), fb.width, ink.rect);
            assert(app.ui.hidden && app.ui.buttons.empty() && app.ui.nativeLabels.empty());
            for (auto expected : {dock, popup}) {
                if (expected.empty()) continue;
                auto clear = app.consumeRefresh();
                assert(clear.handwrite == HandwriteMode::Restore);
                assert(clear.rect.x0 == expected.x0 && clear.rect.y0 == expected.y0 &&
                       clear.rect.x1 == expected.x1 && clear.rect.y1 == expected.y1);
                InkPreview::restore(app.surface, fb.pixels.data(), fb.width, clear.rect);
            }
            assert(app.consumeRefresh().rect.empty());
            app.onPointerFrame({}, 110);
            for (auto r = app.consumeRefresh(); !r.rect.empty(); r = app.consumeRefresh()) {
                assert(r.kind == RefreshKind::Partial);
                app.surface.blitToFramebuffer(fb.pixels.data(), fb.width, fb.height, fb.width, 8, r.rect);
            }
            Surface8 clean;
            clean.resize(fb.width, fb.height);
            app.canvas.render(clean, {0, 0, fb.width, fb.height});
            assert(fb.pixels == clean.pixels);
            // The next stroke starts on the former pen button before the badge returns.
            pen.x = (oldButton.x0 + oldButton.x1) / 2;
            pen.y = (oldButton.y0 + oldButton.y1) / 2;
            app.onPointerFrame({pen}, 130);
            app.onPointerFrame({}, 140);
            assert(app.canvas.strokeCount() == 3 && app.ui.hidden);
        }
    }
    std::puts("[PASS] Drawing clears either toolbar and every nonmodal panel, including hit targets");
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
    assert(preview.due(579).empty());
    auto settle = preview.due(580);
    assert(settle.size() == 1);
    assert(settle[0].x0 == 4 && settle[0].x1 == 36 && settle[0].y0 == 8 && settle[0].y1 == 24);
    surface.blitToFramebuffer(fb.data(), 64, 32, stride, 8, settle[0]);
    assert(surface.changedBounds(fb.data(), stride, {0, 0, 64, 32}).empty());
    preview.coveredBy(settle[0]);
    assert(preview.due(1000).empty());
    surface.fillRect(4, 8, 36, 24, 0);
    assert(!preview.paint(surface, fb.data(), stride, clip).empty());
    assert(preview.paint(surface, fb.data(), stride, clip).empty());
    auto black = preview.due(2000);
    assert(black.size() == 1 && black[0].contains(10, 10));
    preview.coveredBy(black[0]);
    assert(preview.due(2001).empty());

    Surface8 distant;
    distant.resize(160, 32);
    std::vector<uint8_t> distantFb(160 * 32, 255);
    InkPreview separated;
    distant.fillRect(4, 8, 12, 20, 0);
    distant.fillRect(140, 8, 148, 20, 0);
    separated.postpone(3000);
    separated.paint(distant, distantFb.data(), 160, {0, 0, 160, 32});
    auto regions = separated.due(3180);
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

static void testPreviewBuffers() {
    Surface8 viewport;
    viewport.resize(93, 127, true);
    for (size_t i = 0; i < viewport.pixels.size(); ++i) viewport.pixels[i] = uint8_t(i * 19);
    for (int delta : {7, -15, 1830, 900, -3100, 350, 3800, -1800}) {
        auto before = viewport;
        viewport.pixels.shift(delta);
        for (int i = 0; i < int(before.pixels.size()); ++i) {
            int target = i + delta;
            if (target >= 0 && target < int(before.pixels.size()))
                assert(viewport.pixels[target] == before.pixels[i]);
        }
        auto snapshot = viewport;
        assert(snapshot.pixels == viewport.pixels);
    }

    RowSampler sampler;
    for (int w : {7, 16, 17, 127, 512}) {
        std::vector<uint8_t> in(w), out(w*2+9);
        for (int i = 0; i < w; ++i) in[i] = uint8_t(i * 41);
        auto column = [w](int x) { return std::min(w-1, x * 2 / 3); };
        sampler.prepare(int(out.size()), w, column);
        sampler.draw(out.data(), in.data());
        for (size_t i = 0; i < out.size(); ++i) assert(out[i] == in[column(int(i))]);
    }

    ShapeUnderlay backup;
    auto clean = viewport;
    for (auto shape : {ShapeKind::Circle, ShapeKind::Triangle, ShapeKind::Line,
                       ShapeKind::Arrow, ShapeKind::Axes, ShapeKind::Rect}) {
        for (float zoom : {.15f, 1.f, 2.7f, 6.f}) {
            Camera camera{-1, 4, zoom};
            Stroke stroke;
            stroke.base_width = 8;
            ShapeBuilder::build(shape, {1, 8}, {88, 125}, camera, true, stroke.points);
            backup.capture(viewport, stroke, camera);
            rasterizeStrokeBounded(viewport, stroke, camera, nullptr);
            backup.restore(viewport);
            assert(viewport.pixels == clean.pixels);
        }
    }
}

static void testPanTiles() {
    Canvas canvas;
    canvas.bg_template = TemplateType::Isometric;
    Surface8 dst, expected;
    dst.resize(480, 640);
    expected.resize(480, 640);
    const RectI full{0, 0, 480, 640};
    PanTiles cache;
    for (int i = 0; i < 400; ++i) {
        Stroke s;
        float x = i * 31 % 600 - 120, y = i * 43 % 800 - 120;
        s.points = {{x,y}, {x + 80,y + 40}};
        s.base_width = 4;
        canvas.addStroke(std::move(s), false);
    }
    cache.reset({-25, -40, 1});
    for (auto [dx, dy] : {std::pair{33, 72}, {-14, -55}, {12, 9}, {-31, -26}}) {
        canvas.camera = cache.shift(dx, dy);
        canvas.render(expected, full);
        cache.draw(canvas, dst, {0, 0, 240, 640});
        cache.draw(canvas, dst, {240, 0, 480, 640});
        assert(dst.pixels == expected.pixels);
    }
}

static void testBrushEdges() {
    Canvas c;
    Stroke wide;
    wide.tool = ToolType::Highlighter;
    wide.base_width = 10;
    wide.points = {{0, 50}, {120, 50}};
    c.addStroke(wide);
    Canvas::Erasure erase;
    c.eraseBatch(erase, {{60, 72}}, 3, true);
    c.finishErasure(erase);
    assert(c.strokeCount() == 2);
    assert(c.undo() && c.strokeCount() == 1);
    Canvas::Erasure miss;
    c.eraseBatch(miss, {{60, 76}}, 3, true);
    c.finishErasure(miss);
    assert(c.strokeCount() == 1);

    Canvas path;
    Stroke line;
    line.base_width = 2;
    for (int x = 0; x <= 100; x += 10) line.points.push_back({float(x), 40});
    path.addStroke(line);
    Canvas::Erasure cuts;
    path.eraseBatch(cuts, {{25,40}, {27,40}, {74,40}}, 5, true);
    path.finishErasure(cuts);
    assert(path.strokeCount() == 3);
    std::vector<std::pair<float, float>> segments;
    for (auto id : path.strokeOrder()) {
        auto& pts = path.findStroke(id)->points;
        segments.emplace_back(pts.front().x, pts.back().x);
        for (size_t i = 1; i < pts.size(); ++i) assert(pts[i-1].x < pts[i].x);
    }
    std::sort(segments.begin(), segments.end());
    assert(segments[0].first == 0 && segments[0].second == 19);
    assert(segments[1].first == 33 && segments[1].second == 68);
    assert(segments[2].first == 80 && segments[2].second == 100);
    assert(path.undo() && path.strokeCount() == 1);
    assert(path.redo() && path.strokeCount() == 3);
}

static void testNavigationPreviewClearsStaleDraft() {
    Canvas first, second;
    for (int i = 0; i < 420; ++i) {
        Stroke s;
        float x = float(i % 21) * 18.0f + 20.0f;
        float y = float(i / 21) * 18.0f + 20.0f;
        s.points = {{x, y}, {x + 12.0f, y + 6.0f}};
        s.base_width = 5.0f;
        first.addStroke(std::move(s), false);
    }
    // Second canvas has >= 400 strokes confined to a small bottom-right box.
    for (int i = 0; i < 420; ++i) {
        Stroke s;
        float x = 350.0f + float(i % 20) * 3.0f;
        float y = 450.0f + float(i / 20) * 3.0f;
        s.points = {{x, y}, {x + 2.0f, y + 2.0f}};
        s.base_width = 3.0f;
        second.addStroke(std::move(s), false);
    }
    Surface8 dst;
    dst.resize(480, 640);
    NavigationPreview preview;
    first.camera = {0, 0, 1.0f};
    preview.draw(first, dst, first.contentBounds(), true);
    // Invalidate and draw second canvas at the SAME viewport dimensions.
    preview.invalidate();
    second.camera = {0, 0, 1.0f};
    preview.draw(second, dst, second.contentBounds(), true);
    // Also force a draft rebuild by zooming out, verifying no stale pixels from first leak in.
    second.camera = {-40, -40, 0.85f};
    preview.draw(second, dst, second.contentBounds(), false);
    for (int y = 0; y < 300; ++y)
        for (int x = 0; x < 300; ++x)
            assert(dst.pixels[size_t(y) * dst.width + x] == 255);
    std::puts("[PASS] NavigationPreview clears stale draft pixels across rebuilds and notes");
}

static void testInkPreviewDistantRectsNotMerged() {
    InkPreview preview;
    // Track 20 small rects spaced vertically far apart on a 1404x1872 screen.
    for (int i = 0; i < 20; ++i) {
        int y = i * 90;
        preview.track({100, y, 120, y + 10}, 100);
    }
    auto due = preview.due(500);
    assert(due.size() == 20);
    for (const auto& r : due)
        assert(r.width() <= 20 && r.height() <= 10);
    // Push past the 48-rect cap with close horizontal neighbors and confirm minimal waste.
    for (int i = 0; i < 35; ++i)
        preview.track({100 + (i % 5) * 40, i * 35, 110 + (i % 5) * 40, i * 35 + 8}, 200);
    for (const auto& r : preview.due(600))
        assert(r.width() * r.height() < 50000);
    std::puts("[PASS] InkPreview keeps distant pending rects isolated");
}

static void testSpatialIndexUpdateFastPath() {
    SpatialIndex idx;
    idx.insert(1, {10, 10, 40, 40});
    idx.insert(2, {0, 0, 10000, 10000}); // large_ entry (> 1024 cells)
    // Same-cell update.
    idx.update(1, {12, 12, 42, 42});
    idx.update(2, {5, 5, 12000, 12000});
    std::vector<uint32_t> out;
    idx.query({0, 0, 50, 50}, out);
    assert(std::find(out.begin(), out.end(), 1u) != out.end());
    assert(std::find(out.begin(), out.end(), 2u) != out.end());
    // Cross-cell update.
    idx.update(1, {900, 900, 940, 940});
    idx.query({0, 0, 50, 50}, out);
    assert(std::find(out.begin(), out.end(), 1u) == out.end());
    idx.query({890, 890, 950, 950}, out);
    assert(std::find(out.begin(), out.end(), 1u) != out.end());
    std::puts("[PASS] SpatialIndex::update fast path matches full reindex");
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

static void testWorkflow() {
    TestDirectory tmp;
    const auto path = std::string(tmp.path) + "/notebook_1.indb";
    NotebookDocument doc;
    assert(Storage::saveDocument(path, doc));
    auto& canvas = doc.activePage()->canvas;
    Stroke s;
    s.points = {{10, 20}, {30, 20}};
    auto id = canvas.addStroke(std::move(s), false);
    assert(canvas.selectByLasso({{0, 0}, {40, 0}, {40, 40}, {0, 40}}) == 1);
    assert(canvas.transformSelection({20, 20}, {}, 1, true));
    assert(canvas.findStroke(id)->points.front().y == 10);
    assert(canvas.undo() && canvas.findStroke(id)->points.front().y == 20);
    assert(canvas.selectByLasso({{0, 0}, {40, 0}, {40, 40}, {0, 40}}) == 1);
    assert(canvas.transformSelection({}, {}, 1, false, 8));
    assert(canvas.findStroke(id)->base_width == 8);
    assert(canvas.undo());
    AsyncSaver saver;
    saver.checkpoint(path, 1, canvas);
    saver.flush();
    NotebookDocument recovered;
    assert(Storage::loadDocument(path, recovered));
    assert(!recovered.activePage()->canvas.strokeCount());
    assert(Storage::recoverCheckpoint(path, recovered));
    assert(recovered.dirty && recovered.activePage()->canvas.strokeCount() == 1);
    assert(Storage::saveDocument(path, recovered));
    assert(!Storage::recoverCheckpoint(path, recovered));
    std::ofstream(path + ".journal", std::ios::trunc) << "damaged";
    assert(!Storage::recoverCheckpoint(path, recovered));

    Surface8 surface;
    surface.resize(48, 32);
    auto fb = surface.pixels;
    auto damage = InkPreview::drawLead(surface, fb.data(), 48, {{43, 16}, {51, 16}, 2});
    assert(!damage.empty() && damage.x1 == 48 && fb != surface.pixels);
    InkPreview::restore(surface, fb.data(), 48, damage);
    assert(fb == surface.pixels);
    std::puts("[PASS] Ink rotation, checkpoint recovery and temporary pen preview");
}

struct DashboardTest {
    using C = Controls;
    using S = C::Screen;
    TestDirectory temp;
    std::string dir = temp.path;
    PlatformHost host;
    int prompt = 0;
    NotesWorkspace app{true};
    Controls& ui = app.ui;
    void start() {
        host.requestTextInput = [&](const TextPromptRequest& request) { prompt = request.prompt_id; };
        app.init(1404, 1872, dir, host);
    }
    int64_t time = 100;
    auto iconBounds(int action) const {
        for (const auto& target : ui.buttons) {
            if (target.action != action) continue;
            const auto& r = target.rect;
            assert(std::abs(r.width() - r.height()) <= 1);
            return std::array{r.x0, r.y0, r.x1, r.y1};
        }
        assert(false);
        return std::array<int,4>{};
    }

    void verifyLayout() {
        for (auto& target : ui.buttons) {
            auto r = target.rect;
            if (r.empty() || r.x0 < 0 || r.y0 < 0 || r.x1 > app.surface.width || r.y1 > app.surface.height) {
                std::fprintf(stderr, "Offscreen %dx%d action %d rect %d,%d-%d,%d\n", app.surface.width,
                             app.surface.height, target.action, r.x0, r.y0, r.x1, r.y1);
                assert(false);
            }
            for (auto& other : ui.buttons) {
                if (&other == &target) continue;
                auto q = other.rect;
                if (!(r.x1 <= q.x0 || r.x0 >= q.x1 || r.y1 <= q.y0 || r.y0 >= q.y1)) {
                    std::fprintf(stderr, "Overlap on %dx%d screen=%d hint='%s': action=%d (%d,%d-%d,%d) vs action=%d (%d,%d-%d,%d)\n",
                                 app.surface.width, app.surface.height, int(ui.screen), ui.hint.c_str(),
                                 target.action, r.x0, r.y0, r.x1, r.y1,
                                 other.action, q.x0, q.y0, q.x1, q.y1);
                    assert(false);
                }
            }
        }
    }

    void tap(int action) {
        if (ui.panel == C::Panel::Menu && ui.hint.empty()) verifyLayout();
        for (auto target : ui.buttons) {
            if (target.action != action) continue;
            auto r = target.rect;
            float x = (r.x0+r.x1)/2.f, y = (r.y0+r.y1)/2.f;
            assert(ui.hit({x,y}) == action);
            time += 500;
            app.onPointerFrame({{0,true,x,y,1800,0,0,InputDevKind::Digitizer,kToolPen,time}},time);
            app.onPointerFrame({}, time+40);
            app.consumeRefresh();
            return;
        }
        std::fprintf(stderr, "Missing action %d on screen %d panel %d\n", action, int(ui.screen), int(ui.panel));
        assert(false);
    }
    void preview(const char* file) {
        if (auto folder = std::getenv("INK_DASHBOARD_PREVIEWS"))
            assert(Storage::exportPNG(std::string(folder)+"/"+file+".png",app.surface));
    }
    void illustratedLibrary();
    static Stroke sampleInk(int index) {
        Stroke sketch;
        sketch.base_width = 8;
        if (index == 0) {
            for (int x = 0; x <= 600; x += 5)
                sketch.points.push_back({float(x), 240.f + 160.f*std::sin(x*.018f)});
        } else if (index == 1) {
            sketch.points = {{60,420}, {60,60}, {60,420}, {560,420}, {60,420},
                             {180,310}, {270,360}, {360,190}, {430,240}, {530,80}};
        } else {
            sketch.points = {{80,440}, {300,60}, {520,440}, {80,440}, {410,250},
                             {190,250}, {520,440}, {300,440}, {300,60}};
        }
        return sketch;
    }
    void workflow();
    void notebookTools();
    void foldersAndSelection();
    void stress();
};

// Use real saves and thumbnail loading for the documentation gallery.
void DashboardTest::illustratedLibrary() {
    start();
    tap(C::WelcomeDone);
    for (const char* folder : {"Coursework", "Sketchbooks", "Field notes"}) {
        tap(C::NewFolder);
        app.onTextInput(prompt, folder, true);
        app.onTick(time + 3000);
    }
    const char* titles[] = {"Oscillations", "Measurements", "Geometry"};
    for (int i = 0; i < 3; ++i) {
        tap(C::New);
        auto sketch = sampleInk(i);
        app.canvas.addStroke(sketch);
        app.setTitle(titles[i]);
        tap(art::Menu);
    }
    tap(C::SortNotes);
    app.onTick(time + 3000);
    assert(ui.notes.size() == 3 && ui.notes.front().title == "Geometry");
    for (const auto& note : ui.notes) assert(note.thumb);
    verifyLayout();
    preview("notes");
    tap(C::New);
    const ToolType brushes[] = {ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil,
                                ToolType::Marker, ToolType::Highlighter};
    for (int row = 0; row < 5; ++row) {
        Stroke stroke;
        stroke.tool = brushes[row];
        stroke.base_width = 5.f + row * 4.f;
        for (int x = 0; x <= 960; x += 3) {
            float t = x / 960.f;
            float y = 260 + 310 * row + 90 * std::sin(15*t) * std::sin(3.14159f*t);
            stroke.points.push_back({160.f+x, y, uint16_t(300+3650*std::sin(3.14159f*t))});
        }
        app.canvas.addStroke(stroke);
    }
    app.setTitle("Brush samples");
    preview("brushes");
    tap(art::Pen);
    tap(C::BrushPencil);
    tap(C::Shade0+2);
    preview("presets");
}

void DashboardTest::notebookTools() {
    start();
    tap(C::WelcomeDone);
    const auto homeSlots = [&] {
        return std::array{iconBounds(C::New), iconBounds(C::NewFolder),
                          iconBounds(C::Preferences), iconBounds(C::ExitHome)};
    };
    auto emptyHome = homeSlots();
    tap(C::New);
    tap(art::Pen);
    tap(C::BrushPencil);
    tap(C::Shade0+2);
    tap(C::StoreA);
    tap(C::PresetB);
    tap(C::PresetA);
    assert(ui.activeBrush == ToolType::Pencil && ui.inkShade == 85);
    tap(C::DocumentOpen);
    Stroke line;
    line.points = {{60,40}, {400,500}};
    app.canvas.addStroke(line);
    verifyLayout();
    preview("single-page");
    for (int i = 0; i < 5; ++i) {
        tap(C::DocumentAddPage);
        if (i == 0) {
            tap(C::RenamePage);
            app.onTextInput(prompt, "A long page name that needs to be shortened", true);
            verifyLayout();
            preview("two-pages");
        }
        if (i < 2) continue;
        if (i < 4) {
            tap(C::RenamePage);
            app.onTextInput(prompt, i == 2 ? "Oscillations" : "Data", true);
        }
        Stroke sketch = sampleInk(i-2);
        app.canvas.addStroke(sketch);
    }
    assert(ui.pageCount == 6 && ui.pageNumber == 6 && ui.gridStart == 3);
    for (int i = 0; i < 4; ++i) tap(C::DocumentPagePrev);
    tap(C::GridPage);
    assert(app.canvas.strokeCount() == 1 && ui.pageNumber == 1);
    tap(C::DocumentOpen);
    tap(C::JumpDocument);
    app.onTextInput(prompt, "6", true);
    assert(ui.pageNumber == 6);
    tap(C::RenamePage);
    app.onTextInput(prompt, "Geometry", true);
    assert(ui.pageTitle == "Geometry");
    tap(C::RemovePage);
    tap(C::ConfirmRemove);
    assert(ui.pageCount == 5 && ui.canRestorePage);
    tap(C::RestorePage);
    assert(ui.pageCount == 6 && ui.pageTitle == "Geometry");
    auto addSlot = iconBounds(C::DocumentAddPage);
    auto renameSlot = iconBounds(C::RenamePage);
    auto jumpSlot = iconBounds(C::JumpDocument);
    preview("pages");
    tap(C::LayersTab);
    for (int i = 0; i < 3; ++i) tap(C::DocumentAddLayer);
    assert(ui.layerStart == 1 && ui.layerCount == 4);
    tap(C::DocumentLayerPrev);
    tap(C::RenameLayer);
    app.onTextInput(prompt, "Guides", true);
    tap(C::DocumentLayerPrev);
    tap(C::LayerRow+1);
    tap(C::RenameLayer);
    app.onTextInput(prompt, "Construction", true);
    assert(ui.layerNumber == 2 && ui.layerRows[1].name == "Construction");
    verifyLayout();
    assert(addSlot == iconBounds(C::DocumentAddLayer));
    assert(renameSlot == iconBounds(C::RenameLayer));
    assert(jumpSlot == iconBounds(C::JumpLayer));
    tap(C::JumpLayer);
    app.onTextInput(prompt, "4", true);
    assert(ui.showLayers && ui.layerNumber == 4 && ui.pageNumber == 6);
    tap(C::JumpLayer);
    app.onTextInput(prompt, "2", true);
    tap(C::LayerLock);
    tap(C::LayerEye+2);
    assert(ui.layerNumber == 2 && ui.layerRows[0].locked && !ui.layerRows[2].visible);
    preview("layers");
    tap(C::LayersTab);
    for (auto [w,h] : {std::pair{1872,1404}, {758,1024}, {1024,758}, {1404,1872}}) {
        app.resize(w,h);
        verifyLayout();
    }
    tap(art::Menu);
    assert(emptyHome == homeSlots());
    tap(C::ContinueNote);
    assert(ui.pageNumber == 6);
    tap(art::Gear);
    tap(C::Export);
    tap(C::AsPDF);
    tap(C::PDFRange);
    app.onTextInput(prompt, "1-2", true);
    assert(ui.pdfFirst == 1 && ui.pdfLast == 2);
    preview("pdf");
    host.periodicTicks = true;
    tap(C::WriteExport);
    assert(ui.screen == S::Working);
    for (int i = 0; i < 2000 && ui.screen == S::Working; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        app.onTick(++time);
    }
    assert(ui.panel == C::Panel::None && ui.hint.starts_with("Saved "));
    std::string pdf;
    assert(Storage::readFile(dir+"/"+ui.exportName, pdf, 4000000));
    assert(pdf.starts_with("%PDF-1.4") && pdf.find("/Count 2 ") != std::string::npos && pdf.ends_with("%%EOF\n"));
    if (auto folder = std::getenv("INK_DASHBOARD_PREVIEWS"))
        assert(Storage::writeTextAtomic(std::string(folder)+"/pages.pdf", pdf));
    host.periodicTicks = false;
    tap(art::Gear);
    tap(C::Export);
    tap(C::AsNotebook);
    tap(C::WriteExport);
    NotebookDocument copy;
    assert(Storage::loadDocument(dir+"/"+ui.exportName, copy));
    assert(copy.pageCount() == 6 && copy.activePage()->name == "Geometry");
    tap(art::Menu);
    tap(C::New);
    tap(art::Menu);
    tap(C::MoreRow);
    tap(C::DeleteRow);
    tap(C::ConfirmDelete);
    tap(C::Preferences);
    tap(C::ShowTrash);
    assert(ui.trashCount == 1 && ui.trashBytes);
    tap(C::PurgeNote);
    tap(C::Back);
    tap(C::RestoreNote);
    assert(ui.librarySize == 2);
    NotesWorkspace restart(true);
    restart.init(1404,1872,dir,host);
    assert(restart.ui.presets[0].brush == ToolType::Pencil && restart.ui.presets[0].shade == 85);
    assert(!restart.ui.resumeId.empty());
    std::puts("[PASS] Page grid, jump, rename, restore, presets, resume, trash, editable copy and PDF");
}

void DashboardTest::workflow() {
    start();
    assert(ui.screen == S::Welcome && app.forceSave());
    preview("welcome");
    tap(C::WelcomeDone);
    assert(ui.notes.empty());
    preview("empty");
    // A drag off the button, a system interruption and rotation must not create notes.
    auto button = std::find_if(ui.buttons.begin(), ui.buttons.end(), [](auto& b) { return b.action == C::New; });
    assert(button != ui.buttons.end());
    auto r = button->rect;
    PointerSample pen{0,true,(r.x0+r.x1)*.5f,(r.y0+r.y1)*.5f,1800,0,0,InputDevKind::Digitizer,kToolPen,time};
    auto off = pen;
    off.x = 0;
    app.onPointerFrame({pen}, ++time);
    app.onPointerFrame({off}, ++time);
    app.onPointerFrame({}, ++time);
    assert(ui.screen == S::Library);
    app.onPointerFrame({pen}, ++time);
    app.onPointerCancel();
    app.onPointerFrame({}, ++time);
    assert(ui.screen == S::Library);
    app.onPointerFrame({pen}, ++time);
    app.resize(1872,1404);
    app.onPointerFrame({}, ++time);
    assert(ui.screen == S::Library && ui.notes.empty());
    app.resize(1404,1872);
    tap(C::Preferences);
    tap(C::ThemeInk);
    tap(C::Back);
    tap(C::New);
    assert(ui.panel == C::Panel::None);
    preview("board");
    tap(art::Menu);
    assert(ui.notes.size() == 1);
    preview("home");
    tap(C::RenameRow);
    app.onTextInput(prompt, "New name", true);
    assert(ui.notes.front().title == "New name");
    std::string base = dir+"/"+ui.notes.front().id;
    tap(C::Note);
    // Test zoom lock toggle, pinch-only-pan behavior, buttons still zooming, and persistence.
    tap(art::Zoom);
    preview("scale");
    assert(!ui.zoomLocked);
    tap(C::ZoomLock);
    assert(ui.zoomLocked && ui.panel == C::Panel::Scale && ui.hint == "Zoom locked");
    preview("scale-locked");
    // Two-finger pan/pinch immediately after tapping ZoomLock (with Panel::Scale still open)
    // must dismiss the panel and pan at the locked zoom.
    time += 300;
    float baseZoom = app.canvas.camera.zoom;
    Vec2 baseOrigin{app.canvas.camera.x, app.canvas.camera.y};
    auto finger = [&](int slot, float x, float y, int64_t ts) {
        return PointerSample{slot, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, ts};
    };
    ++time;
    app.onPointerFrame({finger(0, 500, 900, time), finger(1, 700, 900, time)}, time);
    app.onPointerFrame({finger(0, 350, 1020, time + 40), finger(1, 950, 1020, time + 40)}, time + 40);
    app.onPointerFrame({finger(0, 300, 1080, time + 80), finger(1, 1100, 1080, time + 80)}, time + 80);
    app.onPointerFrame({}, time + 110);
    time += 120;
    assert(ui.panel == C::Panel::None);
    assert(app.canvas.camera.zoom == baseZoom);
    assert(app.canvas.camera.x != baseOrigin.x || app.canvas.camera.y != baseOrigin.y);
    // Wide-spaced (>760 px, pinchOnly) two-finger drag with slight pinch while locked must still pan.
    Vec2 wideOrigin{app.canvas.camera.x, app.canvas.camera.y};
    ++time;
    app.onPointerFrame({finger(0, 200, 700, time), finger(1, 1100, 700, time)}, time);
    app.onPointerFrame({finger(0, 260, 780, time + 80), finger(1, 1210, 780, time + 80)}, time + 80);
    app.onPointerFrame({finger(0, 320, 860, time + 160), finger(1, 1300, 860, time + 160)}, time + 160);
    app.onPointerFrame({}, time + 200);
    time += 220;
    assert(app.canvas.camera.zoom == baseZoom);
    assert(app.canvas.camera.x != wideOrigin.x || app.canvas.camera.y != wideOrigin.y);
    assert(ui.hidden);
    tap(C::CornerToggle);
    tap(art::Zoom);
    tap(C::Larger);
    assert(app.canvas.camera.zoom > baseZoom);
    tap(C::Smaller);
    assert(std::abs(app.canvas.camera.zoom - baseZoom) < 0.01f);
    tap(C::Actual);
    assert(app.canvas.camera.zoom == 1.0f);
    tap(art::Gear);
    tap(C::Export);
    tap(C::AsSVG);
    tap(C::Back);
    tap(C::AsPNG);
    assert(ui.screen == S::Confirm && !std::filesystem::exists(base+".png"));
    tap(C::WriteExport);
    assert(std::filesystem::exists(base+".png") && !std::filesystem::exists(base+".svg"));
    std::string png;
    assert(Storage::readFile(base+".png", png, 4*1024*1024));
    for (auto format : {C::AsPNG, C::AsSVG}) {
        tap(art::Gear);
        tap(C::Export);
        tap(format);
        tap(C::WriteExport);
    }
    assert(std::filesystem::exists(base+"-2.png") && std::filesystem::exists(base+".svg"));
    std::string original;
    assert(Storage::readFile(base+".png", original, 4*1024*1024) && original == png);
    tap(art::Menu);
    app.resize(1872, 1404);
    NotesWorkspace restart(true);
    restart.init(1872,1404,dir,host);
    assert(restart.ui.screen == S::Library && restart.ui.inkTheme && restart.ui.zoomLocked &&
           restart.ui.notes.size() == 1);
    restart.ui.panel = C::Panel::None;
    restart.ui.zoomLocked = false;
    float unlockedZoom = restart.canvas.camera.zoom;
    ++time;
    restart.onPointerFrame({finger(0, 500, 900, time), finger(1, 700, 900, time)}, time);
    restart.onPointerFrame({finger(0, 320, 900, time + 40), finger(1, 880, 900, time + 40)}, time + 40);
    restart.onPointerFrame({finger(0, 220, 900, time + 80), finger(1, 980, 900, time + 80)}, time + 80);
    restart.onPointerFrame({}, time + 110);
    assert(restart.canvas.camera.zoom > unlockedZoom);
    std::puts("[PASS] Home, themes, inline rename, zoom lock and selective export");
}

void DashboardTest::foldersAndSelection() {
    namespace fs = std::filesystem;
    std::ofstream(dir+"/welcomed") << "1";
    start();
    auto hold = [&](int action, int64_t ms) {
        if (ui.panel == C::Panel::Menu && ui.hint.empty()) verifyLayout();
        for (auto target : ui.buttons) {
            if (target.action != action) continue;
            auto r = target.rect;
            float x = (r.x0 + r.x1) / 2.f, y = (r.y0 + r.y1) / 2.f;
            assert(ui.hit({x, y}) == action);
            time += 500;
            app.onPointerFrame({{0, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, time}}, time);
            app.onTick(time + ms);
            app.onPointerFrame({}, time + ms + 30);
            app.consumeRefresh();
            return;
        }
        std::fprintf(stderr, "Missing hold action %d on screen %d\n", action, int(ui.screen));
        assert(false);
    };

    // Settings top-anchored layout preview.
    tap(C::Preferences);
    preview("settings");
    tap(C::Back);

    // Create 2 loose notes + 2 empty course folders.
    tap(C::New); tap(art::Menu);
    tap(C::New); tap(art::Menu);
    tap(C::NewFolder);
    assert(prompt == NotesWorkspace::PromptNewFolder);
    app.onTextInput(prompt, "Linear Algebra", true);
    assert(ui.hint == "Created Linear Algebra");
    app.onTick(time + 3000);
    assert(ui.hint.empty());

    tap(C::NewFolder);
    app.onTextInput(prompt, "Physics", true);
    assert(ui.folderCards.size() == 2 && ui.notes.size() == 2);
    app.onTick(time + 3000);
    assert(ui.hint.empty());
    preview("home-folders");

    // Layout check across all 4 screen sizes with folders + notes visible.
    for (auto [w, h] : {std::pair{1872, 1404}, {758, 1024}, {1024, 758}, {1404, 1872}}) {
        app.resize(w, h);
        verifyLayout();
    }

    // Sort notification + auto-dismiss via onTick at Home.
    tap(C::SortNotes);
    assert(ui.alphabetic && ui.hint == "Sorted A to Z");
    preview("sort-toast");
    app.onTick(time + 2600);
    assert(ui.hint.empty());
    tap(C::SortNotes);
    assert(!ui.alphabetic && ui.hint == "Sorted by recent");
    app.onTick(time + 2600);
    assert(ui.hint.empty());

    // Hold-to-select a note card (400 ms) must NOT open the note on lift.
    hold(C::Note, 450);
    assert(ui.panel == C::Panel::Menu && ui.selecting && !ui.selectingFolders && ui.selectedIds.size() == 1);
    tap(C::Note + 1); // Toggle second note into selection.
    assert(ui.selectedIds.size() == 2);
    preview("selecting");

    // Last-note protection: DeleteSelected should not be offered when all notes are selected.
    assert(std::none_of(ui.buttons.begin(), ui.buttons.end(),
                        [](const auto& b) { return b.action == C::DeleteSelected; }));

    // Batch move both notes into "Linear Algebra".
    tap(C::MoveSelected);
    assert(ui.screen == S::MoveFolder);
    preview("move-folder");
    tap(C::FolderPickRow); // First sorted folder: Linear Algebra.
    assert(!ui.selecting && ui.screen == S::Library && ui.notes.empty());
    assert(ui.folderCards[0].name == "Linear Algebra" && ui.folderCards[0].count == 2);

    // Open folder, create a 3rd note directly inside it, verify folder view & count.
    tap(C::FolderCard);
    assert(ui.currentFolder == "Linear Algebra" && ui.notes.size() == 2);
    tap(C::New);
    tap(art::Menu);
    assert(ui.currentFolder == "Linear Algebra" && ui.notes.size() == 3);
    preview("folder-view");

    // Rename the open folder.
    tap(C::RenameFolder);
    assert(prompt == NotesWorkspace::PromptRenameFolder);
    app.onTextInput(prompt, "Algebra II", true);
    assert(ui.currentFolder == "Algebra II" && ui.notes.size() == 3);
    // Exit back to root Home.
    tap(C::ExitFolder);
    assert(ui.currentFolder.empty() && ui.notes.empty() && ui.folderCards[0].name == "Algebra II");

    // Global search at root must find notes inside folders.
    tap(C::SearchNotes);
    app.onTextInput(prompt, "Note 1", true);
    assert(ui.notes.size() == 1 && ui.notes.front().folder == "Algebra II");
    preview("search-global");
    tap(C::SearchNotes); // Clear search.
    assert(ui.notes.empty());

    // Add a loose note so deleting "Algebra II" WITH notes is allowed (last-note guard).
    tap(C::New);
    tap(art::Menu);
    assert(ui.librarySize == 4 && ui.notes.size() == 1);

    // Hold-to-select empty folder "Physics" -> delete cleanly.
    hold(C::FolderCard + 1, 450);
    assert(ui.selecting && ui.selectingFolders && ui.selectedIds.contains("Physics"));
    tap(C::DeleteSelected);
    assert(ui.screen == S::Delete && ui.deletingFolders && ui.deletingFolderNoteCount == 0);
    tap(C::ConfirmDeleteKeepNotes);
    assert(ui.folderCards.size() == 1 && ui.folderCards[0].name == "Algebra II");

    // Hold-to-select non-empty folder "Algebra II" -> verify 3-way prompt & "Keep notes".
    hold(C::FolderCard, 450);
    tap(C::DeleteSelected);
    assert(ui.screen == S::Delete && ui.deletingFolders && ui.deletingFolderNoteCount == 3 && ui.canDeleteFolderContents);
    preview("delete-folder");
    tap(C::ConfirmDeleteKeepNotes);
    assert(ui.folderCards.empty() && ui.notes.size() == 4 && ui.librarySize == 4);

    // Recreate "Temp", move 2 notes in, then delete folder WITH its contents.
    tap(C::NewFolder);
    app.onTextInput(prompt, "Temp", true);
    hold(C::Note, 450);
    tap(C::Note + 1);
    tap(C::MoveSelected);
    tap(C::FolderPickRow);
    assert(ui.folderCards[0].name == "Temp" && ui.folderCards[0].count == 2 && ui.notes.size() == 2);
    hold(C::FolderCard, 450);
    tap(C::DeleteSelected);
    assert(ui.deletingFolders && ui.deletingFolderNoteCount == 2 && ui.canDeleteFolderContents);
    tap(C::ConfirmDeleteWithNotes);
    assert(ui.folderCards.empty() && ui.librarySize == 2 && ui.notes.size() == 2);

    // Create a note inside a folder and test MoveToRoot.
    tap(C::NewFolder);
    app.onTextInput(prompt, "Chem", true);
    tap(C::FolderCard);
    tap(C::New);
    tap(art::Menu);
    hold(C::Note, 450);
    tap(C::MoveSelected);
    assert(ui.screen == S::MoveFolder);
    tap(C::MoveToRoot);
    assert(ui.currentFolder.empty() && ui.librarySize == 3 && ui.notes.size() == 3);
    assert(ui.folderCards[0].name == "Chem" && ui.folderCards[0].count == 0);

    // Verify 4-size layout after MoveToRoot once toast expires.
    app.onTick(time + 3000);
    assert(ui.hint.empty());
    for (auto [w, h] : {std::pair{1872, 1404}, {758, 1024}, {1024, 758}, {1404, 1872}}) {
        app.resize(w, h);
        verifyLayout();
    }
    std::puts("[PASS] Folders, global search, sort toast, hold-to-select, batch move and 3-way folder delete");
}

void DashboardTest::stress() {
    namespace fs = std::filesystem;
    std::ofstream(dir+"/welcomed") << "1";
    fs::create_directory(dir+"/Images");
    constexpr int total = 12001;
    for (int i = 1; i <= total; ++i) {
        auto base = dir+"/notebook_"+std::to_string(i);
        std::ofstream(base+".indb") << "invalid";
        if (i%10 == 0) std::ofstream(base+".title") << "Course " << i;
        if (i <= 1503) std::ofstream(dir+"/Images/file"+std::to_string(i)+".PDF") << "invalid";
    }
    std::ofstream(dir+"/notebook_1.inkc") << "duplicate";
    std::ofstream(dir+"/notebook_12.title") << std::string(4096, 'z');
    start();
    assert(ui.notes.size() == total && ui.pageCountForScreen() == 2001);
    auto jump = [&](const std::string& value) {
        tap(C::JumpPage);
        assert(prompt == NotesWorkspace::PromptPage);
        app.onTextInput(prompt, value, true);
    };
    tap(C::SortNotes);
    assert(ui.alphabetic && ui.notes.front().title.starts_with("Course"));
    app.onTick(time + 3000);
    assert(ui.hint.empty());
    preview("full");
    for (auto [width,height] : {std::pair{1872,1404}, {758,1024}, {1024,758}, {1404,1872}}) {
        app.resize(width,height);
        verifyLayout();
        app.onKey(25, time++);
        assert(ui.page == 1);
        verifyLayout();
        app.onKey(24, time++);
        assert(ui.page == 0);
    }
    jump("2002");
    assert(ui.page == 0 && !ui.hint.empty());
    jump("2001");
    assert(ui.page == 2000);
    tap(C::SearchNotes);
    app.onTextInput(prompt, "COURSE 11000", true);
    assert(ui.notes.size() == 1 && ui.notes.front().id == "notebook_11000");
    tap(C::SearchNotes);
    tap(C::New);
    assert(app.forceSave() && ui.panel == C::Panel::None);
    assert(fs::exists(dir+"/notebook_12002.indb"));
    tap(art::Plus);
    tap(C::AddImage);
    assert(ui.files.size() == total + 2);
    for (const auto& file : ui.files)
        assert(classifyImport(file.path) != ImportKind::Unknown);
    auto lastPage = ui.pageCountForScreen();
    jump(std::to_string(lastPage));
    assert(ui.page == lastPage-1 && ui.panel == C::Panel::Images);
    assert(fs::file_size(dir+"/notebook_2.indb") == 7);
    std::puts("[PASS] 12,001 notes, unsupported files ignored, page jumps and search");
}

static void testReaderNavigation() {
    using C = Controls;
    DashboardTest home;
    std::vector<std::string> folders;
    for (int i = 0; i < 1400; ++i) folders.push_back(std::string(44, 'a') + std::to_string(1000+i));
    assert(Storage::saveFolders(home.dir, folders));
    assert(Storage::loadFolders(home.dir) == folders);
    assert(Storage::writeTextAtomic(home.dir + "/welcomed", "1"));
    NotebookDocument doc;
    assert(doc.addPage() && doc.addPage() && doc.switchTo(1) && doc.removeActive());
    assert(doc.switchTo(0) && doc.canRestorePage() && doc.undo());
    assert(doc.pageCount() == 3 && doc.active == 1 && doc.removeActive());
    assert(doc.addPage() && doc.pages[1].name != doc.pages[2].name);
    assert(doc.switchTo(0));
    const auto path = home.dir + "/notebook_1.indb";
    assert(Storage::saveDocument(path, doc));
    home.start();
    for (int index : {499, 500, 700}) {
        home.ui.folderPage = index/C::folderPageSize;
        home.app.rebuildFull();
        home.tap(C::FolderCard + index % C::folderPageSize);
        assert(home.ui.currentFolder == folders[index]);
        home.ui.currentFolder.clear();
    }
    DashboardTest session;
    session.dir = home.dir;
    session.start();
    session.tap(C::Note);
    for (auto [width, height] : {std::pair{1404,1872}, {1872,1404}, {758,1024}, {1024,758}}) {
        for (bool left : {false, true}) {
            session.ui.badgeLeft = left;
            session.ui.panel = C::Panel::Shapes;
            session.app.resize(width, height);
            session.verifyLayout();
            const auto card = session.ui.panelRect(C::Panel::Shapes);
            auto first = session.iconBounds(C::ShapeLine);
            auto last = session.iconBounds(C::ShapeAxes);
            assert(std::abs(first[0] + last[2] - card.x0 - card.x1) <= 2);
            for (int action = C::ShapeLine; action <= C::ShapeAxes; ++action) {
                auto bounds = session.iconBounds(action);
                assert(bounds[1] == first[1] && bounds[3] == first[3]);
            }
        }
    }
    session.ui.panel = C::Panel::None;
    session.app.resize(1404, 1872);
    session.tap(C::DocumentOpen);
    const auto* preview = session.ui.tiles[1].image.pixels.data();
    session.tap(C::DocumentPageNext);
    assert(session.ui.tiles[1].image.pixels.data() == preview);
    assert(session.app.forceSave());
    NotebookDocument original;
    assert(Storage::loadDocument(path, original) && original.active == 0);
    NotesWorkspace reopened;
    reopened.init(1404, 1872, home.dir);
    assert(reopened.ui.pageNumber == 2);
    Stroke ink;
    ink.points = {{60, 300}, {200, 300}};
    const auto oldPixels = session.ui.tiles[1].image.pixels;
    session.app.canvas.addStroke(ink);
    session.tap(C::DocumentPageNext);
    assert(session.ui.tiles[1].image.pixels != oldPixels);
    assert(session.app.forceSave() && Storage::loadDocument(path, original));
    assert(original.pages[1].canvas.strokeCount() == 1);
    auto checkpoint = Storage::capturePage(original.pages[1]);
    assert(Storage::writeCheckpoint(path, checkpoint));
    assert(Storage::recoverCheckpoint(path, original) && original.active == 1);
    assert(Storage::writeTextAtomic(home.dir + "/folders",
                                     std::string(Storage::folderRegistryLimit + 1, 'x')));
    bool ok;
    assert(Storage::loadFolders(home.dir, &ok).empty() && !ok);
    assert(!Storage::saveFolders(home.dir, {}));
    std::puts("[PASS] Large folders, page restore, read-only navigation, preview reuse and checkpoint identity");
}

int main() {
    testReaderNavigation();
    DashboardTest{}.illustratedLibrary();
    DashboardTest{}.notebookTools();
    DashboardTest{}.workflow();
    DashboardTest{}.foldersAndSelection();
    DashboardTest{}.stress();
    testPreviewBuffers();
    testNavigationPreviewClearsStaleDraft();
    testInkPreviewDistantRectsNotMerged();
    testSpatialIndexUpdateFastPath();
    testPenProfile();
    testPanTiles();
    testBrushEdges();
    testWorkflow();
    testDensePanShift();
    testSparsePanPreview();
    testDrawingDismissesTools();
    testInkPreview();
    testGrayRefreshPacing();
    testClippedReplay();
    testDamageAndInkTail();
    testNotebookWorkspace();
    testDocumentHistoryAndFailure();
    testStandaloneMigration();
    testStableInkShade();
    testLiveInk();
    testSpatialIndexAndPerf();
    testDenseNavigationAtWorldEdges();
    testNotesPaginationRedraw();
    testLassoToolbar();
    testLassoItemLimits();
    testLayerHistoryAndMetadataRoundTrips();
    testCancellationInvariantAndErasureRollback();
    testPointerCancelDiscardsActiveGesture();
    testPenHandoffPreservesCanvasRefresh();
    testAllFiveBrushesAndSixShapes();
    testUnifiedGesturesAndPalmRejection();
    testRotatedPalmContacts(false);
    testRotatedPalmContacts(true);
    testPhotoCornerResizeStickyAndPersistence();
    testAppShellAndStylusClassifier();
    testMovableBadgeAndToolbarSide();
    testNotesFlowAndCleanList();
    testRobustnessAndStress();
    testNotebookSafety();
    testFailedAsyncSaveRetry();
    testStylusTimestampRasterAndDocument();
    testAuditInvariants();
    std::puts("All InkCanvas tests passed.");
    return 0;
}
