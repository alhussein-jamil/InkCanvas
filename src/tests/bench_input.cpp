// Replay fixed input through pen lift. These timings don't include the display.
#include "notes/notes_workspace.hpp"
#include <chrono>
#include <cstdio>
#include <unistd.h>
using namespace inkcanvas;
using Clock = std::chrono::steady_clock;

static uint64_t surfaceHash(const Surface8& surface) {
    uint64_t hash = 1469598103934665603ULL;
    for (uint8_t pixel : surface.pixels) {
        hash ^= pixel;
        hash *= 1099511628211ULL;
    }
    return hash;
}

int main() {
    char dir[] = "/tmp/ink-bench-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    // Repeated cells must not duplicate stroke IDs. Keep this separate from painting.
    {
        SpatialIndex index;
        for (unsigned i = 1; i <= 1800; ++i) {
            float x = i * 37 % 1300, y = i * 43 % 1750;
            index.insert(i, {x,y,x+63,y+23});
        }
        std::vector<uint32_t> ids;
        auto start = Clock::now();
        size_t hits = 0;
        for (int i = 0; i < 10000; ++i) {
            float x = i % 40;
            index.query({x,x,x+1404,x+1404*1.33f}, ids);
            hits += ids.size();
        }
        if (hits != 18000000) return 1;
        std::printf("index 10000 queries %.0f us\n",
                    std::chrono::duration<double, std::micro>(Clock::now()-start).count());
    }
    // Identical 40 ms input steps allow per-preview comparisons across builds.
    for (bool pinch : {false, true}) {
        InkCanvasApp app;
        app.init(1404, 1872, dir);
        app.ui.hint.clear();
        for (int i = 0; i < 1200; ++i) {
            Stroke line;
            float x = i * 31 % 1320, y = i * 53 % 1820;
            for (int j = 0; j < 42; ++j)
                line.points.push_back({x + j*1.6f, y + 8*std::sin(j*0.25f)});
            app.canvas.addStroke(std::move(line), false);
        }
        app.rebuildFull();
        app.consumeRefresh();
        int frames = 0;
        auto start = Clock::now();
        for (int i = 0; i <= 30; ++i) {
            int64_t t = 500 + i*40;
            float shift = i ? 30 + 6*i : 0;
            app.onPointerFrame({{0, true, 420+shift, 800, 0, 0, 0, InputDevKind::Capacitive, 0, t},
                                {1, true, 980+(pinch ? -shift : shift), 800, 0, 0, 0, InputDevKind::Capacitive, 0, t}}, t);
            frames += app.consumeRefresh().kind == RefreshKind::Fast;
        }
        auto elapsed = std::chrono::duration<double, std::micro>(Clock::now()-start).count();
        app.onPointerFrame({}, 1800);
        const auto expected = pinch ? 0xbfef7daf73b75246ULL : 0x2bc7bee976c584e3ULL;
        if (frames != 30 || surfaceHash(app.surface) != expected) {
            std::fprintf(stderr, "Navigation replay changed for %s\n", pinch ? "pinch" : "pan");
            return 1;
        }
        std::printf("dense-%s %d previews %.0f us/frame settled %llx\n", pinch ? "pinch" : "pan",
                    frames, elapsed/std::max(1,frames), (unsigned long long)surfaceHash(app.surface));
    }
    for (auto tool : {art::Pen, art::Line, art::Circle, art::Move, art::Erase, art::Brush}) {
        InkCanvasApp a;
        a.init(1404, 1872, dir);
        a.ui.hint.clear();
        bool brush = tool == art::Brush;
        a.ui.brushErase = brush;
        a.ui.tool = brush ? art::Erase : tool;
        if (tool == art::Line || tool == art::Circle) {
            a.ui.tool = art::Line;
            a.ui.activeShape = tool == art::Circle ? ShapeKind::Circle : ShapeKind::Line;
        }
        for (int i = 0; i < 1800; ++i) {
            Stroke s;
            float x = i * 37 % 1300, y = i * 43 % 1750;
            s.points = {{x,y}, {x+35,y+18}, {x+63,y-5}};
            a.canvas.addStroke(std::move(s), false);
        }
        for (int row = 0; row < 8; ++row) {
            Stroke s;
            for (int x = 20; x < 1380; x += 2)
                s.points.push_back({float(x), float(790 + row * 3)});
            a.canvas.addStroke(std::move(s), false);
        }
        auto start = Clock::now();
        a.rebuildFull();
        a.consumeRefresh();
        auto rendered = Clock::now();
        PointerSample p{0,true,0,800,2048,0,0,InputDevKind::Digitizer};
        long long area = 0;
        int updates = 0;
        auto flush = [&] {
            auto r = a.consumeRefresh().rect;
            area += r.width() * r.height();
            updates += !r.empty();
        };
        for (int i = 0; i < 300; ++i) {
            p.x = 100 + 4*i;
            p.y = tool == art::Erase || brush ? 800 : 400 + i;
            a.onPointerFrame({p}, 500+i*5);
            if (i%5 == 4) flush();
        }
        auto lift = Clock::now();
        a.onPointerFrame({}, 2000);
        flush();
        auto done = Clock::now();
        if (!Storage::saveNotebook(std::string(dir) + "/bench.tmp", a.canvas)) return 1;
        auto saved = Clock::now();
        auto us = [](auto a, auto b) { return std::chrono::duration<double, std::micro>(b-a).count(); };
        printf("%-7s render %.0f drag %.0f lift %.0f save %.0f us   %d updates %lld pixels\n",
               brush ? "brush" : tool == art::Erase ? "stroke" : tool == art::Pen ? "pen" :
               tool == art::Move ? "pan" : tool == art::Line ? "line" : "circle",
               us(start,rendered),us(rendered,lift),us(lift,done),us(done,saved),updates,area);
    }
    {
        InkCanvasApp a;
        a.init(1404, 1872, dir);
        for (int i = 0; i < 1000; ++i) {
            Stroke s;
            float x = 200 + i * 37 % 500, y = 400 + i * 43 % 450;
            for (int j = 0; j < 80; ++j) s.points.push_back({x + j, y + j % 3});
            a.canvas.addStroke(std::move(s), false);
        }
        a.ui.panel = Controls::Panel::Pick;
        a.rebuildFull();
        PointerSample p{0,true,0,0,2048,0,0,InputDevKind::Digitizer};
        auto send = [&](float x, float y, int64_t t) {
            p.x = x;
            p.y = y;
            a.onPointerFrame({p}, t);
            a.consumeRefresh();
        };
        send(100, 300, 100);
        send(900, 300, 125);
        send(900, 950, 150);
        send(100, 950, 175);
        a.onPointerFrame({}, 200);
        a.consumeRefresh();
        if (!a.canvas.hasSelection()) return 1;
        auto us = [](auto a, auto b) { return std::chrono::duration<double, std::micro>(b-a).count(); };
        for (bool resize : {false, true}) {
            RectF box = a.canvas.selectionBounds();
            float x = resize ? box.x1 : (box.x0 + box.x1) / 2;
            float y = resize ? box.y1 : (box.y0 + box.y1) / 2;
            int64_t time = resize ? 3000 : 1000;
            auto t0 = Clock::now();
            send(x, y, time);
            send(x + 5, y + 5, time + 25);
            auto t1 = Clock::now();
            for (int i = 2; i < 62; ++i)
                send(x + i * 2 + 5, y + i * 2 + 5, time + i * 25);
            auto t2 = Clock::now();
            a.onPointerFrame({}, time + 1550);
            a.consumeRefresh();
            auto t3 = Clock::now();
            printf("lasso-%s start %.0f drag60 %.0f settle %.0f us\n",
                   resize ? "scale" : "move", us(t0,t1), us(t1,t2), us(t2,t3));
        }
    }
    // Variable-width pencil and dense highlighter budgets. These timings catch
    // accidental unbounded rescans and allocate no more than the rasterizer budget.
    {
        Surface8 surf;
        surf.resize(1404, 1872);
        Camera cam;
        for (ToolType tool : {ToolType::Pencil, ToolType::Highlighter}) {
            Stroke stroke;
            stroke.tool = tool;
            stroke.base_width = tool == ToolType::Highlighter ? 12.0f : 3.0f;
            stroke.points.reserve(12000);
            for (int i = 0; i < 12000; ++i) {
                float x = float(i % 1400);
                float y = 100.0f + float(i / 1400) * 3.0f +
                           20.0f * std::sin(float(i) * 0.08f);
                stroke.points.push_back({x, y, uint16_t(800 + (i * 97) % 3200), 8,
                                         int16_t((i % 11) * 300 - 1500),
                                         int16_t((i % 7) * 400 - 1200),
                                         int64_t(i) * 1000});
            }
            RasterizationStats stats;
            auto t0 = Clock::now();
            for (int page = 0; page < 20; ++page) {
                stroke.id = static_cast<uint32_t>(page + 1);
                rasterizeStrokeBounded(surf, stroke, cam, nullptr, false,
                                       {4096, 4096}, &stats);
            }
            auto t1 = Clock::now();
            double us = std::chrono::duration<double, std::micro>(t1-t0).count();
            std::printf("%-10s budget=%zu/%zu 20 pages %.0f us\n",
                        tool == ToolType::Pencil ? "pencil" : "highlight",
                        stats.pointsConsidered, stats.segmentsEmitted, us);
        }
    }
    // Enlarged opaque photo redraw: source rows repeat at zoom > 1. The
    // partial crop checks the same optimization on a dirty rectangle.
    {
        InkCanvasApp a;
        a.init(1404, 1872, dir);
        auto photo = std::make_shared<Surface8>();
        photo->resize(1200, 900);
        for (int y = 0; y < photo->height; ++y)
            for (int x = 0; x < photo->width; ++x)
                photo->pixels[static_cast<size_t>(y) * photo->width + x] =
                    static_cast<uint8_t>((x * 17 + y * 31) & 255);
        BoardItem item;
        item.origin = {0, 0};
        item.bitmap = photo;
        a.canvas.items.push_back(item);
        a.canvas.camera.zoom = 2.25f;
        auto render = [&](const RectI& clip) {
            auto t0 = Clock::now();
            for (int i = 0; i < 20; ++i) a.canvas.render(a.surface, clip);
            auto t1 = Clock::now();
            return std::chrono::duration<double, std::micro>(t1 - t0).count();
        };
        double full = render({0, 0, a.surface.width, a.surface.height});
        uint64_t fullHash = surfaceHash(a.surface);
        double crop = render({120, 180, 1180, 1620});
        if (surfaceHash(a.surface) != fullHash) return 1;
        std::printf("photo-render full20 %.0f crop20 %.0f us hashes %016llx/%016llx\n",
                    full, crop, static_cast<unsigned long long>(fullHash),
                    static_cast<unsigned long long>(surfaceHash(a.surface)));
    }
    // Time the photo outline separately from the redraw on lift.
    {
        Surface8 surf, bg;
        surf.resize(1404, 1872);
        bg = surf;
        auto photo = std::make_shared<Surface8>();
        photo->resize(1200, 900);
        photo->fillRect(0, 0, 1200, 900, 210);
        Camera cam;
        DraftController dc;
        dc.begin({{}, 1.0f, {}, photo}, 0, 0, 1404, 1768, cam);
        auto b0 = dc.item.screen(cam);
        dc.startInteraction({float(b0.x0 + 100), float(b0.y0 + 100)}, cam);
        auto t0 = Clock::now();
        for (int i = 0; i < 60; ++i) {
            dc.updateMove({float(b0.x0 + 100 + i * 3), float(b0.y0 + 100 + i * 2)}, 1404, 1768, cam);
            dc.paint(surf, bg, cam, 1768, true, 1000 + i * 25);
        }
        auto t1 = Clock::now();
        dc.endInteraction();
        dc.paint(surf, bg, cam, 1768, false, 3000);
        auto t2 = Clock::now();
        auto us = [](auto a, auto b) { return std::chrono::duration<double, std::micro>(b - a).count(); };
        printf("%-7s wire60 %.0f settle %.0f us\n", "photo", us(t0, t1), us(t1, t2));
    }
    // Model a library with default titles and no generated thumbnails.
    auto library = std::filesystem::path(dir) / "library";
    std::filesystem::create_directory(library);
    std::ofstream(library / "welcomed") << "1";
    for (int i = 0; i < 1000; ++i)
        std::ofstream(library / ("notebook_" + std::to_string(i) + ".indb"));
    std::vector<double> startup;
    for (int i = 0; i < 9; ++i) {
        NotesWorkspace app(true);
        auto start = Clock::now();
        app.init(1404, 1872, library.string());
        startup.push_back(std::chrono::duration<double, std::micro>(Clock::now()-start).count());
        if (app.ui.notes.size() != 1000) return 1;
    }
    std::sort(startup.begin(), startup.end());
    printf("Home    1000 notes median %.0f us\n", startup[startup.size()/2]);
    std::filesystem::remove_all(dir);
}
