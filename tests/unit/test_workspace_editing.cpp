#include "test_helpers.hpp"

namespace {

using namespace inkcanvas;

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
        app.ui.panel = Controls::Panel::Insert;
        snap("v2-insert");
        app.ui.panel = Controls::Panel::Settings;
        snap("v2-settings");
    }

    std::puts("[PASS] Corner badge, five brushes and six shapes");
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

static void testDrawingDismissesTools() {
    using Panel = Controls::Panel;
    for (bool left : {false, true}) {
        for (auto panel : {Panel::None, Panel::Brushes, Panel::Eraser,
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

} // namespace

void runWorkspaceEditingTests() {
    testDrawingDismissesTools();
    testLassoToolbar();
    testLassoItemLimits();
    testAllFiveBrushesAndSixShapes();
    testPhotoCornerResizeStickyAndPersistence();
    testAppShellAndStylusClassifier();
    testMovableBadgeAndToolbarSide();
}
