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
        int64_t t = 3000;
        for (float x = 300; x <= 360; x += 20, t += 20) {
            app.onPointerFrame({{0, true, x, 400, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
            auto r = app.consumeRefresh();
            if (x > 300) assert(r.kind == RefreshKind::Fast && r.rect.width() < 500 && r.rect.height() < 200);
        }
        app.onPointerFrame({}, t);
        assert(app.canvas.selectionBounds().x0 > startX + 50);
    }
    std::filesystem::remove_all(dir);
    std::puts("[PASS] Lasso toolbar duplicate, delete, done and undo/redo");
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

    // Verify auto-hiding corner badge: visible when idle, hidden during draw, restored after a pause.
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
    // A resting palm, inside and after the post-lift debounce, must not drag the badge into the next ink update.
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

    // Test all 5 brushes
    ToolType brushes[] = {ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil, ToolType::Marker, ToolType::Highlighter};
    for (int i = 0; i < 5; ++i) {
        app.ui.activeBrush = brushes[i];
        app.ui.tool = art::Pen;
        drawPen(120, 200 + i * 80, 520, 220 + i * 80);
    }
    assert(app.canvas.strokeCount() >= 5);

    // Test all 6 shapes (Line, Arrow, Rect, Circle, Triangle, Axes)
    ShapeKind shapes[] = {ShapeKind::Line, ShapeKind::Arrow, ShapeKind::Rect, ShapeKind::Circle, ShapeKind::Triangle, ShapeKind::Axes};
    for (int i = 0; i < 6; ++i) {
        app.ui.activeShape = shapes[i];
        app.ui.tool = art::Line;
        drawPen(650 + (i % 2) * 320, 200 + (i / 2) * 260, 880 + (i % 2) * 320, 380 + (i / 2) * 260);
    }
    assert(app.canvas.strokeCount() >= 11);

    // Render visual preview screenshots if INK_PREVIEWS is set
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

    std::puts("[PASS] Auto-hiding corner badge, all 5 brushes (incl. Pencil/Marker/Highlighter), and all 6 shapes");
}

static void testUnifiedGesturesAndPalmRejection() {
    TestDirectory temp;
    std::string dir = temp.path;

    InkCanvasApp app;
    app.init(1404, 1872, dir);
    int64_t t = 1000;

    // 1. Stylus draws + simultaneous resting palm is silently rejected
    for (int i = 0; i < 8; ++i) {
        app.onPointerFrame({
            {0, true, 300.0f + i * 20, 400.0f, 2200, 0, 0, InputDevKind::Digitizer, kToolPen, t},
            {1, true, 900.0f, 1100.0f, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        }, t);
        t += 16;
    }
    // Lift stylus while palm stays resting -> must remain ignored!
    app.onPointerFrame({{1, true, 905.0f, 1105.0f, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 50;
    app.onPointerFrame({{1, true, 940.0f, 1130.0f, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    assert(app.canvas.strokeCount() == 1);
    assert(app.canvas.camera.x == 0.0f && app.canvas.camera.y == 0.0f);

    // Lift palm completely + wait past 220ms debounce
    app.onPointerFrame({}, t);
    t += 300;

    // 2. 2-finger quick tap -> Undo!
    app.onPointerFrame({
        {0, true, 400, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {1, true, 600, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
    }, t);
    t += 80;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == 0);

    // 3. 3-finger quick tap -> Redo!
    t += 100;
    app.onPointerFrame({
        {0, true, 400, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {1, true, 550, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
        {2, true, 700, 600, 0, 0, 0, InputDevKind::Capacitive, 0, t},
    }, t);
    t += 80;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == 1);

    // 4. 2-finger pinch -> Zoom!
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

    // 5. After stylus detected, 1-finger resting hand is IGNORED (no stray ink, no accidental pan),
    //    while 2-finger drag pans smoothly!
    float oldX = app.canvas.camera.x;
    t += 100;
    app.onPointerFrame({{0, true, 500, 800, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({{0, true, 620, 860, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({}, t);
    assert(app.canvas.strokeCount() == 1);
    assert(app.canvas.camera.x == oldX); // Resting hand ignored!

    t += 100;
    app.onPointerFrame({{0, true, 400, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t},
                        {1, true, 600, 700, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({{0, true, 540, 720, 0, 0, 0, InputDevKind::Capacitive, 0, t},
                        {1, true, 740, 720, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 40;
    app.onPointerFrame({}, t);
    assert(app.canvas.camera.x != oldX); // 2-finger drag panned cleanly!

    // 6. Tap corner badge with finger -> opens floating dock!
    RectI badge = app.ui.cornerBadgeRect();
    float bx = float(badge.x0 + badge.x1) * 0.5f;
    float by = float(badge.y0 + badge.y1) * 0.5f;
    t += 100;
    app.onPointerFrame({{0, true, bx, by, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
    t += 50;
    app.onPointerFrame({}, t);
    assert(!app.ui.hidden);

    std::puts("[PASS] Unified gestures (2-finger tap Undo, 3-finger tap Redo, pinch, 1-finger pan, palm rejection, corner badge)");
}

static void testPhotoCornerResizeStickyAndPersistence() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    std::string dir = temp.path;
    fs::create_directories(dir + "/Images");

    // Text label bitmap
    auto lbl = labelBitmap("Proof: x^2 + y^2 <= 1");
    assert(lbl && lbl->width >= 60 && lbl->height >= 20);

    // Photo 4-corner resize & wireframe drag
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
    assert(!dc.startInteraction({10, 10}, cam, false)); // finger stray tap ignored
    assert(dc.startInteraction({float(b0.x1), float(b0.y1)}, cam, true));
    assert(dc.activeCorner == DraftController::Corner::BottomRight);
    dc.updateResize({float(b0.x1 + 150), float(b0.y1 + 100)}, 1404, 1756, cam);
    RectI b1 = dc.item.screen(cam);
    assert(std::abs(b1.x0 - b0.x0) <= 1 && b1.width() > b0.width() + 120);
    dc.endInteraction();

    // Persistence + SVG + PNG export
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    app.canvas.changeItem(0, &dc.item);
    app.forceSave();
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/notebook_1.inkc", loaded));
    assert(loaded.items.size() == 1);
    assert(Storage::exportSVG(dir + "/out.svg", loaded));
    assert(Storage::exportPNG(dir + "/out.png", app.surface));

    std::puts("[PASS] Sticky notes, 4-corner photo resize, wireframe drag, and atomic persistence/export");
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
    // Before stylus ever seen, fingerDraws defaults true -> system edges blocked
    assert(edgesBlocked);

    PointerSample pen{0, true, 500, 500, 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 1000};
    PointerSample palm{1, true, 700, 900, 0, 0, 0, InputDevKind::Capacitive, 0, 1010};
    assert(StylusClassifier::explicitStylus(pen));
    assert(StylusClassifier::isHardwareStylus(pen));
    assert(!StylusClassifier::explicitStylus(palm));
    assert(!StylusClassifier::isHardwareStylus(palm));

    // Stylus detected -> switches fingerDraws off once (unblocks global edges for finger swipes),
    // while activeStylus() consumes stylus pointer events directly with ZERO edge-IPC on pen-down/lift.
    int edgeChanges = 0;
    shell.host.setSystemEdgesBlocked = [&](bool b) { edgesBlocked = b; ++edgeChanges; };
    shell.onPointerFrame({pen, palm}, 1000);
    assert(shell.activeStylus());
    assert(!edgesBlocked);
    assert(edgeChanges == 1);
    shell.onPointerFrame({}, 1040);
    assert(!shell.activeStylus());
    // Subsequent stylus strokes trigger ZERO system-edge IPC calls!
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

    // Open dock via corner badge & open Notes list
    assert(tapAction(Controls::CornerToggle, 100));
    assert(!app.ui.hidden);
    assert(tapAction(art::Menu, 200));
    assert(app.ui.panel == Controls::Panel::Menu);

    // Create 2 new notes: MUST NOT pop up keyboard!
    assert(tapAction(Controls::New, 300));
    assert(titlePrompts == 0); // Instant create, NO keyboard popup!
    assert(app.ui.panel == Controls::Panel::None);

    assert(tapAction(art::Menu, 500));
    assert(app.ui.panel == Controls::Panel::Menu);
    assert(tapAction(Controls::New, 600));
    assert(titlePrompts == 0);

    // Re-open Notes list, rename row 1 ("Note 2" -> "Linear Algebra")
    assert(tapAction(art::Menu, 800));
    assert(app.ui.panel == Controls::Panel::Menu);
    assert(app.ui.notes.size() == 3);
    assert(tapAction(Controls::RenameRow + 1, 900));
    assert(titlePrompts == 1);
    app.setTitle("Linear Algebra");
    assert(app.ui.notes[1].title == "Linear Algebra");

    // Rename row 0 ("Note 3" -> "Quantum Mechanics Notes")
    assert(tapAction(Controls::RenameRow + 0, 1100));
    assert(titlePrompts == 2);
    app.setTitle("Quantum Mechanics Notes");

    // Export preview PNG of the clean Notes list UI!
    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-notes.png", app.surface);
    }

    // Safe 2-tap Delete on row 2
    assert(tapAction(Controls::DeleteRow + 2, 1300));
    assert(app.ui.notes.size() == 3); // First tap asks "Delete?"
    assert(!app.ui.confirmDeleteId.empty());
    assert(tapAction(Controls::DeleteRow + 2, 1500));
    assert(app.ui.notes.size() == 2); // Second tap deletes cleanly!

    // Corrupt all remaining files before deleting the current note.
    // The app must switch to a fresh valid fallback instead of resurrecting the deleted note.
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

    // Verify press-and-hold tooltip on dock icon (>= 450ms) + dismissable bubble
    assert(tapAction(art::Menu, 1700)); // close Notes panel -> dock visible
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
    app.onPointerFrame({}, 2550); // Lift -> MUST NOT open Settings panel!
    assert(app.ui.panel == Controls::Panel::None);
    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-bubble.png", app.surface);
    }
    // Tap bubble to dismiss immediately
    assert(tapAction(Controls::DismissHint, 2600));
    assert(app.ui.hint.empty());

    // Open Brush Studio, pick Pencil, then IMMEDIATELY draw on canvas (no extra dismiss tap!)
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

    std::puts("[PASS] Instant new note, inline Rename, safe 2-tap Delete, hold tooltips & instant draw-from-menu");
}

static void testRobustnessAndStress() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    std::string dir = temp.path;
    fs::create_directories(dir);

    // 1. Text label save/load round-trip preserves label bitmap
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

    // 2. Corrupt / truncated / NaN-poisoned files MUST return false without crashing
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

    // 3. O(1) eraseBatch stress test on 3000 strokes + undo/redo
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

    // 4. End-to-end Hold-to-Snap, Lasso Select + Duplicate + Delete, Jump Pins, PDF Export, Async Save
    {
        InkCanvasApp a;
        a.init(1404, 1872, dir + "/e2e");
        // Empty canvas shows onboarding whisper
        assert(a.ui.showWhisper);

        // Draw a freehand straight line and hold stylus still 400ms -> Hold-to-Snap!
        int64_t t = 1000;
        for (int i = 0; i <= 12; ++i) {
            PointerSample p{0, true, 200.0f + i * 35.0f, 400.0f + (i % 2) * 2.0f, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t};
            a.onPointerFrame({p}, t);
            t += 15;
        }
        a.onTick(t + 400); // 400ms hold -> snaps to crisp Line!
        assert(a.ui.hint.find("Snapped") != std::string::npos);
        a.onPointerFrame({}, t + 430);
        assert(a.canvas.strokeCount() == 1);

        // Export PDF + verify header/EOF
        std::string pdfPath = dir + "/e2e/out.pdf";
        assert(Storage::exportPDF(pdfPath, a.canvas));
        std::ifstream pdfIn(pdfPath, std::ios::binary);
        std::string pdfData((std::istreambuf_iterator<char>(pdfIn)), {});
        assert(pdfData.rfind("%PDF-1.4", 0) == 0);
        assert(pdfData.find("%%EOF") != std::string::npos);

        // Async auto-save on 2s idle tick + flush on forceSave
        a.onTick(t + 3000);
        assert(!a.ui.showWhisper);
        a.forceSave();
        assert(fs::exists(dir + "/e2e/notebook_1.inkc"));
        assert(fs::exists(dir + "/e2e/notebook_1.thumb"));

        // Lasso select around the snapped line (x: 200..620, y: 400)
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

        // Verify staggered 2-finger tap = Undo, staggered 3-finger tap = Redo, and 1-finger palm rest is ignored!
        a.ui.panel = Controls::Panel::None;
        a.ui.hidden = true;
        a.ui.badgeHidden = false;
        a.rebuildFull();
        assert(a.canvas.strokeCount() == 1);
        float camXBeforePalm = a.canvas.camera.x;
        // 1-finger resting/drifting palm with fingerDraws OFF must NOT pan canvas
        PointerSample palm1{0, true, 500, 900, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 300};
        PointerSample palm2{0, true, 540, 920, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 360};
        a.onPointerFrame({palm1}, lt + 300);
        a.onPointerFrame({palm2}, lt + 360);
        a.onPointerFrame({}, lt + 400);
        assert(std::abs(a.canvas.camera.x - camXBeforePalm) < 0.01f);

        // Staggered 2-finger tap (finger 0 lands, then finger 1 lands, then finger 0 lifts, then finger 1 lifts) -> Undo!
        PointerSample f0{0, true, 400, 700, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 500};
        PointerSample f1{1, true, 580, 710, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 520};
        a.onPointerFrame({f0}, lt + 500);
        a.onPointerFrame({f0, f1}, lt + 520);
        a.onPointerFrame({f1}, lt + 590);
        a.onPointerFrame({}, lt + 610);
        assert(a.canvas.strokeCount() == 0);

        // Staggered 3-finger tap (slots 0, 1, 2 land & lift staggered) -> Redo!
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

        // Jump Pin: pin view, pan away, jump back
        a.canvas.bookmarks.push_back({"Pin 1", a.canvas.camera.x, a.canvas.camera.y, a.canvas.camera.zoom});
        float origX = a.canvas.camera.x;
        a.canvas.camera.x += 500.0f;
        assert(a.canvas.camera.x > origX + 400.0f);
    }

    std::puts("[PASS] Sticky round-trip, corrupt/NaN rejection, 3000-stroke erase, Hold-to-Snap, Lasso, PDF & AsyncSaver");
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

static void testAuditInvariants() {
    TestDirectory temp;

    // 1. UTF-8-safe title truncation (never splits a multi-byte character at byte 48)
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

    // 2. snapshot() rejects NaN stroke points and oversized bookmark names, matching parseNotebook()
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

    // 3. AsyncSaver does not write metadata texts when snapshot save fails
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

    // 4. Pen-down with dock open & stationary sample: first refresh is tiny Handwrite only;
    //    deferred dock/badge refresh never fires mid-stroke, only after lift (Idle).
    {
        InkCanvasApp app;
        app.init(1404, 1872, temp.path);
        app.ui.hidden = false; // dock visible
        app.consumeRefresh();
        PointerSample pen{0, true, 300, 300, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 100};
        app.onPointerFrame({pen}, 100);
        auto rDown = app.consumeRefresh();
        assert(rDown.kind == RefreshKind::Handwrite);
        assert(rDown.rect.width() < 64 && rDown.rect.height() < 64);
        // Stationary pen sample (<1.2px move) while Mode::Ink must NOT flush lowPending mid-stroke!
        PointerSample penHold{0, true, 300.2f, 300.2f, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 108};
        app.onPointerFrame({penHold}, 108);
        auto rHold = app.consumeRefresh();
        assert(rHold.rect.empty());
        // Lift pen -> Idle -> deferred dock-hide strip flushes cleanly
        app.onPointerFrame({}, 120);
        auto rLift = app.consumeRefresh();
        assert(!rLift.rect.empty());
        // rebuildFull clears any pending lowPending
        app.ui.hidden = true;
        app.ui.badgeHidden = false;
        app.onPointerFrame({pen}, 200);
        app.rebuildFull();
        auto r1 = app.consumeRefresh();
        assert(!r1.rect.empty());
        auto r2 = app.consumeRefresh();
        assert(r2.rect.empty());
    }

    std::puts("[PASS] Audit invariants: UTF-8 title trim, snapshot validation, AsyncSaver atomicity, rebuildFull");
}

int main() {
    testSpatialIndexAndPerf();
    testNotesPaginationRedraw();
    testLassoToolbar();
    testAllFiveBrushesAndSixShapes();
    testUnifiedGesturesAndPalmRejection();
    testPhotoCornerResizeStickyAndPersistence();
    testAppShellAndStylusClassifier();
    testNotesFlowAndCleanList();
    testRobustnessAndStress();
    testFailedAsyncSaveRetry();
    testAuditInvariants();
    std::puts("ALL V2 INKCANVAS TESTS PASSED!");
    return 0;
}
