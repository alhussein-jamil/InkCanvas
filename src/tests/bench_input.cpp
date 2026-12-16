// Deterministic InkPad One replay. Timings include the final lift, not display hardware.
#include "notes/notes_workspace.hpp"
#include <chrono>
#include <cstdio>
#include <unistd.h>
using namespace inkcanvas;
using Clock = std::chrono::steady_clock;

int main() {
    char dir[] = "/tmp/ink-bench-XXXXXX";
    if (!mkdtemp(dir)) return 1;
    for (auto tool : {art::Pen, art::Line, art::Circle, art::Move, art::Erase, art::Brush}) {
        InkCanvasApp a;
        a.init(1404, 1872, dir);
        a.ui.hint.clear();
        bool brush = tool == art::Brush;
        a.ui.brushErase = brush;
        a.ui.tool = brush ? art::Erase : tool;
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
    // Benchmark photo drag + corner-resize wireframe vs final settle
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
    std::filesystem::remove_all(dir);
}
