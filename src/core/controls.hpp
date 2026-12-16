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
        Rename,
        Refresh,
        New,
        Previous,
        Next,
        Export,
        Leave,
        Guide,
        Hide,
        Paper = 40,
        Slider = 50,
        Fingers,
        WholeErase,
        BrushErase,
        Note = 100
    };
    enum class Panel { None, Menu, Scale, Settings, ConfirmExit };
    Panel panel = Panel::None;
    struct NoteRow {
        std::string id, title;
    };
    std::vector<NoteRow> notes;
    struct NativeLabel {
        RectI rect;
        std::string title;
        bool selected;
    };
    bool nativeText = false;
    std::vector<NativeLabel> nativeLabels;
    int page = 0;
    static constexpr int sliderRadius = 430, minWidth = 2, maxWidth = 24;
    int halfPixels = 6;
    bool fingers = true, brushErase = false;
    int widthAt(float x, int screenWidth) const {
        float fraction = std::clamp((x - screenWidth / 2 + sliderRadius) / (2 * sliderRadius), 0.f, 1.f);
        return minWidth + std::lround((maxWidth - minWidth) * fraction);
    }
    float inkWidth() const { return halfPixels * .5f; }
    static constexpr int pageSize = 5;
    bool hidden = true;
    int tool = art::Pen;
    std::string hint;
    static constexpr int height = 128;

    int hit(Vec2 p) const {
        for (auto &b : buttons)
            if (b.rect.contains(p.x, p.y))
                return b.action;
        return -1;
    }

    void draw(Surface8 &s, float zoom, TemplateType paper, const std::string &name) {
        buttons.clear();
        nativeLabels.clear();
        int w = s.width;
        if (hidden) {
            if (!hint.empty())
                drawHint(s);
            return;
        }
        const int dock = s.height - height;
        s.fillRect(0, dock, w, s.height, 255);
        s.fillRect(0, dock, w, dock + 3, 0);
        constexpr int icons[] = {art::Pen,  art::Brush, art::Erase, art::Line, art::Circle,
                                 art::Move, art::Fit,   art::Zoom,  art::Undo, art::Redo,
                                 art::Down, art::Gear,  art::Menu};
        int unit = std::min(124, (w - 88) / 13), x = (w - unit * 13 - 72) / 2;
        for (int i = 0; i < int(std::size(icons)); ++i) {
            if (i == 3 || i == 5 || i == 8 || i == 10) {
                s.fillRect(x + 8, dock + 35, x + 10, dock + 93, 145);
                x += 18;
            }
            int icon = icons[i], cx = x + unit / 2;
            bool open = (icon == art::Menu && panel == Panel::Menu) ||
                        (icon == art::Gear && panel == Panel::Settings) ||
                        (icon == art::Zoom && panel == Panel::Scale);
            bool selected = tool == icon || open;
            if (selected)
                box(s, {x + 4, dock + 14, x + unit - 4, dock + 114}, true);
            buttons.push_back({{x, dock, x + unit, s.height}, icon == art::Down ? int(Hide) : icon});
            if (icon == art::Zoom)
                label(s, cx, dock + 64, std::to_string(int(std::round(zoom * 100))) + "%", selected);
            else
                stamp(s, cx, dock + 64, open ? art::Close : icon, selected);
            x += unit;
        }
        if (panel == Panel::Scale) {
            int c = std::min(w - 280, buttons[art::Zoom].rect.x0 + unit / 2);
            box(s, {c - 258, dock - 147, c + 258, dock - 15}, false);
            button(s, c - 162, dock - 81, 144, Smaller, "-");
            button(s, c, dock - 81, 144, Actual, "100%");
            button(s, c + 162, dock - 81, 144, Larger, "+");
        } else if (panel == Panel::Menu) {
            int c = w / 2;
            const int y0 = dock - 830;
            box(s, {w / 2 - 350, y0, w / 2 + 350, dock}, false);
            label(s, w / 2, y0 + 65, "Notes");
            button(s, c - 144, y0 + 150, 274, New, "+ New note", true);
            button(s, c + 145, y0 + 150, 274, Rename, "Rename");
            for (int i = 0; i < pageSize; ++i) {
                int index = page * pageSize + i;
                if (index >= int(notes.size()))
                    break;
                auto &row = notes[index];
                std::string text = row.title;
                if (nativeText &&
                    std::any_of(text.begin(), text.end(), [](unsigned char ch) { return ch >= 128; })) {
                    int y = y0 + 256 + i * 97;
                    nativeLabels.push_back({{c - 255, y - 33, c + 255, y + 33}, text, row.id == name});
                    text.clear();
                }
                if (measure(text) > 508) {
                    while (!text.empty() && measure(text) > 472)
                        text.pop_back();
                    text += "...";
                }
                button(s, c, y0 + 256 + i * 97, 566, Note + index, text, row.id == name);
            }
            if (page > 0)
                button(s, c - 193, y0 + 750, 176, Previous, "Previous");
            if ((page + 1) * pageSize < int(notes.size()))
                button(s, c + 191, y0 + 750, 176, Next, "Next");
            label(s, c, y0 + 750,
                  std::to_string(page + 1) + " / " +
                      std::to_string((notes.size() + pageSize - 1) / pageSize));
        } else if (panel == Panel::Settings) {
            int c = w / 2, y = dock - 710;
            box(s, {c - 530, y - 184, c + 530, dock}, false);
            label(s, c - 299, y - 141, "Finger drawing");
            button(s, c - 299, y - 64, 330, Fingers, fingers ? "On" : "Off", fingers);
            stamp(s, c + 107, y - 141, art::Erase);
            label(s, c + 221, y - 141, "Eraser");
            button(s, c + 54, y - 64, 252, WholeErase, "Stroke", !brushErase);
            button(s, c + 339, y - 64, 252, BrushErase, "Brush", brushErase);
            s.fillRect(c - 465, y, c + 465, y + 2, 170);
            label(s, c, y + 53, "Ink width");
            drawWidth(s);
            s.fillRect(c - 465, y + 252, c + 465, y + 254, 170);
            label(s, c, y + 304, "Paper");
            for (int i = 0; i < 5; ++i) {
                int cx = c + (i - 2) * 190;
                RectI tile{cx - 81, y + 354, cx + 81, y + 486};
                box(s, tile, false);
                RectI inside = tile.expanded(-11);
                Camera cam;
                cam.zoom = .52f;
                s.drawTemplate(TemplateType(i), cam, inside);
                if (int(paper) == i)
                    s.fillRect(cx - 65, y + 500, cx + 65, y + 508, 0);
                buttons.push_back({tile, Paper + i});
            }
            s.fillRect(c - 465, y + 548, c + 465, y + 550, 170);
            int actions[] = {Guide, Refresh, Export, Leave};
            int symbols[] = {art::Help, art::Refresh, art::Save, art::Exit};
            const char *names[] = {"Gestures", "Refresh", "Export", "Exit"};
            for (int i = 0; i < 4; i++) {
                int cx = c - 348 + i * 232;
                stamp(s, cx, y + 606, symbols[i]);
                label(s, cx, y + 658, names[i]);
                buttons.push_back({{cx - 106, y + 563, cx + 106, dock - 8}, actions[i]});
            }
            buttons.push_back({{c - 465, y + 77, c + 465, y + 173}, Slider});
        } else if (panel == Panel::ConfirmExit) {
            int c = w / 2;
            box(s, {c - 340, dock - 226, c + 340, dock}, false);
            label(s, c, dock - 166, "Save and exit?");
            button(s, c - 155, dock - 76, 278, -1, "Cancel");
            button(s, c + 155, dock - 76, 278, Leave, "Save & exit", true);
        } else if (!hint.empty()) {
            drawHint(s);
        }
    }

    RectI widthArea(const Surface8 &s) const {
        int c = s.width / 2, y = s.height - height - 710;
        return {c - 470, y + 78, c + 470, y + 241};
    }
    void drawWidth(Surface8 &s) const {
        auto r = widthArea(s);
        int c = s.width / 2, y = r.y0 + 47;
        s.fillRect(r.x0, r.y0, r.x1, r.y1, 255);
        s.fillRect(c - sliderRadius, y - 2, c + sliderRadius + 1, y + 3, 120);
        int x = c - sliderRadius + (halfPixels - minWidth) * 2 * sliderRadius / (maxWidth - minWidth);
        s.fillRect(c - sliderRadius, y - 4, x, y + 5, 0);
        s.fillCircle(x, y, 24, 0);
        s.fillCircle(x, y, 11, 255);
        s.drawCapsule(c - 265, y + 81, inkWidth() / 2, c + 70, y + 81, inkWidth() / 2, 0);
        label(s, c + 195, y + 81, std::to_string(halfPixels / 2) + (halfPixels % 2 ? ".5 px" : " px"));
    }

private:
    void drawHint(Surface8 &s) {
        int w = s.width, center = w / 2;
        int y = s.height - 90 - (hidden ? 0 : height);
        int half = std::min(w / 2 - 12, measure(hint) / 2 + 42);
        box(s, {center - half, y - 45, center + half, y + 45}, false);
        label(s, center, y, hint);
    }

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
