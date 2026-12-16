#pragma once
#include "art.hpp"
#include "rasterizer.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace inkcanvas {

class Controls {
public:
    enum Action {
        // Dock & core actions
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
        CornerToggle,
        // Brush Studio actions
        BrushFineliner = 30,
        BrushFountain,
        BrushPencil,
        BrushMarker,
        BrushHighlighter,
        ShadeBlack,
        ShadeDark,
        ShadeGray,
        // Paper templates (40..44)
        Paper = 40,
        // Slider & settings
        Slider = 50,
        FingerDrawsToggle,
        WholeErase,
        BrushErase,
        // Shapes (60..65)
        ShapeLine = 60,
        ShapeArrow,
        ShapeRect,
        ShapeCircle,
        ShapeTriangle,
        ShapeAxes,
        // Insert & Place
        AddText = 70,
        AddImage,
        AddSticky,
        SelectItem,
        ImagePrev,
        ImageNext,
        EditText,
        Accept,
        Cancel,
        Remove,
        // Dynamic lists (non-overlapping ranges for up to 1000 notes)
        File = 80,
        Note = 1000,
        RenameRow = 2000,
        DeleteRow = 3000
    };

    enum class Panel {
        None,
        Brushes,
        Eraser,
        Shapes,
        Insert,
        Images,
        Scale,
        Menu,
        Settings,
        ConfirmExit,
        Pick,
        Place
    };

    Panel panel = Panel::None;

    struct NoteRow {
        std::string id, title, meta;
    };
    std::vector<NoteRow> notes;
    std::string confirmDeleteId;

    struct NativeLabel {
        RectI rect;
        std::string title;
        bool selected;
    };
    bool nativeText = false;
    std::vector<NativeLabel> nativeLabels;

    struct FileRow {
        std::string name, path;
    };
    std::vector<FileRow> files;

    bool existing = false;
    bool textItem = false;
    int page = 0;

    static constexpr int sliderRadius = 380, minWidth = 2, maxWidth = 24;
    int halfPixels = 6;
    uint8_t inkShade = 0; // 0=Black, 72=Dark, 140=Gray

    ToolType activeBrush = ToolType::Fineliner;
    ShapeKind activeShape = ShapeKind::Line;
    bool brushErase = false;
    bool fingerDraws = false; // Simplified: 2-finger pan/pinch/undo ALWAYS work; optional 1-finger ink

    int tool = art::Pen; // art::Pen (writing), art::Erase, art::Line (shapes), art::Move
    bool hidden = true;
    bool badgeHidden = false; // Auto-hides corner badge while actively drawing!
    std::string hint;

    static constexpr int pageSize = 5;
    static constexpr int bar = 116; // Slightly taller for BIGGER, ultra-legible 54px icons!

    int widthAt(float x) const {
        float fraction = std::clamp(0.5f + (x - layout.width * 0.5f) / (2.0f * sliderRadius * layout.scale), 0.0f, 1.0f);
        return minWidth + int(std::lround((maxWidth - minWidth) * fraction));
    }
    float inkWidth() const { return halfPixels * 0.5f; }

    struct Layout {
        int width = 0, height = 0, span = 1404;
        float scale = 1.0f;
        void resize(int w, int h) {
            if (width == w && height == h) return;
            width = w;
            height = h;
            float density = std::sqrt(std::min(w, h) / 1404.0f);
            scale = std::min({(w > h ? 0.78f : 0.86f) * density, 1.05f, w / 1404.0f, h / 1040.0f});
            span = (w > h && w >= 1600 * scale) ? 1600 : 1404;
        }
        int px(int units) const { return int(std::lround(units * scale)); }
        int x(int u) const { return width / 2 + px(u - span / 2); }
        int y(int v) const { return height + px(v); }
        RectI rect(RectI r) const { return {x(r.x0), y(r.y0), x(r.x1), y(r.y1)}; }
    } layout;

    int dockHeight() const { return layout.px(bar); }

    // Floating corner badge in bottom-right when dock is collapsed
    RectI cornerBadgeRect() const {
        int pad = 22;
        int sz = 82;
        return layout.rect({layout.span - pad - sz, -pad - sz, layout.span - pad, -pad});
    }

    static int listDepth(size_t count, int header, int row) {
        return header + row * std::clamp(int(count), 1, pageSize) + (count > pageSize ? 104 : 0);
    }
    int notesDepth() const { return listDepth(notes.size(), 134, 108); }
    int imagesDepth() const { return listDepth(files.size(), 176, 104); }

    int panelTop(Panel p) const {
        int depth = 0;
        switch (p) {
            case Panel::Brushes:     depth = 470; break;
            case Panel::Eraser:      depth = 148; break;
            case Panel::Shapes:      depth = 276; break;
            case Panel::Insert:      depth = 204; break;
            case Panel::Scale:       depth = 152; break;
            case Panel::Settings:    depth = 520; break;
            case Panel::Menu:        depth = notesDepth() + 16; break;
            case Panel::Images:      depth = imagesDepth() + 16; break;
            case Panel::ConfirmExit: depth = 224; break;
            default: break;
        }
        return layout.y(-bar - depth);
    }

    RectI widthArea() const {
        int c = layout.span / 2;
        int cardBottom = -bar - 16;
        return layout.rect({c - 440, cardBottom - 258, c + 440, cardBottom - 16});
    }

    int hit(Vec2 p) const {
        for (const auto& b : buttons) {
            if (b.rect.contains(int(p.x), int(p.y))) return b.action;
        }
        return -1;
    }

    void draw(Surface8& s, float zoom, TemplateType paper, const std::string& name) {
        buttons.clear();
        nativeLabels.clear();
        layout.resize(s.width, s.height);
        if (!hidden || !badgeHidden || !hint.empty()) {
            int side = std::max(1, layout.px(54)); // Crisp, large 54u icons!
            icons.prepare(art::masks, art::Count, 48, 48, side, side);
            letters.prepare(art::masks + art::Count * 48 * 48, 95, 32, 38,
                            std::max(1, layout.px(32)), std::max(1, layout.px(38)));
        }
        drawControls(s, zoom, paper, name);
        for (auto& b : buttons) b.rect = layout.rect(b.rect);
        for (auto& l : nativeLabels) l.rect = layout.rect(l.rect);
    }

    // Live S-curve stroke preview + width slider inside Floating Brush Studio
    void drawWidthPreview(Surface8& s) const {
        int c = layout.span / 2;
        int cardBottom = -bar - 16;
        auto area = widthArea();
        s.fillRect(area.x0, area.y0, area.x1, area.y1, 255);

        // 1. Live S-curve rendered with the ACTUAL selected brush, width, and shade!
        int py = cardBottom - 188;
        Stroke preview;
        preview.tool = activeBrush;
        preview.base_width = inkWidth();
        preview.gray = (activeBrush == ToolType::Highlighter) ? 195 : inkShade;
        int sx0 = layout.x(c - 260);
        int sx1 = layout.x(c + 120);
        int cy = layout.y(py);
        int amp = layout.px(24);
        constexpr int kPts = 40;
        preview.points.reserve(kPts);
        for (int i = 0; i < kPts; ++i) {
            float t = float(i) / float(kPts - 1);
            float x = sx0 + (sx1 - sx0) * t;
            float y = cy - std::sin(t * 6.2831853f) * amp;
            uint16_t pres = uint16_t(1200 + 2400 * std::sin(t * 3.1415926f));
            preview.points.push_back({x, y, pres, 0});
        }
        Camera idCam;
        rasterizeStroke(s, preview, idCam, &area);
        label(s, c + 250, py, std::to_string(halfPixels / 2) + (halfPixels % 2 ? ".5 px" : " px"));

        // 2. Width slider track & thumb
        int sy = cardBottom - 76;
        fill(s, {c - sliderRadius, sy - 3, c + sliderRadius + 1, sy + 3}, 160);
        int thumbX = c - sliderRadius + (halfPixels - minWidth) * 2 * sliderRadius / (maxWidth - minWidth);
        fill(s, {c - sliderRadius, sy - 4, thumbX, sy + 4}, 0);
        s.fillCircle(layout.x(thumbX), layout.y(sy), float(layout.px(22)), 0);
        s.fillCircle(layout.x(thumbX), layout.y(sy), float(layout.px(10)), 255);
    }

private:
    void drawControls(Surface8& s, float zoom, TemplateType paper, const std::string& name) {
        int w = layout.span;
        const int dock = -bar;
        const int cardBottom = dock - 16;

        // Fullscreen mode: show only the sleek auto-hiding corner logo badge!
        if (hidden) {
            if (!badgeHidden) {
                int pad = 22, sz = 82;
                RectI br{w - pad - sz, -pad - sz, w - pad, -pad};
                floatingCard(s, br);
                stamp(s, (br.x0 + br.x1) / 2, (br.y0 + br.y1) / 2, art::Pen, false);
                buttons.push_back({br.expanded(14), CornerToggle});
            }
            if (!hint.empty()) drawHint(s);
            return;
        }

        // Object Placement floating dock (clean, centered, zero clunky buttons)
        if (panel == Panel::Place || panel == Panel::Pick) {
            floatingCard(s, {32, dock + 10, w - 32, -10});
            auto control = [&](int cx, int icon, int action, const char* text, bool dark = false) {
                RectI vis{cx - 76, dock + 18, cx + 76, -18};
                if (dark) box(s, vis, true, 14);
                stamp(s, cx, dock + 42, icon, dark);
                label(s, cx, dock + 82, text, dark);
                buttons.push_back({{cx - 84, dock + 8, cx + 84, -8}, action});
            };
            control(124, art::Close, Cancel, "Cancel");
            if (panel == Panel::Pick) {
                label(s, w / 2, dock + 58, "Tap a label, sticky, or photo to edit");
                return;
            }
            if (existing) control(296, art::Trash, Remove, "Delete");
            if (textItem) {
                control(existing ? 468 : 296, art::Text, EditText, "Edit");
                label(s, w / 2 + 120, dock + 58, "Drag or pull corners");
            } else {
                label(s, existing ? (w / 2 + 60) : (w / 2), dock + 58, "Drag or pull corners");
            }
            control(w - 124, art::Check, Accept, "Done", true);
            if (!hint.empty()) drawHint(s);
            return;
        }

        // Sleek 9-icon Floating Bottom Dock (BIG 54u icons, generous breathing room!)
        constexpr int dockIcons[] = {
            art::Pen,   // Brushes group (Pen / Fountain / Pencil / Marker / Highlighter)
            art::Erase, // Eraser group (Stroke / Brush)
            art::Circle,// Shapes group (Line / Arrow / Rect / Circle / Triangle / Axes)
            art::Plus,  // Insert group (Text / Image / Sticky / Select)
            art::Undo,
            art::Redo,
            art::Zoom,  // Zoom & Pan pill
            art::Gear,  // Settings & Paper
            art::Menu,  // Notes manager
            art::Down   // Hide to corner badge
        };
        constexpr int kCount = int(std::size(dockIcons));
        int unit = std::min(126, (w - 120) / kCount);
        int divCount = 3;
        int totalW = unit * kCount + divCount * 20;
        int x = (w - totalW) / 2;
        floatingCard(s, {std::max(16, x - 20), dock + 10, std::min(w - 16, x + totalW + 20), -10});

        for (int i = 0; i < kCount; ++i) {
            if (i == 4 || i == 6 || i == 9) {
                fill(s, {x + 9, dock + 34, x + 11, dock + 82}, 195);
                x += 20;
            }
            int icon = dockIcons[i];
            int cx = x + unit / 2;
            bool open = (icon == art::Pen && panel == Panel::Brushes) ||
                        (icon == art::Erase && panel == Panel::Eraser) ||
                        (icon == art::Circle && panel == Panel::Shapes) ||
                        (icon == art::Plus && (panel == Panel::Insert || panel == Panel::Images)) ||
                        (icon == art::Zoom && panel == Panel::Scale) ||
                        (icon == art::Gear && panel == Panel::Settings) ||
                        (icon == art::Menu && panel == Panel::Menu);
            bool selected = (icon == art::Pen && tool == art::Pen) ||
                            (icon == art::Erase && tool == art::Erase) ||
                            (icon == art::Circle && tool == art::Line) ||
                            (icon == art::Zoom && tool == art::Move) ||
                            open;
            if (selected) {
                box(s, {cx - 42, dock + 20, cx + 42, dock + 96}, true, 16);
            }
            int act = (icon == art::Down) ? int(Hide) : icon;
            buttons.push_back({{x, dock, x + unit, 0}, act});
            if (icon == art::Zoom) {
                label(s, cx, dock + 58, std::to_string(int(std::round(zoom * 100))) + "%", selected);
            } else {
                int drawIcon = icon;
                if (icon == art::Pen && activeBrush == ToolType::Fountain) drawIcon = art::Brush;
                if (icon == art::Circle && activeShape == ShapeKind::Line) drawIcon = art::Line;
                stamp(s, cx, dock + 58, open ? art::Close : drawIcon, selected);
            }
            x += unit;
        }

        // === Floating Popover Panels ===
        if (panel == Panel::Brushes) {
            int c = w / 2;
            int y0 = cardBottom - 454;
            floatingCard(s, {c - 490, y0, c + 490, cardBottom});

            // Row 1: 5 Brush Types
            struct BSpec { int act; const char* lbl; ToolType tt; };
            const BSpec brushes[] = {
                {BrushFineliner,   "Pen",       ToolType::Fineliner},
                {BrushFountain,    "Brush",     ToolType::Fountain},
                {BrushPencil,      "Pencil",    ToolType::Pencil},
                {BrushMarker,      "Marker",    ToolType::Marker},
                {BrushHighlighter, "Highlight", ToolType::Highlighter},
            };
            for (int i = 0; i < 5; ++i) {
                int bx = c + (i - 2) * 186;
                button(s, bx, y0 + 62, 178, brushes[i].act, brushes[i].lbl, activeBrush == brushes[i].tt);
            }

            // Row 2: 3 Ink Shades
            fill(s, {c - 440, y0 + 114, c + 440, y0 + 116}, 210);
            label(s, c - 330, y0 + 158, "Shade");
            struct SSpec { int act; const char* lbl; uint8_t g; };
            const SSpec shades[] = {
                {ShadeBlack, "Black", 0},
                {ShadeDark,  "Dark",  72},
                {ShadeGray,  "Gray",  140},
            };
            for (int i = 0; i < 3; ++i) {
                int sx = c - 130 + i * 190;
                button(s, sx, y0 + 158, 170, shades[i].act, shades[i].lbl, inkShade == shades[i].g);
            }
            fill(s, {c - 440, y0 + 202, c + 440, y0 + 204}, 210);

            // Row 3 + 4: Live S-Curve Stroke Preview + Width Slider
            drawWidthPreview(s);
            buttons.push_back({{c - 420, cardBottom - 122, c + 420, cardBottom - 24}, Slider});

        } else if (panel == Panel::Eraser) {
            int c = w / 2 - 260;
            floatingCard(s, {c - 210, cardBottom - 128, c + 210, cardBottom});
            button(s, c - 100, cardBottom - 64, 186, WholeErase, "Stroke", !brushErase);
            button(s, c + 100, cardBottom - 64, 186, BrushErase, "Brush", brushErase);

        } else if (panel == Panel::Shapes) {
            int c = w / 2;
            int y0 = cardBottom - 256;
            floatingCard(s, {c - 380, y0, c + 380, cardBottom});
            struct ShSpec { int act; const char* lbl; ShapeKind sk; };
            const ShSpec shapes[] = {
                {ShapeLine,     "Line",     ShapeKind::Line},
                {ShapeArrow,    "Arrow",    ShapeKind::Arrow},
                {ShapeRect,     "Rect",     ShapeKind::Rect},
                {ShapeCircle,   "Circle",   ShapeKind::Circle},
                {ShapeTriangle, "Triangle", ShapeKind::Triangle},
                {ShapeAxes,     "Axes",     ShapeKind::Axes},
            };
            for (int i = 0; i < 6; ++i) {
                int col = i % 3;
                int row = i / 3;
                int bx = c + (col - 1) * 236;
                int by = y0 + 74 + row * 108;
                button(s, bx, by, 218, shapes[i].act, shapes[i].lbl,
                       tool == art::Line && activeShape == shapes[i].sk);
            }

        } else if (panel == Panel::Insert) {
            int c = w / 2;
            floatingCard(s, {c - 440, cardBottom - 184, c + 440, cardBottom});
            struct ISpec { int sym; int act; const char* lbl; };
            const ISpec items[] = {
                {art::Text,    AddText,    "Text"},
                {art::Picture, AddImage,   "Image"},
                {art::Menu,    AddSticky,  "Sticky"},
                {art::Select,  SelectItem, "Select"},
            };
            for (int i = 0; i < 4; ++i) {
                int ix = c - 315 + i * 210;
                stamp(s, ix, cardBottom - 114, items[i].sym);
                label(s, ix, cardBottom - 46, items[i].lbl);
                buttons.push_back({{ix - 96, cardBottom - 178, ix + 96, cardBottom - 6}, items[i].act});
            }

        } else if (panel == Panel::Images) {
            int c = w / 2, y = cardBottom - imagesDepth();
            floatingCard(s, {c - 500, y, c + 500, cardBottom});
            label(s, c, y + 52, "Images");
            label(s, c, y + 104, "Copy PNG, JPG or BMP to InkCanvas/Images");
            if (files.empty()) label(s, c, y + 196, "No images found");
            for (int i = 0; i < pageSize; ++i) {
                int index = page * pageSize + i;
                if (index >= int(files.size())) break;
                auto fname = files[index].name;
                int cy = y + 196 + i * 104;
                if (nativeText && fname.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 /._-") != std::string::npos) {
                    nativeLabels.push_back({{c - 415, cy - 30, c + 415, cy + 30}, fname, false});
                    fname.clear();
                }
                if (measure(fname) > 810) {
                    while (fname.size() > 5 && measure(fname) > 760) fname.erase(fname.size() - 5, 1);
                    fname.insert(fname.size() - 4, "...");
                }
                button(s, c, cy, 860, File + i, fname);
            }
            if (page) button(s, c - 290, cardBottom - 64, 230, ImagePrev, "Previous");
            if ((page + 1) * pageSize < int(files.size())) button(s, c + 290, cardBottom - 64, 230, ImageNext, "Next");
            if (files.size() > pageSize) label(s, c, cardBottom - 64, std::to_string(page + 1) + " / " + std::to_string((files.size() + pageSize - 1) / pageSize));

        } else if (panel == Panel::Scale) {
            int c = w / 2;
            floatingCard(s, {c - 420, cardBottom - 130, c + 420, cardBottom});
            button(s, c - 320, cardBottom - 65, 146, Smaller, "-");
            button(s, c - 160, cardBottom - 65, 146, Actual, "100%");
            button(s, c,       cardBottom - 65, 146, Larger, "+");
            button(s, c + 160, cardBottom - 65, 146, art::Fit, "Fit");
            button(s, c + 320, cardBottom - 65, 146, art::Move, "Pan", tool == art::Move);

        } else if (panel == Panel::Menu) {
            int c = w / 2;
            const int halfW = 480;
            const int left = c - halfW, right = c + halfW;
            const int y0 = cardBottom - notesDepth();
            floatingCard(s, {left, y0, right, cardBottom});

            // Clean header: left-aligned "Notes (N)" + right-aligned dark "+ New" pill
            std::string heading = "Notes (" + std::to_string(notes.size()) + ")";
            labelLeft(s, left + 42, y0 + 58, heading);
            {
                RectI nb{right - 224, y0 + 24, right - 36, y0 + 92};
                box(s, nb, true, 16);
                label(s, (nb.x0 + nb.x1) / 2, (nb.y0 + nb.y1) / 2, "+ New", true);
                buttons.push_back({nb.expanded(8), New});
            }
            fill(s, {left + 32, y0 + 114, right - 32, y0 + 116}, 205);

            // Airy, modern list rows with left accent bar for active note & inline Rename / Delete
            const int rowH = 108;
            const int listTop = y0 + 124;
            for (int i = 0; i < pageSize; ++i) {
                int index = page * pageSize + i;
                if (index >= int(notes.size())) break;
                const auto& row = notes[index];
                bool isActive = (row.id == name);
                bool confirming = (!confirmDeleteId.empty() && confirmDeleteId == row.id);
                int ry0 = listTop + i * rowH;
                int ry1 = ry0 + rowH - 6;
                int rcy = (ry0 + ry1) / 2;

                if (i > 0) fill(s, {left + 36, ry0 - 3, right - 36, ry0 - 1}, 230);
                if (isActive) {
                    fill(s, {left + 26, ry0 + 4, right - 26, ry1 - 4}, 242);
                    fill(s, {left + 26, ry0 + 16, left + 34, ry1 - 16}, 0);
                }

                // Inline right-side actions (Rename + Delete, or dark "Delete?" confirmation pill)
                int actionLeft = right - 216;
                if (confirming) {
                    RectI cf{right - 212, rcy - 32, right - 36, rcy + 32};
                    box(s, cf, true, 14);
                    label(s, (cf.x0 + cf.x1) / 2, rcy, "Delete?", true);
                    buttons.push_back({cf.expanded(6), DeleteRow + index});
                    actionLeft = cf.x0 - 12;
                } else {
                    bool canDelete = (notes.size() > 1);
                    int renCx = canDelete ? (right - 164) : (right - 76);
                    RectI renBox{renCx - 34, rcy - 34, renCx + 34, rcy + 34};
                    box(s, renBox, false, 14);
                    stamp(s, renCx, rcy, art::Pen, false);
                    buttons.push_back({renBox.expanded(6), RenameRow + index});
                    actionLeft = renBox.x0 - 12;

                    if (canDelete) {
                        int delCx = right - 74;
                        RectI delBox{delCx - 34, rcy - 34, delCx + 34, rcy + 34};
                        box(s, delBox, false, 14);
                        stamp(s, delCx, rcy, art::Trash, false);
                        buttons.push_back({delBox.expanded(6), DeleteRow + index});
                    }
                }

                // Subtle right-aligned metadata (e.g. "Dec 16, 4 KB") before action icons
                int titleMaxW = actionLeft - (left + 56) - 16;
                if (!row.meta.empty() && !confirming) {
                    int mw = measure(row.meta);
                    labelRight(s, actionLeft - 14, rcy, row.meta);
                    titleMaxW -= (mw + 28);
                }

                // Left-aligned note title
                std::string text = row.title;
                if (nativeText && std::any_of(text.begin(), text.end(), [](unsigned char ch) { return ch >= 128; })) {
                    nativeLabels.push_back({{left + 52, rcy - 28, left + 52 + std::max(120, titleMaxW), rcy + 28}, text, false});
                    text.clear();
                } else if (measure(text) > titleMaxW) {
                    while (!text.empty() && measure(text) > std::max(60, titleMaxW - 36)) text.pop_back();
                    text += "...";
                }
                if (!text.empty()) labelLeft(s, left + 52, rcy, text);

                // Tapping row body opens note immediately
                buttons.push_back({{left + 26, ry0, actionLeft, ry1}, Note + index});
            }

            if (notes.size() > pageSize) {
                fill(s, {left + 32, cardBottom - 96, right - 32, cardBottom - 94}, 215);
                if (page > 0) button(s, left + 136, cardBottom - 48, 180, Previous, "< Prev");
                if ((page + 1) * pageSize < int(notes.size())) button(s, right - 136, cardBottom - 48, 180, Next, "Next >");
                label(s, c, cardBottom - 48, std::to_string(page + 1) + " / " + std::to_string((notes.size() + pageSize - 1) / pageSize));
            }

        } else if (panel == Panel::Settings) {
            // Streamlined, airy Settings card (Paper + Finger-draw toggle + Actions)
            int c = w / 2;
            int y0 = cardBottom - 498;
            floatingCard(s, {c - 510, y0, c + 510, cardBottom});

            label(s, c, y0 + 46, "Paper");
            for (int i = 0; i < 5; ++i) {
                int cx = c + (i - 2) * 186;
                RectI tile{cx - 78, y0 + 90, cx + 78, y0 + 216};
                box(s, tile, false);
                RectI inside = tile.expanded(-10);
                Camera cam;
                cam.zoom = 0.52f * layout.scale;
                s.drawTemplate(TemplateType(i), cam, layout.rect(inside));
                if (int(paper) == i) fill(s, {cx - 58, y0 + 230, cx + 58, y0 + 237}, 0);
                buttons.push_back({tile, Paper + i});
            }

            fill(s, {c - 455, y0 + 266, c + 455, y0 + 268}, 205);
            label(s, c - 240, y0 + 322, "Finger draws on canvas");
            button(s, c + 240, y0 + 322, 220, FingerDrawsToggle, fingerDraws ? "ON" : "OFF (Pan)", fingerDraws);

            fill(s, {c - 455, y0 + 374, c + 455, y0 + 376}, 205);
            int actions[] = {Guide, Refresh, Export, Leave};
            int symbols[] = {art::Help, art::Refresh, art::Save, art::Exit};
            const char* names[] = {"Gestures", "Refresh", "Export", "Exit"};
            for (int i = 0; i < 4; ++i) {
                int cx = c - 342 + i * 228;
                stamp(s, cx, y0 + 422, symbols[i]);
                label(s, cx, y0 + 470, names[i]);
                buttons.push_back({{cx - 102, y0 + 382, cx + 102, cardBottom - 6}, actions[i]});
            }

        } else if (panel == Panel::ConfirmExit) {
            int c = w / 2;
            floatingCard(s, {c - 320, cardBottom - 204, c + 320, cardBottom});
            label(s, c, cardBottom - 146, "Save and exit?");
            button(s, c - 148, cardBottom - 62, 264, -1, "Cancel");
            button(s, c + 148, cardBottom - 62, 264, Leave, "Save & exit", true);

        } else if (!hint.empty()) {
            drawHint(s);
        }
    }

    void drawHint(Surface8& s) {
        int w = layout.span, center = w / 2;
        int y = -90 - (hidden ? 0 : bar);
        int half = std::min(w / 2 - 16, measure(hint) / 2 + 42);
        floatingCard(s, {center - half, y - 40, center + half, y + 40});
        label(s, center, y, hint);
    }

    struct Button {
        RectI rect;
        int action;
    };
    std::vector<Button> buttons;

    static int glyph(unsigned char ch) { return (ch >= 32 && ch <= 126) ? ch - 32 : '?' - 32; }
    static int measure(const std::string& str) {
        int width = 0;
        for (auto ch : str) width += art::advance[glyph(ch)];
        return width;
    }

    struct Masks {
        int w = 0, h = 0;
        std::vector<uint8_t> data;
        void prepare(const uint8_t* src, int count, int sw, int sh, int dw, int dh) {
            if (w == dw && h == dh) return;
            w = dw;
            h = dh;
            data.resize(size_t(count) * w * h);
            for (int k = 0; k < count; ++k) {
                for (int y = 0; y < h; ++y) {
                    float v = std::max(0.0f, (y + 0.5f) * sh / h - 0.5f);
                    int j = int(v);
                    auto row = src + j * sw;
                    auto next = src + std::min(j + 1, sh - 1) * sw;
                    for (int x = 0; x < w; ++x) {
                        float u = std::max(0.0f, (x + 0.5f) * sw / w - 0.5f);
                        int i = int(u), right = std::min(i + 1, sw - 1);
                        float a = row[i] + (row[right] - row[i]) * (u - i);
                        float b = next[i] + (next[right] - next[i]) * (u - i);
                        data[(k * h + y) * w + x] = uint8_t(a + (b - a) * (v - j) + 0.5f);
                    }
                }
                src += sw * sh;
            }
        }
        void draw(Surface8& s, int x, int y, int index, bool inverse) const {
            auto src = data.data() + index * w * h;
            for (int j = std::max(0, -y); j < std::min(h, s.height - y); ++j) {
                for (int i = std::max(0, -x); i < std::min(w, s.width - x); ++i) {
                    int a = src[j * w + i];
                    if (a) s.pixels[(y + j) * s.width + x + i] = inverse ? a : 255 - a;
                }
            }
        }
    };
    Masks icons, letters;

    void stamp(Surface8& s, int x, int y, int i, bool inverse = false) const {
        icons.draw(s, layout.x(x) - icons.w / 2, layout.y(y) - icons.h / 2, i, inverse);
    }
    void label(Surface8& s, int x, int y, const std::string& str, bool inverse = false) const {
        labelLeft(s, x - measure(str) / 2, y, str, inverse);
    }
    void labelLeft(Surface8& s, int x, int y, const std::string& str, bool inverse = false) const {
        for (auto ch : str) {
            int i = glyph(ch);
            letters.draw(s, layout.x(x), layout.y(y - 16), i, inverse);
            x += art::advance[i];
        }
    }
    void labelRight(Surface8& s, int x, int y, const std::string& str, bool inverse = false) const {
        labelLeft(s, x - measure(str), y, str, inverse);
    }
    void fill(Surface8& s, RectI r, int color) const {
        auto b = layout.rect(r);
        s.fillRect(b.x0, b.y0, b.x1, b.y1, color);
    }
    void floatingCard(Surface8& s, RectI r) const {
        RectI sh = layout.rect({r.x0 + 5, r.y0 + 5, r.x1 + 5, r.y1 + 5});
        int rad = layout.px(18);
        if (!sh.empty()) {
            int rr = std::min({rad, sh.width() / 2, sh.height() / 2});
            for (int i = 0; i < rr; ++i) {
                int d = rr - 1 - i;
                int inset = rr - int(std::round(std::sqrt(float(rr * rr - d * d))));
                s.fillRect(sh.x0 + inset, sh.y0 + i, sh.x1 - inset, sh.y0 + i + 1, 200);
                s.fillRect(sh.x0 + inset, sh.y1 - 1 - i, sh.x1 - inset, sh.y1 - i, 200);
            }
            if (sh.y0 + rr < sh.y1 - rr)
                s.fillRect(sh.x0, sh.y0 + rr, sh.x1, sh.y1 - rr, 200);
        }
        box(s, r, false, 18);
    }
    void box(Surface8& s, RectI r, bool solid, int cornerUnits = 14) const {
        r = layout.rect(r);
        auto rounded = [&](RectI b, int radius, int color) {
            if (b.empty()) return;
            radius = std::min({radius, b.width() / 2, b.height() / 2});
            if (radius <= 0) {
                s.fillRect(b.x0, b.y0, b.x1, b.y1, color);
                return;
            }
            int r2 = radius * radius;
            for (int i = 0; i < radius; ++i) {
                int d = radius - 1 - i;
                int inset = radius - int(std::round(std::sqrt(float(r2 - d * d))));
                s.fillRect(b.x0 + inset, b.y0 + i, b.x1 - inset, b.y0 + i + 1, color);
                s.fillRect(b.x0 + inset, b.y1 - 1 - i, b.x1 - inset, b.y1 - i, color);
            }
            if (b.y0 + radius < b.y1 - radius)
                s.fillRect(b.x0, b.y0 + radius, b.x1, b.y1 - radius, color);
        };
        int rad = layout.px(cornerUnits);
        rounded(r, rad, 0);
        if (!solid)
            rounded(r.expanded(-std::max(1, layout.px(2))), std::max(0, rad - layout.px(2)), 255);
    }
    void button(Surface8& s, int x, int y, int w, int id, const std::string& txt, bool inverse = false) {
        RectI hitRect{x - w / 2, y - 40, x + w / 2, y + 40};
        buttons.push_back({hitRect, id});
        box(s, {x - w / 2 + 6, y - 32, x + w / 2 - 6, y + 32}, inverse, 14);
        label(s, x, y, txt, inverse);
    }
};

} // namespace inkcanvas
