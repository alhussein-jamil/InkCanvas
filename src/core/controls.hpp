#pragma once
#include "art.hpp"
#include "rasterizer.hpp"
#include <string>

namespace inkcanvas {
class Controls {
public:
    enum Action {
        Smaller = art::Count,
        Actual,
        Larger,
        Paper,
        Refresh,
        New,
        Previous,
        Next,
        Export,
        Leave,
        Guide,
        Hide
    };
    enum class Panel { None, Menu, Scale };
    Panel panel = Panel::None;
    bool hidden = false;
    int tool = art::Pen;
    std::string hint;
    static constexpr int height = 128;

    int hit(Vec2 p) const {
        for (auto &b : buttons)
            if (b.rect.contains(p.x, p.y))
                return b.action;
        return -1;
    }

    void draw(Surface8 &s, float zoom, bool dots, const std::string &name) {
        buttons.clear();
        int w = s.width, center = w / 2;
        if (hidden) {
            box(s, {12, 12, 108, 108}, false);
            stamp(s, 60, 60, art::Menu);
            buttons.push_back({{0, 0, 120, 120}, art::Menu});
            return;
        }
        s.fillRect(0, 0, w, height, 255);
        s.fillRect(0, height - 3, w, height, 0);
        int unit = std::min(124, (w - 88) / 11), x = (w - unit * 11 - 72) / 2;
        const char *labels[] = {"Pen", "Brush", "Erase", "Line", "Circle", "Move",
                                "Fit", nullptr, "Undo",  "Redo", "Menu"};
        for (int i = 0; i <= art::Menu; ++i) {
            if (i == 3 || i == 5 || i == 8 || i == 10) {
                s.fillRect(x + 8, 26, x + 10, 100, 150);
                x += 18;
            }
            bool selected = tool == i || (panel == Panel::Menu && i == art::Menu) ||
                            (panel == Panel::Scale && i == art::Zoom);
            if (selected)
                box(s, {x + 4, 8, x + unit - 4, 117}, true);
            buttons.push_back({{x, 0, x + unit, height}, i});
            stamp(s, x + unit / 2, 43, selected && i == art::Menu ? art::Close : i, selected);
            label(s, x + unit / 2, 89,
                  i == art::Zoom ? std::to_string(int(std::round(zoom * 100))) + "%" : labels[i], selected);
            x += unit;
        }
        if (panel == Panel::Scale) {
            int c = std::min(w - 280, buttons[art::Zoom].rect.x0 + unit / 2);
            box(s, {c - 258, 143, c + 258, 275}, false);
            button(s, c - 162, 209, 144, Smaller, "-");
            button(s, c, 209, 144, Actual, "100%");
            button(s, c + 162, 209, 144, Larger, "+");
        } else if (panel == Panel::Menu) {
            int c = w - 365;
            box(s, {c - 344, 144, c + 344, 708}, false);
            label(s, c, 201, name);
            button(s, c - 208, 282, 194, Previous, "Previous");
            button(s, c, 282, 194, New, "New board", true);
            button(s, c + 208, 282, 194, Next, "Next");
            s.fillRect(c - 306, 348, c + 306, 350, 170);
            button(s, c - 156, 418, 296, Paper, dots ? "Blank paper" : "Dot grid");
            button(s, c + 156, 418, 296, Refresh, "Refresh screen");
            button(s, c - 156, 522, 296, Guide, "Quick guide");
            button(s, c + 156, 522, 296, Hide, "Hide tools");
            button(s, c - 156, 626, 296, Export, "Export SVG + PNG");
            button(s, c + 156, 626, 296, Leave, "Save & exit");
        } else if (!hint.empty()) {
            int y = s.height - 90;
            int half = std::min(w / 2 - 12, measure(hint) / 2 + 42);
            box(s, {center - half, y - 45, center + half, y + 45}, false);
            label(s, center, y, hint);
        }
    }

private:
    struct Button {
        RectI rect;
        int action;
    };
    std::vector<Button> buttons;
    static int glyph(unsigned char ch) { return ch >= 32 && ch <= 126 ? ch - 32 : '?' - 32; }
    static int measure(const std::string &str) {
        int width = 0;
        for (auto ch : str)
            width += art::advance[glyph(ch)];
        return width;
    }
    static void mask(Surface8 &s, int x, int y, int w, int h, const uint8_t *src, bool invert) {
        for (int j = 0; j < h; ++j) {
            if (y + j < 0 || y + j >= s.height)
                continue;
            for (int i = std::max(0, -x); i < std::min(w, s.width - x); ++i) {
                int a = src[j * w + i];
                if (a)
                    s.pixels[(y + j) * s.width + x + i] = invert ? a : 255 - a;
            }
        }
    }
    static void stamp(Surface8 &s, int x, int y, int i, bool inverse = false) {
        mask(s, x - 24, y - 24, 48, 48, art::masks + i * 48 * 48, inverse);
    }
    static void label(Surface8 &s, int x, int y, const std::string &str, bool inverse = false) {
        x -= measure(str) / 2;
        for (auto ch : str) {
            int i = glyph(ch);
            mask(s, x, y - 16, 32, 38, art::masks + art::Count * 48 * 48 + i * 32 * 38, inverse);
            x += art::advance[i];
        }
    }
    static void box(Surface8 &s, RectI r, bool solid) {
        auto rounded = [&](RectI b, int radius, int color) {
            for (int y = b.y0; y < b.y1; ++y) {
                int d = std::max({0, b.y0 + radius - y - 1, y - b.y1 + radius});
                int inset = radius - int(std::round(std::sqrt(radius * radius - d * d)));
                s.fillRect(b.x0 + inset, y, b.x1 - inset, y + 1, color);
            }
        };
        rounded(r, 20, 0);
        if (!solid)
            rounded(r.expanded(-3), 17, 255);
    }
    void button(Surface8 &s, int x, int y, int w, int id, const std::string &txt, bool inverse = false) {
        RectI r{x - w / 2, y - 42, x + w / 2, y + 42};
        buttons.push_back({r, id});
        box(s, r, inverse);
        label(s, x, y, txt, inverse);
    }
};
} // namespace inkcanvas
