#include "../core/app.hpp"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>

using namespace inkcanvas;

static void testSpatialIndexAndPerf() {
    Canvas c;
    auto t0 = std::chrono::steady_clock::now();
    // Insert 5,000 strokes across a huge infinite canvas (-10000..+10000)
    for (int i = 0; i < 5000; ++i) {
        Stroke s;
        s.tool = ToolType::Fineliner;
        s.base_width = 2.5f;
        float bx = static_cast<float>((i % 100) * 200 - 10000);
        float by = static_cast<float>((i / 100) * 200 - 5000);
        for (int k = 0; k < 8; ++k) {
            s.points.push_back({bx + k * 8.0f, by + (k % 2) * 5.0f, 2048, 4});
        }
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
                static_cast<long long>(render_ms), static_cast<long long>(total_ms));
    assert(render_ms < 200);
}

static void testWristGuard() {
    WristGuard wg;
    wg.cfg.policy = WristPolicy::SmartAuto;

    // 1. Stylus down -> accepted
    PointerSample pen{0, true, 500, 500, 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 1000};
    auto d1 = wg.evaluate(pen, 1, 1404, 1872, false);
    assert(d1.accept_draw && d1.is_stylus && !d1.is_rejected_palm);

    // 2. Simultaneous capacitive wrist landing -> REJECTED
    PointerSample wrist{1, true, 700, 900, 0, 0, 0, InputDevKind::Capacitive, 0, 1010};
    auto d2 = wg.evaluate(wrist, 1, 1404, 1872, false);
    assert(!d2.accept_draw && d2.is_rejected_palm);

    // 3. Stylus lifts -> capacitive still rejected inside 500ms debounce
    pen.active = false;
    pen.time_ms = 1200;
    wg.evaluate(pen, 0, 1404, 1872, false);
    wrist.time_ms = 1400; // only 200ms after lift
    auto d3 = wg.evaluate(wrist, 1, 1404, 1872, false);
    assert(!d3.accept_draw && d3.is_rejected_palm);
    assert(!wg.allowTwoFingerNavigation(1400));

    // 4. After 600ms, 2-finger nav is allowed, but single capacitive still blocked in SmartAuto after HW
    // stylus seen
    assert(wg.allowTwoFingerNavigation(1800));
    wrist.time_ms = 1800;
    auto d4 = wg.evaluate(wrist, 1, 1404, 1872, false);
    assert(!d4.accept_draw && d4.is_rejected_palm);

    // 5. Stylus side button / rubber -> eraser override
    PointerSample rubber{0, true, 510, 510, 1500, 0, 0, InputDevKind::Digitizer, kToolRubber, 2000};
    auto d5 = wg.evaluate(rubber, 0, 1404, 1872, false);
    assert(d5.accept_draw && d5.is_eraser_override);

    std::printf("[PASS] WristGuard hardware stylus + palm rejection + debounce + eraser override\n");
}

static void testShapeSnapping() {
    // Straight line test
    std::vector<StrokePoint> line_pts;
    for (int i = 0; i <= 20; ++i) {
        line_pts.push_back({100.0f + i * 15.0f, 200.0f + (i % 3) * 1.2f, 2048, 10});
    }
    std::vector<StrokePoint> snapped;
    assert(ShapeSnapper::trySnap(line_pts, snapped));
    assert(snapped.size() >= 2);
    // Nearly horizontal should snap cleanly to y == 200
    assert(std::abs(snapped.back().y - snapped.front().y) < 1.0f);

    // Circle test
    std::vector<StrokePoint> circ_pts;
    for (int i = 0; i <= 40; ++i) {
        float a = static_cast<float>(i) * (6.2831853f / 40.0f);
        circ_pts.push_back({500.0f + 80.0f * std::cos(a), 500.0f + 82.0f * std::sin(a), 2048, 10});
    }
    assert(ShapeSnapper::trySnap(circ_pts, snapped));
    assert(snapped.size() == 65);
    std::printf("[PASS] ShapeSnapper line + circle recognition\n");
}

static void testPersistenceUndoAndExport() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_unit_test";
    fs::remove_all(dir);

    InkCanvasApp app;
    app.init(1404, 1872, dir);

    // Draw a stroke with stylus
    for (int i = 0; i < 10; ++i) {
        PointerSample ps{0, true, 200.0f + i * 20.0f,      300.0f + i * 5.0f, 2200,
                         0, 0,    InputDevKind::Digitizer, kToolPen,          100 + i * 10};
        app.onPointerFrame({ps}, 100 + i * 10);
    }
    PointerSample up{0, false, 380.0f, 345.0f, 0, 0, 0, InputDevKind::Digitizer, kToolPen, 250};
    app.onPointerFrame({up}, 250);
    assert(app.canvas.strokeCount() == 1);

    // Undo & Redo
    assert(app.canvas.undo());
    assert(app.canvas.strokeCount() == 0);
    assert(app.canvas.redo());
    assert(app.canvas.strokeCount() == 1);

    // Save & reload binary .inkc
    app.forceSave();
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/notebook_1.inkc", loaded));
    assert(loaded.strokeCount() == 1);

    // Export SVG & PNG
    assert(Storage::exportSVG(dir + "/out.svg", loaded));
    assert(Storage::exportPNG(dir + "/out.png", app.surface));
    assert(fs::file_size(dir + "/out.svg") > 100);
    assert(fs::file_size(dir + "/out.png") > 1000);

    // Verify PNG magic header
    std::ifstream png(dir + "/out.png", std::ios::binary);
    unsigned char hdr[8] = {};
    png.read(reinterpret_cast<char *>(hdr), 8);
    assert(hdr[0] == 137 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G');

    fs::remove_all(dir);
    std::printf("[PASS] Persistence (.inkc), Undo/Redo, SVG & PNG export\n");
}

static void testBoardWorkflow() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_board_test";
    fs::remove_all(dir);
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    int64_t t = 10;
    auto pen = [&](float x, float y) {
        app.onPointerFrame({{0, true, x, y, 2200, 0, 0, InputDevKind::Digitizer, kToolPen}}, ++t);
    };
    auto lift = [&] { app.onPointerFrame({}, ++t); };
    auto tap = [&](float x, float y) {
        pen(x, y);
        lift();
    };
    auto finger = [](float x, float y) {
        return PointerSample{0, true, x, y, 0, 0, 0, InputDevKind::Capacitive};
    };

    assert(app.ui.hidden);
    app.onPointerFrame({finger(100, 300), finger(300, 300)}, ++t);
    lift();
    assert(!app.ui.hidden);
    // Holding or sliding on the control strip never leaks ink into the board.
    pen(380, 1810);
    pen(620, 450);
    lift();
    assert(app.ui.tool == art::Pen && !app.canvas.strokeCount());
    tap(380, 1810);
    assert(app.ui.tool == art::Line);
    pen(200, 300);
    pen(800, 800);
    pen(300, 300);
    lift();
    assert(app.ui.tool == art::Pen && app.canvas.strokeCount() == 1);
    auto line = app.canvas.findStroke(1);
    assert(line && line->points.size() == 2 && line->points.back().x == 300);
    assert(app.surface.pixels[800 * 1404 + 800] == 255);

    tap(480, 1810);
    pen(260, 450);
    pen(350, 570);
    lift();
    auto circle = app.canvas.findStroke(2);
    assert(circle && circle->points.size() > 32);
    for (auto p : circle->points)
        assert(std::abs(std::hypot(p.x - 260, p.y - 450) - 150) < .001f);
    assert(circle->points.front().x == circle->points.back().x);
    assert(circle->points.front().y == circle->points.back().y);
    tap(260, 1810);
    pen(120, 300);
    pen(450, 300);
    lift();
    assert(app.canvas.strokeCount() == 0);
    app.onKey(24, ++t);
    assert(app.canvas.strokeCount() == 2);
    tap(60, 1810);
    app.consumeRefresh();
    pen(300, 900);
    pen(304, 901);
    auto req = app.consumeRefresh();
    assert(req.kind == RefreshKind::Handwrite && req.rect.width() < 30);
    lift();
    assert(app.canvas.strokeCount() == 3);
    t += 600;
    app.onPointerFrame({finger(420, 500)}, ++t);
    app.onPointerFrame({finger(400, 500), finger(600, 500)}, ++t);
    app.onPointerFrame({finger(400, 600), finger(800, 600)}, ++t);
    app.onPointerFrame({finger(400, 600)}, ++t);
    lift();
    assert(app.canvas.camera.zoom == 2);
    auto anchor = app.canvas.camera.screenToWorld(600, 600);
    assert(anchor.x == 500 && anchor.y == 500 && app.canvas.strokeCount() == 3);
    app.onPointerFrame({}, t + 2000); // Idle reports must not defer saving.
    app.onTick(t + 2100);
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/notebook_1.inkc", loaded));
    assert(loaded.camera.zoom == 2 && loaded.strokeCount() == 3);
    tap(1340, 1810);
    tap(558, 1064);
    app.setTitle("Integral practice");
    assert(app.canvas.strokeCount() == 0);
    tap(400, 500);
    app.suspend();
    InkCanvasApp resume;
    resume.init(1404, 1872, dir);
    assert(resume.canvas.strokeCount() == 1 && resume.ui.hint.empty());
    tap(1340, 1810);
    assert(app.ui.notes.size() == 2 && app.ui.notes[1].title == "Integral practice");
    tap(702, 1170);
    assert(app.canvas.strokeCount() == 3);
    tap(1340, 1810);
    tap(1141, 1810);
    assert(app.ui.hidden);
    pen(50, 1820);
    t += 750;
    app.onTick(t);
    lift();
    assert(app.canvas.strokeCount() == 3);
    assert(!app.ui.hidden);
    fs::remove_all(dir);

    // Keep an unreadable board intact, even on exit.
    fs::create_directories(dir);
    std::ofstream(dir + "/notebook_1.inkc") << "bad";
    InkCanvasApp recovery;
    recovery.init(1404, 1872, dir);
    recovery.suspend();
    assert(fs::file_size(dir + "/notebook_1.inkc") == 3);
    fs::remove_all(dir);
    std::puts("[PASS] Drawing, shapes, eraser history, navigation, autosave, recovery and board switching");
}

static void testFullscreen() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_fullscreen_test";
    fs::remove_all(dir);
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    auto finger = [](float x, float y) {
        return PointerSample{0, true, x, y, 0, 0, 0, InputDevKind::Capacitive};
    };
    auto pen = finger(1, 1);
    pen.dev = InputDevKind::Digitizer;
    auto palm = finger(950, 1200);
    app.onPointerFrame({palm, pen}, 10);
    app.onPointerFrame({palm}, 20);
    app.onPointerFrame({palm, finger(700, 1100)}, 1000);
    app.onPointerFrame({palm, finger(400, 1100)}, 1100);
    app.onPointerFrame({}, 1120);
    assert(app.ui.hidden && app.canvas.camera.zoom == 1 && app.canvas.strokeCount() == 1);
    assert(app.surface.pixels[1405] == 0);
    app.consumeRefresh();
    pen.x = 1403;
    pen.y = 1871;
    app.onPointerFrame({pen}, 1300);
    app.onPointerFrame({}, 1310);
    auto dirty = app.consumeRefresh();
    assert(dirty.kind == RefreshKind::Handwrite && dirty.rect.width() < 12 && app.surface.pixels.back() == 0);
    app.onPointerFrame({palm}, 1600);
    app.onPointerFrame({palm, finger(750, 1000)}, 2100);
    app.onPointerFrame({}, 2150);
    assert(app.ui.hidden && app.canvas.strokeCount() == 2);
    for (int i = 0; i < 5000; i++) {
        float x = (i % 80) * 20 - 90, y = (i / 80) * 32 - 50;
        Stroke s;
        s.points = {{x, y}, {x + 12, y + 6}, {x + 23, y - 5}};
        app.canvas.addStroke(std::move(s), false);
    }
    app.rebuildFull();
    app.consumeRefresh();
    Surface8 reference;
    reference.resize(1404, 1872);
    int t = 3000;
    auto pan = [&](int x, int y) {
        app.onPointerFrame({finger(400 + x, 500 + y), finger(700 + x, 500 + y)}, t += 40);
        return app.consumeRefresh();
    };
    pan(0, 0);
    assert(pan(1, 1).kind == RefreshKind::None);
    using namespace std::chrono;
    long long fast = 0, full = 0;
    for (auto offset : {Vec2{60, 0}, Vec2{54, 60}, Vec2{-12, 22}, Vec2{24, -32}, Vec2{0, 0}}) {
        auto start = steady_clock::now();
        auto req = pan(offset.x, offset.y);
        assert(req.kind == RefreshKind::Fast);
        auto mid = steady_clock::now();
        app.canvas.render(reference, {0, 0, 1404, 1872});
        auto end = steady_clock::now();
        assert(app.surface.pixels == reference.pixels);
        fast += duration_cast<microseconds>(mid - start).count();
        full += duration_cast<microseconds>(end - mid).count();
    }
    std::printf("[PASS] Fullscreen edges, lingering palms, 5 dense pans %lld us vs %lld us full redraw\n",
                fast, full);
    app.onPointerFrame({}, ++t);
    fs::remove_all(dir);
}

static void testPreciseTools() {
    const std::string dir = "/tmp/inkcanvas_tools_test";
    std::filesystem::remove_all(dir);
    InkCanvasApp a;
    a.init(1404, 1872, dir);
    int t = 100;
    auto pen = [&](float x, float y) {
        a.onPointerFrame({{0, true, x, y, 2200, 0, 0, InputDevKind::Digitizer, kToolPen}}, ++t);
    };
    auto up = [&] { a.onPointerFrame({}, ++t); };
    auto tap = [&](int x, int y) {
        pen(x, y);
        up();
    };
    tap(700, 20);
    assert(a.ui.hidden && a.canvas.strokeCount() == 1);
    a.onKey(24, ++t);
    tap(700, 1852);
    assert(!a.ui.hidden && a.canvas.strokeCount() == 0);
    tap(1242, 1810);
    tap(702, 1454);
    assert(a.canvas.bg_template == TemplateType::SquareGrid);
    tap(1242, 1810);
    pen(702, 1159);
    assert(a.ui.inkWidth() == 6.5f);
    pen(1132, 1159);
    assert(a.ui.inkWidth() == 12.f);
    pen(310, 1159);
    up();
    assert(a.ui.inkWidth() == 1.5f);
    tap(1242, 1810);
    tap(380, 1810);
    a.consumeRefresh();
    pen(420, 420);
    int previews = 0;
    for (int i = 1; i <= 200; ++i) {
        pen(420 + i, 420 + i);
        auto update = a.consumeRefresh();
        if (update.kind != RefreshKind::None) {
            assert(a.surface.pixels[(420 + i / 2) * 1404 + 420 + i / 2] == 0);
            ++previews;
        }
    }
    up();
    auto s = a.canvas.findStroke(a.canvas.strokeOrder().back());
    assert(s && s->base_width < 2 && s->points.back().x == 620 && previews > 0 && previews <= 7);
    tap(260, 1810);
    a.consumeRefresh();
    pen(500, 500);
    auto dirty = a.consumeRefresh();
    assert(dirty.kind == RefreshKind::Fast && dirty.rect.width() < 240 && dirty.rect.height() < 240);
    up();
    assert(a.canvas.strokeCount() == 0 && a.consumeRefresh().kind == RefreshKind::None);
    auto swipe = [&](float delta) {
        t += 500;
        for (float dx : {0.f, delta * .4f, delta}) {
            a.onPointerFrame({{0, true, 500 + dx, 170, 0, 0, 0, InputDevKind::Capacitive},
                              {1, true, 700 + dx, 180, 0, 0, 0, InputDevKind::Capacitive}},
                             ++t);
        }
        up();
    };
    swipe(-150);
    assert(a.canvas.strokeCount() == 1);
    swipe(150);
    assert(a.canvas.strokeCount() == 0);
    assert(a.canvas.camera.x == 0 && a.canvas.camera.zoom == 1);
    tap(380, 1810);
    tap(550, 570);
    assert(a.canvas.strokeCount() == 0);
    tap(615, 610);
    assert(a.canvas.strokeCount() == 1);
    auto segment = a.canvas.findStroke(a.canvas.strokeOrder().back());
    assert(segment->points.front().x == 550 && segment->points.back().y == 610);
    tap(480, 1810);
    auto clean = a.surface.pixels;
    tap(360, 440);
    tap(940, 1810);
    assert(a.surface.pixels == clean && a.canvas.strokeCount() == 1);
    pen(360, 440);
    pen(396, 488);
    a.consumeRefresh();
    assert(a.surface.pixels[440 * 1404 + 420] == 0);
    t += 150;
    a.onTick(t);
    assert(a.surface.pixels[440 * 1404 + 420] == 0);
    pen(460, 440);
    up();
    assert(a.canvas.strokeCount() == 2);
    assert(a.surface.pixels[440 * 1404 + 420] != 0);
    assert(a.surface.pixels[440 * 1404 + 460] == 0);
    a.forceSave();
    InkCanvasApp reload;
    reload.init(1404, 1872, dir);
    assert(reload.canvas.bg_template == TemplateType::SquareGrid && reload.ui.inkWidth() == 1.5f);
    std::filesystem::remove_all(dir);
    std::printf("[PASS] 200 events -> %d previews, exact endpoint, local erasure, swipe history and paper "
                "persistence\n",
                previews);
}

static void testGesturePaths() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_gesture_paths";
    fs::remove_all(dir);
    InkCanvasApp a;
    a.init(1404, 1872, dir);
    int t = 100;
    auto finger = [](float x, float y) {
        return PointerSample{0, true, x, y, 0, 0, 0, InputDevKind::Capacitive};
    };
    auto up = [&] { a.onPointerFrame({}, ++t); };
    auto touch = [&](float x, float y) { a.onPointerFrame({finger(x, y)}, ++t); };
    auto tap = [&](float x, float y) {
        touch(x, y);
        up();
    };
    auto two = [&](float x, float y, float distance = 200) {
        auto p = finger(x + distance, y);
        p.slot = 1;
        a.onPointerFrame({finger(x, y), p}, ++t);
    };
    auto swipe = [&](int direction) {
        touch(400, 200);
        two(400, 200);
        two(400 + direction * 70, 200);
        two(400 + direction * 160, 200);
        two(400 + direction * 260, 200);
        touch(400, 200);
        up();
    };
    tap(500, 500);
    tap(550, 500);
    auto count = [&] { return a.canvas.strokeCount(); };
    swipe(-1);
    assert(count() == 1 && a.ui.hidden);
    swipe(1);
    assert(count() == 2 && a.ui.hidden);
    two(400, 200);
    two(460, 200);
    up();
    assert(count() == 2 && a.ui.hidden);
    two(400, 600);
    up();
    assert(!a.ui.hidden);
    tap(921, 1810);
    assert(count() == 1);
    tap(1022, 1810);
    assert(count() == 2);
    a.onKey(24, ++t);
    assert(count() == 1);
    a.onKey(25, ++t);
    assert(count() == 2);
    touch(921, 1810);
    touch(921, 1300);
    up();
    assert(count() == 2);
    bool closed = false;
    a.on_exit_requested = [&] { closed = true; };
    tap(1242, 1810);
    touch(1050, 1640);
    touch(1050, 1100);
    up();
    assert(!closed && a.ui.panel == Controls::Panel::Settings);
    tap(1050, 1640);
    assert(!closed && a.ui.panel == Controls::Panel::ConfirmExit);
    touch(857, 1668);
    touch(857, 900);
    up();
    assert(!closed);
    tap(547, 1668);
    assert(!closed && a.ui.panel == Controls::Panel::None);
    tap(600, 1810);
    a.consumeRefresh();
    touch(400, 600);
    touch(440, 630);
    auto pan = a.consumeRefresh();
    assert(pan.kind == RefreshKind::Fast && pan.rect.y1 == 1872 - Controls::height);
    touch(458, 630);
    assert(a.consumeRefresh().kind == RefreshKind::None);
    up();
    assert(a.canvas.camera.x == -58 && a.canvas.camera.y == -30);
    auto pixels = a.surface.pixels;
    a.rebuildFull();
    assert(a.surface.pixels == pixels);
    two(400, 600);
    two(420, 610, 300);
    up();
    assert(a.canvas.camera.zoom == 1.5f && count() == 2);
    tap(1242, 1810);
    tap(1050, 1640);
    tap(857, 1668);
    assert(closed);
    fs::remove_all(dir);
    std::puts("[PASS] Swipe, toolbar and key undo/redo, palm slides, exit confirmation, docked pan, pinch");
}

static void testTouchSettingsAndBrush() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_touch_settings";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir + "/digitizer") << '1';
    std::ofstream(dir + "/dock-guide") << '1';
    InkCanvasApp a;
    a.init(1404, 1872, dir);
    int t = 500;
    auto finger = [](float x, float y, int slot = 0) {
        return PointerSample{slot, true, x, y, 0, 0, 0, InputDevKind::Capacitive};
    };
    auto touch = [&](float x, float y) { a.onPointerFrame({finger(x, y)}, t += 10); };
    auto up = [&] { a.onPointerFrame({}, t += 10); };
    auto tap = [&](float x, float y) { touch(x, y); up(); };
    assert(!a.ui.fingers && !a.ui.brushErase);
    touch(200, 600);
    touch(300, 600);
    up();
    assert(a.canvas.strokeCount() == 0);
    a.onKey(23, ++t);
    tap(1242, 1810);
    tap(403, 970);
    tap(1041, 970);
    assert(a.ui.fingers && a.ui.brushErase && a.ui.panel == Controls::Panel::Settings);
    tap(1242, 1810);
    touch(200, 600);
    touch(1200, 600);
    up();
    auto original = a.surface.pixels;
    assert(a.canvas.strokeCount() == 1);
    a.consumeRefresh();
    a.onKey(24, ++t);
    auto request = a.consumeRefresh();
    assert(request.rect.height() < 40 && a.canvas.strokeCount() == 0);
    a.onKey(25, ++t);
    assert(a.surface.pixels == original);
    tap(260, 1810);
    assert(a.ui.tool == art::Erase);
    a.consumeRefresh();
    touch(520, 600);
    touch(640, 600);
    up();
    assert(a.consumeRefresh().rect.width() < 220);
    assert(a.canvas.strokeCount() == 2);
    auto pixel = [&](int x) { return a.surface.pixels[600 * 1404 + x]; };
    assert(pixel(500) == 0 && pixel(520) != 0 && pixel(580) != 0 && pixel(640) != 0 && pixel(670) == 0);
    auto cut = a.surface.pixels;
    a.rebuildFull();
    assert(a.surface.pixels == cut);
    a.onKey(24, ++t);
    assert(a.canvas.strokeCount() == 1 && pixel(580) == 0);
    a.onKey(25, ++t);
    assert(a.surface.pixels == cut);
    // Starting a two-finger gesture must roll back a provisional erasure.
    touch(350, 600);
    a.onPointerFrame({finger(350, 600), finger(600, 600, 1)}, ++t);
    t += 400;
    up();
    assert(a.surface.pixels == cut && a.canvas.strokeCount() == 2);
    assert(a.forceSave());
    InkCanvasApp loaded;
    loaded.init(1404, 1872, dir);
    assert(loaded.ui.fingers && loaded.ui.brushErase && loaded.canvas.strokeCount() == 2);
    assert(loaded.surface.pixels[600 * 1404 + 580] != 0);
    tap(1242, 1810);
    tap(756, 970);
    tap(403, 970);
    tap(1242, 1810);
    assert(!a.ui.fingers && !a.ui.brushErase);
    tap(56, 1810);
    assert(a.ui.tool == art::Pen);
    for (int i = 0; i < 50; ++i) {
        float y = i % 2 ? 10 + i * 6 : 1860 - i * 6;
        for (int sign : {-1, 1}) {
            touch(500, y);
            t += 240;
            a.onPointerFrame({finger(500, y), finger(680, y, 1)}, ++t);
            a.onPointerFrame({finger(500 + 85 * sign, y + 10), finger(680, y, 1)}, ++t);
            a.onPointerFrame({finger(680 + 86 * sign, y + 24, 1), finger(500 + 150 * sign, y + 33)}, ++t);
            touch(500 + 220 * sign, y);
            up();
            assert(a.canvas.strokeCount() == (sign < 0 ? 1 : 2));
            assert(a.canvas.camera.x == 0 && a.canvas.camera.zoom == 1);
        }
    }
    touch(600, 140);
    touch(450, 155);
    up();
    assert(a.canvas.strokeCount() == 1);
    touch(600, 1810);
    touch(640, 1810);
    touch(780, 1810);
    up();
    assert(a.canvas.strokeCount() == 2 && a.ui.tool == art::Pen);
    fs::remove_all(dir);
    std::puts("[PASS] 100 staggered edge swipes, one-finger history, drawing toggle, brush cuts, cancellation and reload");
}

int main() {
    testTouchSettingsAndBrush();
    testGesturePaths();
    testPreciseTools();
    testFullscreen();
    testBoardWorkflow();
    testSpatialIndexAndPerf();
    testWristGuard();
    testShapeSnapping();
    testPersistenceUndoAndExport();
    std::printf("ALL INKCANVAS TESTS PASSED!\n");
    return 0;
}
