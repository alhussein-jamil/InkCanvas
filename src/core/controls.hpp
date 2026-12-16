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
        PenOnly,
        Gestures,
        Fingers,
        WholeErase,
        BrushErase,
        AddText, AddImage, SelectItem, ImagePrev, ImageNext, EditText,
        Shrink, Grow, Accept, Cancel, Remove,
        File = 80,
        Note = 100
    };
    enum class Panel { None, Menu, Scale, Settings, ConfirmExit, Insert, Images, Pick, Place };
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
    struct FileRow { std::string name, path; };
    std::vector<FileRow> files;
    bool existing = false, textItem = false;
    int page = 0;
    static constexpr int sliderRadius = 430, minWidth = 2, maxWidth = 24;
    int halfPixels = 6;
    // Values 0 and 1 retain the saved finger-drawing preference.
    enum class Input { Pen = 0, Draw = 1, Gestures = 2 };
    Input input = Input::Draw;
    bool brushErase = false;
    int widthAt(float x) const {
        float fraction = std::clamp(.5f + (x - layout.width / 2) / (2 * sliderRadius * layout.scale), 0.f, 1.f);
        return minWidth + std::lround((maxWidth - minWidth) * fraction);
    }
    float inkWidth() const { return halfPixels * .5f; }
    static constexpr int pageSize = 5;
    bool hidden = true;
    int tool = art::Pen;
    std::string hint;
    // Layout coordinates are centered horizontally and anchored to the bottom.
    // Only UI geometry uses these units. Board coordinates stay in physical pixels.
    static constexpr int bar = 104;
    struct Layout {
        int width = 0, height = 0, span = 1404;
        float scale = 1;
        void resize(int w, int h) {
            if (width == w && height == h) return;
            width = w;
            height = h;
            float density = std::sqrt(std::min(w,h) / 1404.f);
            scale = std::min({(w > h ? .74f : .80f) * density, 1.05f, w/1404.f, h/1040.f});
            span = w > h && w >= 1600 * scale ? 1600 : 1404;
        }
        int px(int units) const { return std::lround(units * scale); }
        int x(int u) const { return width / 2 + px(u - span/2); }
        int y(int v) const { return height + px(v); }
        RectI rect(RectI r) const { return {x(r.x0), y(r.y0), x(r.x1), y(r.y1)}; }
    } layout;

    int dockHeight() const { return layout.px(bar); }
    // Reserve pager space only for multi-page lists. Keep navigation
    // controls stationary when a user reaches a shorter final page.
    static int listDepth(size_t count, int header, int row) {
        return header + row * std::clamp(int(count), 1, pageSize) + (count > pageSize ? 110 : 0);
    }
    int notesDepth() const { return listDepth(notes.size(), 230, 97); }
    int imagesDepth() const { return listDepth(files.size(), 187, 109); }
    int panelTop(Panel p) const {
        int depth = 0;
        switch (p) {
            case Panel::Insert: depth = 202; break;
            case Panel::Scale: depth = 147; break;
            case Panel::Settings: depth = 894; break;
            case Panel::Menu: depth = notesDepth(); break;
            case Panel::Images: depth = imagesDepth(); break;
            case Panel::ConfirmExit: depth = 226; break;
            default: break;
        }
        return layout.y(-bar-depth);
    }
    RectI preferencesArea() const {
        int c = layout.span/2;
        return layout.rect({c-500,-bar-890,c+500,-bar-710});
    }
    RectI widthArea() const {
        int c = layout.span/2;
        return layout.rect({c-470,-bar-632,c+470,-bar-469});
    }


    int hit(Vec2 p) const {
        for (auto &b : buttons)
            if (b.rect.contains(p.x, p.y))
                return b.action;
        return -1;
    }

    void draw(Surface8 &s, float zoom, TemplateType paper, const std::string &name) {
        buttons.clear();
        nativeLabels.clear();
        layout.resize(s.width,s.height);
        if (!hidden || !hint.empty()) {
            int side = std::max(1,layout.px(42));
            icons.prepare(art::masks,art::Count,48,48,side,side);
            letters.prepare(art::masks+art::Count*48*48,95,32,38,
                            std::max(1,layout.px(32)),std::max(1,layout.px(38)));
        }
        drawControls(s,zoom,paper,name);
        for (auto& b : buttons) b.rect = layout.rect(b.rect);
        for (auto& label : nativeLabels) label.rect = layout.rect(label.rect);
    }

private:
    void drawControls(Surface8 &s, float zoom, TemplateType paper, const std::string &name) {
        int w = layout.span;
        if (hidden) {
            if (!hint.empty())
                drawHint(s);
            return;
        }
        const int dock = -bar;
        s.fillRect(0, layout.y(dock), s.width, s.height, 255);
        s.fillRect(0, layout.y(dock), s.width, layout.y(dock)+std::max(1,layout.px(2)), 0);
        if (panel == Panel::Place || panel == Panel::Pick) {
            auto control = [&](int cx, int icon, int action, const char* text, bool dark = false) {
                RectI r{cx-81,dock+6,cx+81,-5};
                if (dark) box(s, r, true);
                stamp(s, cx, dock+34, icon, dark);
                label(s, cx, dock+75, text, dark);
                buttons.push_back({r,action});
            };
            control(100, art::Close, Cancel, "Cancel");
            if (panel == Panel::Pick) {
                label(s, w/2, dock+52, "Tap a label or picture to edit");
                return;
            }
            if (existing) control(284, art::Trash, Remove, "Delete");
            if (textItem) control(w/2-204, art::Text, EditText, "Edit");
            if (!existing) label(s, 320, dock+52, "Drag to move");
            button(s,w/2+5,dock+52,150,Shrink,"-");
            button(s,w/2+183,dock+52,150,Grow,"+");
            control(w-110,art::Check,Accept,"Done",true);
            if (!hint.empty()) drawHint(s);
            return;
        }
        constexpr int icons[] = {art::Pen,  art::Brush, art::Erase, art::Line, art::Circle,
                                 art::Move, art::Plus,   art::Zoom,  art::Undo, art::Redo,
                                 art::Down, art::Gear,  art::Menu};
        int unit = std::min(124, (w - 88) / 13), x = (w - unit * 13 - 72) / 2;
        for (int i = 0; i < int(std::size(icons)); ++i) {
            if (i == 3 || i == 5 || i == 8 || i == 10) {
                fill(s,{x+8,dock+30,x+10,dock+75},155);
                x += 18;
            }
            int icon = icons[i], cx = x + unit / 2;
            bool open = (icon == art::Plus && (panel == Panel::Insert || panel == Panel::Images)) ||
                        (icon == art::Menu && panel == Panel::Menu) ||
                        (icon == art::Gear && panel == Panel::Settings) ||
                        (icon == art::Zoom && panel == Panel::Scale);
            bool selected = tool == icon || open;
            if (selected)
                box(s, {cx-41, dock+12, cx+41, dock+94}, true);
            buttons.push_back({{x, dock, x + unit, 0}, icon == art::Down ? int(Hide) : icon});
            if (icon == art::Zoom)
                label(s, cx, dock + 53, std::to_string(int(std::round(zoom * 100))) + "%", selected);
            else
                stamp(s, cx, dock + 53, open ? art::Close : icon, selected);
            x += unit;
        }
        if (panel == Panel::Insert) {
            int c = w / 2;
            box(s,{c-360,dock-202,c+360,dock},false);
            int symbols[] = {art::Text,art::Picture,art::Select};
            int actions[] = {AddText,AddImage,SelectItem};
            const char* names[] = {"Text","Image","Select"};
            for (int i=0;i<3;++i) {
                int x = c + 224*(i-1);
                stamp(s,x,dock-126,symbols[i]);
                label(s,x,dock-59,names[i]);
                buttons.push_back({{x-104,dock-193,x+104,dock-5},actions[i]});
            }
        } else if (panel == Panel::Images) {
            int c = w/2, y = dock-imagesDepth();
            box(s,{c-520,y,c+520,dock},false);
            label(s,c,y+60,"Images");
            label(s,c,y+119,"Copy PNG, JPG or BMP files to InkCanvas/Images");
            if (files.empty()) label(s,c,y+220,"No images found");
            for (int i=0; i<pageSize; ++i) {
                int index = page*pageSize + i;
                if (index >= int(files.size())) break;
                auto name = files[index].name;
                int cy = y+220+i*109;
                if (nativeText && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 /._-") != std::string::npos) {
                    nativeLabels.push_back({{c-425,cy-33,c+425,cy+33},name,false});
                    name.clear();
                }
                if (measure(name)>830) {
                    while (name.size()>5 && measure(name)>780) name.erase(name.size()-5,1);
                    name.insert(name.size()-4,"...");
                }
                button(s,c,cy,880,File+i,name);
            }
            if(page) button(s,c-300,dock-74,240,ImagePrev,"Previous");
            if((page+1)*pageSize<int(files.size())) button(s,c+300,dock-74,240,ImageNext,"Next");
            if(files.size()>pageSize) label(s,c,dock-74,std::to_string(page+1)+" / "+std::to_string((files.size()+pageSize-1)/pageSize));
        } else if (panel == Panel::Scale) {
            int c = w/2;
            box(s, {c - 355, dock - 147, c + 355, dock - 15}, false);
            button(s, c - 250, dock - 81, 144, Smaller, "-");
            button(s, c - 84, dock - 81, 144, Actual, "100%");
            button(s, c + 84, dock - 81, 144, Larger, "+");
            button(s, c + 250, dock - 81, 144, art::Fit, "Fit");
        } else if (panel == Panel::Menu) {
            int c = w / 2;
            const int y0 = dock - notesDepth();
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
                button(s, c - 193, dock - 74, 176, Previous, "Previous");
            if ((page + 1) * pageSize < int(notes.size()))
                button(s, c + 191, dock - 74, 176, Next, "Next");
            if (notes.size() > pageSize)
                label(s, c, dock - 74,
                  std::to_string(page + 1) + " / " +
                      std::to_string((notes.size() + pageSize - 1) / pageSize));
        } else if (panel == Panel::Settings) {
            int c = w / 2, y = dock - 710;
            box(s, {c - 530, y - 184, c + 530, dock}, false);
            label(s, c - 192, y - 141, "Input");
            button(s, c - 384, y - 64, 188, PenOnly, "Pen only", input == Input::Pen);
            button(s, c - 192, y - 64, 192, Gestures, "Gestures", input == Input::Gestures);
            button(s, c - 10, y - 64, 164, Fingers, "Finger ink", input == Input::Draw);
            fill(s, {c+91, y-156, c+93, y-30}, 170);
            stamp(s, c + 224, y - 141, art::Erase);
            label(s, c + 330, y - 141, "Eraser");
            button(s, c + 202, y - 64, 184, WholeErase, "Stroke", !brushErase);
            button(s, c + 390, y - 64, 180, BrushErase, "Brush", brushErase);
            fill(s,{c - 465, y, c + 465, y + 2},170);
            label(s, c, y + 53, "Ink width");
            drawWidth(s);
            fill(s,{c - 465, y + 252, c + 465, y + 254},170);
            label(s, c, y + 304, "Paper");
            for (int i = 0; i < 5; ++i) {
                int cx = c + (i - 2) * 190;
                RectI tile{cx - 81, y + 354, cx + 81, y + 486};
                box(s, tile, false);
                RectI inside = tile.expanded(-11);
                Camera cam;
                cam.zoom = .52f * layout.scale;
                s.drawTemplate(TemplateType(i), cam, layout.rect(inside));
                if (int(paper) == i)
                    fill(s,{cx - 65, y + 500, cx + 65, y + 508},0);
                buttons.push_back({tile, Paper + i});
            }
            fill(s,{c - 465, y + 548, c + 465, y + 550},170);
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

public:
    void drawWidth(Surface8 &s) const {
        int c = layout.span/2, y = -bar-585;
        auto r = widthArea();
        s.fillRect(r.x0,r.y0,r.x1,r.y1,255);
        fill(s,{c-sliderRadius,y-2,c+sliderRadius+1,y+3},120);
        int x = c - sliderRadius + (halfPixels-minWidth)*2*sliderRadius/(maxWidth-minWidth);
        fill(s,{c-sliderRadius,y-4,x,y+5},0);
        s.fillCircle(layout.x(x),layout.y(y),layout.px(21),0);
        s.fillCircle(layout.x(x),layout.y(y),layout.px(9),255);
        // Keep the sample at actual pen width.
        s.drawCapsule(layout.x(c-265),layout.y(y+81),inkWidth()/2,layout.x(c+70),layout.y(y+81),inkWidth()/2,0);
        label(s,c+195,y+81,std::to_string(halfPixels/2)+(halfPixels%2 ? ".5 px" : " px"));
    }

private:
    void drawHint(Surface8 &s) {
        int w = layout.span, center = w / 2;
        int y = -90 - (hidden ? 0 : bar);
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
    // Resample the small UI atlas once per size, never per pointer sample.
    // The full-resolution atlas remains available to canvas text.
    struct Masks {
        int w = 0, h = 0;
        std::vector<uint8_t> data;
        void prepare(const uint8_t* src, int count, int sw, int sh, int dw, int dh) {
            if (w == dw && h == dh) return;
            w = dw;
            h = dh;
            data.resize(size_t(count)*w*h);
            for (int k = 0; k < count; ++k) {
                for (int y = 0; y < h; ++y) {
                    float v = std::max(0.f,(y+.5f)*sh/h-.5f);
                    int j = int(v);
                    auto row = src + j*sw;
                    auto next = src + std::min(j+1,sh-1)*sw;
                    for (int x = 0; x < w; ++x) {
                        float u = std::max(0.f,(x+.5f)*sw/w-.5f);
                        int i = int(u), right = std::min(i+1,sw-1);
                        float a = row[i] + (row[right]-row[i])*(u-i);
                        float b = next[i] + (next[right]-next[i])*(u-i);
                        data[(k*h+y)*w+x] = uint8_t(a+(b-a)*(v-j)+.5f);
                    }
                }
                src += sw*sh;
            }
        }
        void draw(Surface8& s, int x, int y, int index, bool inverse) const {
            auto src = data.data() + index*w*h;
            for (int j = std::max(0,-y); j < std::min(h,s.height-y); ++j) {
                for (int i = std::max(0,-x); i < std::min(w,s.width-x); ++i) {
                    int a = src[j*w+i];
                    if (a) s.pixels[(y+j)*s.width+x+i] = inverse ? a : 255-a;
                }
            }
        }
    };
    Masks icons, letters;
    void stamp(Surface8 &s, int x, int y, int i, bool inverse = false) const {
        icons.draw(s,layout.x(x)-icons.w/2,layout.y(y)-icons.h/2,i,inverse);
    }
    void label(Surface8 &s, int x, int y, const std::string &str, bool inverse = false) const {
        x -= measure(str)/2;
        for (auto ch : str) {
            int i = glyph(ch);
            letters.draw(s,layout.x(x),layout.y(y-16),i,inverse);
            x += art::advance[i];
        }
    }
    void fill(Surface8 &s, RectI r, int color) const {
        auto b = layout.rect(r);
        s.fillRect(b.x0,b.y0,b.x1,b.y1,color);
    }
    void box(Surface8 &s, RectI r, bool solid) const {
        r = layout.rect(r);
        auto rounded = [&](RectI b, int radius, int color) {
            for (int y = b.y0; y < b.y1; ++y) {
                int d = std::max({0, b.y0 + radius - y - 1, y - b.y1 + radius});
                int inset = radius - int(std::round(std::sqrt(radius * radius - d * d)));
                s.fillRect(b.x0 + inset, y, b.x1 - inset, y + 1, color);
            }
        };
        rounded(r, layout.px(14), 0);
        if (!solid)
            rounded(r.expanded(-std::max(1, layout.px(2))), layout.px(12), 255);
    }
    void button(Surface8 &s, int x, int y, int w, int id, const std::string &txt, bool inverse = false) {
        RectI r{x - w / 2, y - 42, x + w / 2, y + 42};
        buttons.push_back({r, id});
        box(s, r.expanded(-5), inverse);
        label(s, x, y, txt, inverse);
    }
};
} // namespace inkcanvas
