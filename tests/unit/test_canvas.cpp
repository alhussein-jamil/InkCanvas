#include "test_helpers.hpp"

namespace {

using namespace inkcanvas;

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

} // namespace

void runCanvasTests() {
    testPreviewBuffers();
    testNavigationPreviewClearsStaleDraft();
    testSpatialIndexUpdateFastPath();
    testPanTiles();
    testBrushEdges();
    testClippedReplay();
    testDamageAndInkTail();
    testStableInkShade();
    testLiveInk();
    testSpatialIndexAndPerf();
    testLayerHistoryAndMetadataRoundTrips();
}
