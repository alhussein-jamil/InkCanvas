// Deterministic InkPad One replay. Timings include the final lift, not display hardware.
#include "core/app.hpp"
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
    std::filesystem::remove_all(dir);
}
