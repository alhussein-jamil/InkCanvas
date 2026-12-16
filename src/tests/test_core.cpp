#include "../core/app.hpp"
#include "../core/shape_snap.hpp"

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
    pen(444, 1831);
    pen(620, 450);
    lift();
    assert(app.ui.tool == art::Pen && !app.canvas.strokeCount());
    tap(444, 1831);
    assert(app.ui.tool == art::Line);
    pen(200, 300);
    pen(800, 800);
    pen(300, 300);
    lift();
    assert(app.ui.tool == art::Pen && app.canvas.strokeCount() == 1);
    auto line = app.canvas.findStroke(1);
    assert(line && line->points.size() == 2 && line->points.back().x == 300);
    assert(app.surface.pixels[800 * 1404 + 800] == 255);

    tap(524, 1831);
    pen(260, 450);
    pen(350, 570);
    lift();
    auto circle = app.canvas.findStroke(2);
    assert(circle && circle->points.size() > 32);
    for (auto p : circle->points)
        assert(std::abs(std::hypot(p.x - 260, p.y - 450) - 150) < .001f);
    assert(circle->points.front().x == circle->points.back().x);
    assert(circle->points.front().y == circle->points.back().y);
    tap(348, 1831);
    pen(120, 300);
    pen(450, 300);
    lift();
    assert(app.canvas.strokeCount() == 0);
    app.onKey(24, ++t);
    assert(app.canvas.strokeCount() == 2);
    tap(188, 1831);
    app.consumeRefresh();
    pen(300, 900);
    pen(304, 901);
    auto req = app.consumeRefresh();
    assert(req.kind == RefreshKind::Handwrite && req.rect.width() < 30);
    lift();
    assert(app.canvas.strokeCount() == 3);
    tap(1134, 1831);
    tap(548, 1170);
    tap(1134, 1831);
    assert(app.ui.input == Controls::Input::Gestures);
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
    tap(1212, 1831);
    tap(587, 1647);
    app.setTitle("Integral practice");
    assert(app.canvas.strokeCount() == 0);
    tap(400, 500);
    app.suspend();
    InkCanvasApp resume;
    resume.init(1404, 1872, dir);
    assert(resume.canvas.strokeCount() == 1 && resume.ui.hint.empty());
    tap(1212, 1831);
    assert(app.ui.notes.size() == 2 && app.ui.notes[1].title == "Integral practice");
    tap(702, 1654);
    assert(app.canvas.strokeCount() == 3);
    tap(1212, 1831);
    tap(1053, 1831);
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
    app.ui.input = Controls::Input::Gestures;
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
    tap(1134, 1831);
    tap(702, 1557);
    assert(a.canvas.bg_template == TemplateType::SquareGrid);
    tap(1134, 1831);
    pen(702, 1321);
    assert(a.ui.inkWidth() == 6.5f);
    pen(1046, 1321);
    assert(a.ui.inkWidth() == 12.f);
    pen(388, 1321);
    up();
    assert(a.ui.inkWidth() == 1.5f);
    tap(1134, 1831);
    tap(444, 1831);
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
    tap(348, 1831);
    a.consumeRefresh();
    pen(500, 500);
    auto dirty = a.consumeRefresh();
    assert(dirty.kind == RefreshKind::Handwrite && dirty.rect.width() < 240 && dirty.rect.height() < 240);
    up();
    assert(a.canvas.strokeCount() == 0 && a.consumeRefresh().kind == RefreshKind::None);
    a.ui.input = Controls::Input::Gestures;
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
    tap(444, 1831);
    tap(550, 570);
    assert(a.canvas.strokeCount() == 0);
    tap(615, 610);
    assert(a.canvas.strokeCount() == 1);
    auto segment = a.canvas.findStroke(a.canvas.strokeOrder().back());
    assert(segment->points.front().x == 550 && segment->points.back().y == 610);
    tap(524, 1831);
    auto clean = a.surface.pixels;
    tap(360, 440);
    tap(892, 1831);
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
    tap(877, 1831);
    assert(count() == 1);
    tap(958, 1831);
    assert(count() == 2);
    a.onKey(24, ++t);
    assert(count() == 1);
    a.onKey(25, ++t);
    assert(count() == 2);
    touch(877, 1831);
    touch(921, 1300);
    up();
    assert(count() == 2);
    bool closed = false;
    a.on_exit_requested = [&] { closed = true; };
    tap(1134, 1831);
    touch(980, 1706);
    touch(1050, 1100);
    up();
    assert(!closed && a.ui.panel == Controls::Panel::Settings);
    tap(980, 1706);
    assert(!closed && a.ui.panel == Controls::Panel::ConfirmExit);
    touch(826, 1728);
    touch(857, 900);
    up();
    assert(!closed);
    tap(578, 1728);
    assert(!closed && a.ui.panel == Controls::Panel::None);
    tap(620, 1831);
    a.consumeRefresh();
    touch(400, 600);
    touch(440, 630);
    auto pan = a.consumeRefresh();
    assert(pan.kind == RefreshKind::Fast && pan.rect.y1 == 1872 - a.ui.dockHeight());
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
    tap(1134, 1831);
    tap(980, 1706);
    tap(826, 1728);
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
    assert(a.ui.input == Controls::Input::Gestures && !a.ui.brushErase);
    touch(200, 600);
    touch(300, 600);
    up();
    assert(a.canvas.strokeCount() == 0);
    a.onKey(23, ++t);
    auto penTap = [&](float x,float y) {
        a.onPointerFrame({{2,true,x,y,2048,0,0,InputDevKind::Digitizer}},++t);
        up();
    };
    penTap(1134, 1831);
    penTap(694, 1170);
    penTap(1014, 1170);
    assert(a.ui.input == Controls::Input::Draw && a.ui.brushErase && a.ui.panel == Controls::Panel::Settings);
    penTap(1134, 1831);
    t += 300;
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
    tap(348, 1831);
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
    assert(loaded.ui.input == Controls::Input::Draw && loaded.ui.brushErase && loaded.canvas.strokeCount() == 2);
    assert(loaded.surface.pixels[600 * 1404 + 580] != 0);
    tap(1134, 1831);
    tap(864, 1170);
    tap(548, 1170);
    tap(1134, 1831);
    assert(a.ui.input == Controls::Input::Gestures && !a.ui.brushErase);
    tap(185, 1831);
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

static void testErasureBatch() {
    Canvas c;
    Stroke line;
    line.points = {{0, 100}, {1000, 100}};
    c.addStroke(line);
    Canvas::Erasure drag;
    c.eraseBatch(drag, {{800, 100}, {100, 100}, {110, 100}, {800, 100}}, 16, true);
    assert(c.strokeCount() == 3);
    c.eraseBatch(drag, {{500, 100}}, 16, true);
    assert(c.strokeCount() == 4);
    c.finishErasure(drag);
    assert(c.undo() && c.strokeCount() == 1);
    assert(c.redo() && c.strokeCount() == 4);
    Surface8 board;
    board.resize(1024, 240);
    c.bg_template = TemplateType::Blank;
    c.render(board, {0, 0, 1024, 240});
    auto row = board.pixels.data() + 100 * 1024;
    for (int x : {100, 110, 500, 800}) assert(row[x] == 255);
    for (int x : {50, 400, 700, 900}) assert(row[x] == 0);
    // A clipped redraw must not overwrite nearby toolbar pixels.
    board.fillRect(0, 0, 1024, 240, 77);
    c.render(board, {300, 50, 430, 150});
    assert(row[299] == 77 && row[400] == 0 && row[430] == 77);
    SpatialIndex index;
    index.insert(42, {-200000, -1000, 200000, 1000});
    index.insert(43, {199800, 1, 199810, 10});
    std::vector<uint32_t> ids;
    index.query({199800, 1, 199810, 10}, ids);
    assert(ids.size() == 2);
    index.remove(42);
    index.query({199800, 1, 199810, 10}, ids);
    assert(ids.size() == 1 && ids[0] == 43);

    std::string dir = "/tmp/inkcanvas_erase_timing";
    std::filesystem::remove_all(dir);
    InkCanvasApp a;
    a.init(1404, 1872, dir);
    a.ui.hint.clear();
    a.ui.tool = art::Erase;
    a.ui.brushErase = true;
    a.canvas.addStroke(line);
    a.rebuildFull();
    a.consumeRefresh();
    auto sample = [&](float x, int t) {
        a.onPointerFrame({{0, true, x, 100, 2048, 0, 0, InputDevKind::Digitizer}}, t);
        return a.consumeRefresh().kind;
    };
    assert(sample(80, 10) == RefreshKind::Handwrite);
    assert(sample(150, 12) == RefreshKind::None);
    a.onTick(30);
    assert(a.consumeRefresh().kind == RefreshKind::Handwrite);
    assert(sample(190, 31) == RefreshKind::Handwrite);
    assert(sample(300, 32) == RefreshKind::None);
    a.onPointerFrame({}, 33);
    assert(a.consumeRefresh().kind == RefreshKind::Handwrite);
    auto pixels = a.surface.pixels;
    a.rebuildFull();
    assert(pixels == a.surface.pixels && a.canvas.strokeCount() == 2);
    assert(a.canvas.undo() && a.canvas.strokeCount() == 1);
    std::filesystem::remove_all(dir);
    std::puts("[PASS] Batched brush cuts, clipped redraw, oversized index, timer and lift flush");
}

static void testBoardItems() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_item_tests";
    fs::remove_all(dir);
    fs::create_directories(dir + "/Images");
    std::ofstream(dir + "/dock-guide") << 1;
    InkCanvasApp a;
    a.init(1404,1872,dir);
    int t = 500;
    auto down = [&](float x,float y) {
        a.onPointerFrame({{0,true,x,y,2200,0,0,InputDevKind::Digitizer}}, t+=50);
        a.consumeRefresh();
    };
    auto up = [&] { a.onPointerFrame({},++t); a.consumeRefresh(); };
    auto tap = [&](float x,float y) { down(x,y); up(); };
    auto plus = [&] { tap(704, 1831); assert(a.ui.panel == Controls::Panel::Insert); };
    auto check = [&] {
        auto pixels = a.surface.pixels;
        a.rebuildFull();
        assert(a.surface.pixels == pixels);
    };
    auto snap = [&](const char* name) {
        if (std::getenv("INK_PREVIEWS"))
            assert(Storage::exportPNG(std::string("build/") + name + ".png", a.surface));
    };
    a.onKey(23,++t);
    std::string input;
    a.requestLabel = [&](const std::string& value) { input = value; };
    plus();
    snap("insert");
    tap(523, 1688);
    a.setLabel("y = x^2 + 2x + 1");
    assert(a.ui.panel == Controls::Panel::Place);
    snap("label");
    down(702,872);
    down(465,300);
    up();
    check();
    tap(1176, 1831);
    assert(a.canvas.items.size() == 1 && a.canvas.items[0].text == "y = x² + 2x + 1");
    assert(a.canvas.items[0].screen(a.canvas.camera).contains(465,300));
    plus();
    tap(881, 1688);
    tap(465,300);
    assert(a.ui.existing && a.ui.panel == Controls::Panel::Place);
    tap(515, 1831);
    assert(input == a.canvas.items[0].text);
    a.setLabel("x <= 2 & x > -3");
    tap(1176, 1831);
    assert(a.canvas.items[0].text == "x ≤ 2 & x > -3");
    tap(877, 1831);
    assert(a.canvas.items[0].text == input);
    check();
    tap(958, 1831);
    assert(a.canvas.items[0].text == "x ≤ 2 & x > -3");
    check();
    Surface8 image;
    image.resize(640,420);
    image.fillRect(0,0,640,420,244);
    image.drawCapsule(48,210,1,592,210,1,90);
    image.drawCapsule(320,25,1,320,395,1,90);
    for (int x=-220;x<=220;++x)
        image.fillCircle(320+x,350-x*x*.006f,3,0);
    auto file = dir + "/Images/Graph.PNG";
    assert(Storage::exportPNG(file,image));
    std::ofstream(dir + "/Images/bad.jpg") << "invalid image";
    assert(!importImage(dir + "/Images/bad.jpg"));
    plus();
    tap(702, 1688);
    snap("images");
    assert(a.ui.files.size()==2 && a.ui.panel == Controls::Panel::Images);
    tap(702, 1641);
    assert(a.ui.panel == Controls::Panel::Place);
    snap("place");
    tap(1176, 1831);
    assert(a.canvas.items.size()==2 && a.canvas.items[0].bitmap->pixels==image.pixels);
    fs::remove(file);
    down(500,800);
    down(900,920);
    up();
    assert(a.canvas.strokeCount()==1);
    tap(348, 1831);
    tap(700,860);
    assert(a.canvas.strokeCount()==0 && a.canvas.items.size()==2);
    check();
    snap("annotations");
    assert(a.forceSave());
    InkCanvasApp loaded;
    loaded.init(1404,1872,dir);
    assert(loaded.canvas.items.size()==2 && loaded.canvas.items[0].bitmap->pixels==image.pixels);
    assert(loaded.canvas.items[1].text==a.canvas.items[1].text);
    assert(Storage::exportSVG(dir+"/test.svg",loaded.canvas));
    std::ifstream svg(dir+"/test.svg");
    std::string xml((std::istreambuf_iterator<char>(svg)),{});
    assert(xml.find("x ≤ 2 &amp; x &gt; -3")!=std::string::npos && xml.find("data:image/png;base64,iVBOR")!=std::string::npos);
    plus();
    tap(881, 1688);
    tap(702,872);
    tap(368, 1831);
    assert(a.canvas.items.size()==1);
    tap(877, 1831);
    assert(a.canvas.items.size()==2);
    check();
    plus();
    tap(881, 1688);
    tap(702,872);
    tap(420,420);
    tap(220, 1831);
    assert(a.canvas.items[0].screen(a.canvas.camera).contains(702,872));
    tap(620, 1831);
    down(600,800);
    down(680,870);
    up();
    check();
    tap(785, 1831);
    tap(902, 1724);
    check();
    assert(a.canvas.camera.zoom != 1);
    assert(!labelBitmap(std::string(500,'a')));
    fs::resize_file(dir+"/notebook_1.inkc",100);
    Canvas truncated;
    assert(!Storage::loadNotebook(dir+"/notebook_1.inkc",truncated));
    if (!std::getenv("INK_PREVIEWS")) fs::remove_all(dir);
    std::puts("[PASS] Label edit, math symbols, image decode, placement, erase, pan, fit, undo, reload and SVG");
}

static void testResponsiveControls() {
    Controls ui;
    ui.hidden = false;
    ui.input = Controls::Input::Gestures;
    ui.notes = {{"n1","Geometry"},{"n2","Sketches"}};
    Surface8 s;
    using P = Controls::Panel;
    for (auto [w,h] : {std::pair{1404,1872}, {1872,1404}, {1072,1448}, {758,1024}, {1024,758}, {1404,1872}}) {
        s.resize(w,h);
        auto draw = [&](P panel, const std::string& name) {
            s.drawTemplate(TemplateType::DotGrid, Camera{}, {0,0,w,h});
            ui.panel = panel;
            ui.draw(s, 1, TemplateType::DotGrid, "n1");
            assert(ui.panelTop(panel) >= 0);
            if (std::getenv("INK_PREVIEWS") && std::min(w,h)==1404 && !name.empty())
                assert(Storage::exportPNG("build/" + name + (w>h ? "-landscape" : "") + ".png",s));
        };
        draw(P::None, "tools");
        assert(ui.dockHeight() <= h/12);
        int y = h - ui.dockHeight()/2;
        for (auto action : {int(art::Pen), int(art::Brush), int(art::Erase), int(art::Line),
                            int(art::Circle), int(art::Move), int(art::Plus), int(art::Zoom),
                            int(art::Undo), int(art::Redo), int(Controls::Hide), int(art::Gear), int(art::Menu)}) {
            int taps = 0;
            for (int x=0; x<w; ++x)
                if (ui.hit({float(x),float(y)})==action) ++taps;
            assert(taps >= ui.dockHeight()*9/10);
        }
        draw(P::Settings, "settings");
        auto slider = ui.widthArea();
        int mid = slider.y0 + slider.height()/4;
        assert(ui.hit({float(w/2),float(mid)}) == Controls::Slider);
        assert(ui.widthAt(w/2) == 13 && ui.widthAt(slider.x0) == Controls::minWidth &&
               ui.widthAt(slider.x1) == Controls::maxWidth);
        auto old = s.pixels;
        ui.halfPixels = 22;
        ui.drawWidth(s);
        for (int j=0; j<h; ++j)
            for (int x=0; x<w; ++x)
                if (old[j*w+x] != s.pixels[j*w+x]) assert(slider.contains(x,j));
        auto updated = s.pixels;
        draw(P::Settings, "");
        assert(s.pixels == updated);
        ui.halfPixels = 6;
        draw(P::Menu, "menu");
        int shortTop = ui.panelTop(P::Menu);
        ui.notes.resize(7);
        draw(P::Menu, "");
        assert(ui.panelTop(P::Menu) < shortTop);
        ui.notes.resize(2);
        draw(P::Insert, "");
        draw(P::Scale, "");
        draw(P::ConfirmExit, "");
        draw(P::Place, "");
    }
    std::puts("[PASS] Portrait and landscape dock, tap targets, panels and slider refresh across sizes");
}

static void testWritingWithRestingHand() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_pen_only";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir + "/digitizer") << '1';
    std::ofstream(dir + "/finger-drawing") << '0'; // Existing reader preference.
    std::ofstream(dir + "/dock-guide") << '1';
    InkCanvasApp app;
    app.init(1404,1872,dir);
    using Input = Controls::Input;
    assert(app.ui.input == Input::Pen);
    int t = 500;
    auto palm = [](float x,float y,int slot = 0) {
        return PointerSample{slot,true,x,y,0,0,0,InputDevKind::Capacitive,kBtnTouch};
    };
    auto pen = [](float x,float y) {
        return PointerSample{3,true,x,y,1800,0,0,InputDevKind::Digitizer,kToolPen};
    };
    auto send = [&](std::vector<PointerSample> points,int delay=15) {
        app.onPointerFrame(points,t+=delay);
    };
    auto noise = [&](int n) {
        auto a = palm(200+n%420, n%2 ? 110 : 1340);
        auto b = palm(a.x+72,a.y+37,1);
        send({a});
        send({});
        send({a,b});
        send({});
        send({b,a});
        send({palm(a.x-150,a.y),palm(b.x+350,b.y+80,1)});
        send({b},700);
        send({b,a,palm(400,1300,2)});
        send({});
        send({palm(1134,1831)});
        send({});
        auto stale = palm(1134,1831);
        stale.tools |= kToolPen;
        stale.pressure = 2000;
        send({stale});
        send({});
        auto unknown = palm(100,1850);
        unknown.dev = InputDevKind::Unknown;
        unknown.pressure = 2048;
        send({unknown},700);
        app.onTick(t+=800);
        send({});
    };
    app.consumeRefresh();
    for (int i=0; i<100; ++i) noise(i);
    assert(app.idle() && app.ui.hidden && app.canvas.strokeCount()==0);
    assert(app.consumeRefresh().kind==RefreshKind::None);
    for (int i=0; i<100; ++i) {
        auto a = palm(800,1400), b = palm(1000,1390,1);
        send({a,b});
        send({a,pen(250,300+i*5),b});
        send({pen(450,300+i*5),b,a});
        send({a,b});
        send({b},500);
        send({});
        noise(i);
        assert(app.ui.hidden && app.idle() && app.canvas.strokeCount()==size_t(i+1));
        assert(app.canvas.camera.zoom==1 && app.canvas.camera.x==0 && app.canvas.camera.y==0);
    }
    auto hand = palm(1060,1260);
    auto penTap = [&](float x,float y) {
        send({hand,pen(x,y)});
        send({hand});
    };
    penTap(702,1852);
    assert(!app.ui.hidden);
    noise(0);
    assert(app.ui.panel == Controls::Panel::None);
    penTap(1134,1831);
    assert(app.ui.panel == Controls::Panel::Settings);
    send({palm(694,1170)},900);
    send({});
    assert(app.ui.input == Input::Pen);
    penTap(548,1170);
    assert(app.ui.input == Input::Gestures);
    penTap(1134,1831);
    send({hand,palm(540,1250,1)},1000);
    send({hand,palm(200,1000,1)});
    send({});
    assert(app.canvas.camera.zoom==1 && !app.ui.hidden);
    send({palm(500,500),palm(700,500,1)});
    send({palm(400,500),palm(800,500,1)});
    send({});
    assert(app.canvas.camera.zoom==2);
    penTap(1134,1831);
    penTap(395,1170);
    send({});
    assert(app.ui.input==Input::Pen);
    app.suspend();
    InkCanvasApp reopened;
    reopened.init(1404,1872,dir);
    assert(reopened.ui.input==Input::Pen && reopened.canvas.strokeCount()==100);
    fs::remove_all(dir);
    std::puts("[PASS] 100 pen strokes with split palms, false taps, pinches, toolbar hits and input mode changes");
}

static void testFingerNavigation() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_finger_nav";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir + "/digitizer") << '1';
    std::ofstream(dir + "/dock-guide") << '1';
    InkCanvasApp app;
    app.init(1404,1872,dir);
    using Input = Controls::Input;
    using Panel = Controls::Panel;
    assert(app.ui.input == Input::Gestures);
    int t = 500;
    auto finger = [](float x,float y,int slot=0) {
        return PointerSample{slot,true,x,y,0,0,0,InputDevKind::Capacitive,kBtnTouch};
    };
    auto send = [&](std::vector<PointerSample> points) {
        app.onPointerFrame(points,t+=15);
        app.consumeRefresh();
    };
    auto tap = [&](float x,float y) { send({finger(x,y)}); send({}); };
    for (int i=0; i<100; ++i) {
        tap(330,1240);
        send({finger(400,1100),finger(550,1100,1)});
        send({});
        send({finger(500,1100),finger(550,1100,1)});
        send({finger(400,1100),finger(850,1100,1)});
        send({});
        send({finger(500,1100),finger(650,1100,1)});
        send({finger(500,1100),finger(910,1100,1)});
        send({});
        assert(app.ui.hidden && app.canvas.camera.zoom==1 && app.canvas.camera.x==0);
    }
    send({finger(702,1850)});
    send({finger(702,1850),finger(850,1850,1)});
    send({});
    assert(app.ui.hidden);
    tap(702,1850);
    assert(!app.ui.hidden);
    tap(1134,1831);
    assert(app.ui.panel == Panel::Settings);
    tap(395,1170);
    assert(app.ui.input == Input::Pen);
    tap(1134,1831);
    assert(app.ui.panel == Panel::None);
    app.onKey(23,++t);
    assert(app.ui.hidden);
    tap(702,1850);
    tap(1134,1831);
    assert(app.ui.panel == Panel::Settings);
    tap(548,1170);
    tap(1134,1831);
    assert(app.ui.input == Input::Gestures && app.ui.panel == Panel::None);
    send({finger(300,600),finger(600,600,1)});
    send({finger(370,650),finger(670,650,1)});
    send({});
    assert(app.canvas.camera.x==-70 && app.canvas.camera.y==-50);
    send({finger(300,600),finger(600,600,1)});
    send({finger(150,600),finger(750,600,1)});
    send({});
    assert(app.canvas.camera.zoom==2 && !app.canvas.strokeCount());
    InkCanvasApp reopened;
    reopened.init(1404,1872,dir);
    assert(reopened.ui.input==Input::Gestures);
    fs::remove_all(dir);
    std::puts("[PASS] Finger-only Settings access, Pen only recovery, pan, pinch and split-palm rejection");
}

static void testPhotoCornerResizeAndWireframeDrag() {
    namespace fs = std::filesystem;
    std::string dir = "/tmp/inkcanvas_photo_resize_test";
    fs::remove_all(dir);
    fs::create_directories(dir + "/Images");

    // Create a 600x400 test photo
    Surface8 photo;
    photo.resize(600, 400);
    photo.fillRect(0, 0, 600, 400, 220);
    photo.strokeRect(10, 10, 590, 390, 8, 40);
    std::string imgPath = dir + "/Images/diagram.png";
    assert(Storage::exportPNG(imgPath, photo));

    InkCanvasApp app;
    app.init(1404, 1872, dir);
    app.ui.hint.clear();
    app.ui.hidden = false;
    app.rebuildFull();
    app.consumeRefresh();

    int64_t t = 1000;
    auto penDown = [&](float x, float y) {
        app.onPointerFrame({{0, true, x, y, 2048, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
        t += 20;
    };
    auto penUp = [&]() {
        app.onPointerFrame({}, t);
        t += 40;
    };
    auto fingerDown = [&](float x, float y) {
        app.onPointerFrame({{0, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
        t += 20;
    };

    // Open Insert -> Image -> pick diagram.png
    app.onKey(23, t); // ensure toolbar open or toggle
    if (app.ui.hidden) app.onKey(23, t);
    app.rebuildFull();
    app.consumeRefresh();

    // Directly load via image picker UI flow
    auto img = importImage(imgPath);
    assert(img && img->width == 600 && img->height == 400);
    app.canvas.items.clear();
    // Place via DraftController through app public UI: trigger AddImage
    int plusX = app.surface.width / 2;
    (void)plusX;
    // Open via public Controls::AddImage path by hitting Plus then Image
    // Simpler: test DraftController directly + end-to-end via InkCanvasApp
    DraftController dc;
    dc.begin({{}, 1.0f, {}, img}, 0, 0, 1404, 1768, app.canvas.camera);
    RectI initialBox = dc.item.screen(app.canvas.camera);
    assert(initialBox.width() == 600 && initialBox.height() == 400);

    // 1. Stray outside tap must NOT start drag or teleport
    assert(!dc.startInteraction({10.0f, 10.0f}, app.canvas.camera));
    assert(dc.item.screen(app.canvas.camera).x0 == initialBox.x0);

    // 2. Grab bottom-right corner and drag outward -> proportional grow, top-left stays pinned!
    assert(dc.startInteraction({float(initialBox.x1), float(initialBox.y1)}, app.canvas.camera));
    assert(dc.activeCorner == DraftController::Corner::BottomRight);
    dc.updateResize({float(initialBox.x1 + 150), float(initialBox.y1 + 100)}, 1404, 1768, app.canvas.camera);
    RectI grownBox = dc.item.screen(app.canvas.camera);
    assert(std::abs(grownBox.x0 - initialBox.x0) <= 1);
    assert(std::abs(grownBox.y0 - initialBox.y0) <= 1);
    assert(grownBox.width() > initialBox.width() + 120);
    assert(grownBox.height() > initialBox.height() + 80);
    // Aspect ratio preserved (600/400 = 1.5)
    float ratio = float(grownBox.width()) / float(grownBox.height());
    assert(std::abs(ratio - 1.5f) < 0.03f);
    dc.endInteraction();

    // 3. Grab top-left corner and drag inward -> proportional shrink, bottom-right stays pinned!
    assert(dc.startInteraction({float(grownBox.x0), float(grownBox.y0)}, app.canvas.camera));
    assert(dc.activeCorner == DraftController::Corner::TopLeft);
    dc.updateResize({float(grownBox.x0 + 120), float(grownBox.y0 + 80)}, 1404, 1768, app.canvas.camera);
    RectI shrunkBox = dc.item.screen(app.canvas.camera);
    assert(std::abs(shrunkBox.x1 - grownBox.x1) <= 1);
    assert(std::abs(shrunkBox.y1 - grownBox.y1) <= 1);
    assert(shrunkBox.width() < grownBox.width() - 90);
    dc.endInteraction();

    // 4. Wireframe paint uses lightweight preview and cleanly restores background
    Surface8 bg = app.surface;
    RectI wireDirty = dc.paint(app.surface, bg, app.canvas.camera, 1768, true, t);
    assert(!wireDirty.empty());
    // Center of wireframe should still be background white (255), not gray 220 photo pixels!
    int cx = (shrunkBox.x0 + shrunkBox.x1) / 2;
    int cy = (shrunkBox.y0 + shrunkBox.y1) / 2;
    assert(app.surface.pixels[size_t(cy - 30) * app.surface.width + size_t(cx - 30)] == 255);
    // Final settle paint renders full photo pixels (220)
    RectI fullDirty = dc.paint(app.surface, bg, app.canvas.camera, 1768, false, t + 50);
    assert(!fullDirty.empty());
    assert(app.surface.pixels[size_t(cy - 30) * app.surface.width + size_t(cx - 30)] == 220);

    // 5. Verify pen & finger gesture plumbing doesn't crash on idle canvas
    penDown(200, 200);
    penUp();
    fingerDown(300, 300);
    penUp();

    fs::remove_all(dir);
    std::puts("[PASS] Photo corner-drag proportional resize, pinned opposite corner, and 1-bit wireframe drag");
}

int main() {
    testPhotoCornerResizeAndWireframeDrag();
    testFingerNavigation();
    testWritingWithRestingHand();
    testResponsiveControls();
    testBoardItems();
    testErasureBatch();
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
