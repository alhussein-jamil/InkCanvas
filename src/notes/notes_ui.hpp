#pragma once
#include "../ui/chrome.hpp"
#include "rasterizer.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace inkcanvas {

class Controls : public UiChrome {
public:
    enum Action {
        // Dock & core actions
        Smaller = art::Count,
        Actual,
        Larger,
        Refresh,
        New,
        Previous,
        Next,
        Export,
        Leave,
        Guide,
        Hide,
        CornerToggle,
        DismissHint,
        // Brush Studio actions (100..115)
        BrushFineliner = 100,
        BrushFountain,
        BrushPencil,
        BrushMarker,
        BrushHighlighter,
        Shade0 = 110, // 6 visual grayscale swatches (110..115)
        Shade5 = 115,
        // Paper templates (120..124)
        Paper = 120,
        // Slider & settings (130..133)
        Slider = 130,
        FingerDrawsToggle,
        WholeErase,
        BrushErase,
        // Shapes (140..145)
        ShapeLine = 140,
        ShapeArrow,
        ShapeRect,
        ShapeCircle,
        ShapeTriangle,
        ShapeAxes,
        // Insert & Place (150..159)
        AddText = 150,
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
        File = 200,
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

    struct FileRow {
        std::string name, path;
    };
    std::vector<FileRow> files;

    bool existing = false;
    bool textItem = false;
    int page = 0;

    static constexpr uint8_t kShades[6] = {0, 42, 85, 128, 170, 210};
    static constexpr int sliderRadius = 320, minWidth = 2, maxWidth = 24;
    int halfPixels = 6;
    uint8_t inkShade = 0; // Active grayscale shade from kShades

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

    // Concise tooltip descriptions shown when pressing and holding any icon
    static const char* actionTooltip(int action) {
        if (action >= Shade0 && action <= Shade5) return "Ink shade";
        if (action >= Paper && action < Paper + 5) {
            static constexpr const char* kPapers[5] = {
                "Blank paper", "Dot grid", "Square grid", "Ruled paper", "Isometric grid"
            };
            return kPapers[action - Paper];
        }
        if (action >= DeleteRow) return "Delete note";
        if (action >= RenameRow) return "Rename note";
        if (action >= Note)      return "Open note";
        switch (action) {
            case art::Pen:          return "Brushes, shades & size";
            case art::Erase:        return "Eraser modes";
            case art::Circle:       return "Shapes";
            case art::Plus:         return "Insert text, image or sticky";
            case art::Undo:         return "Undo (or 2-finger tap)";
            case art::Redo:         return "Redo (or 3-finger tap)";
            case art::Zoom:         return "Zoom & pan";
            case art::Gear:         return "Paper & settings";
            case art::Menu:         return "Notes";
            case Hide:              return "Hide toolbar";
            case CornerToggle:      return "Show toolbar";
            case BrushFineliner:    return "Pen";
            case BrushFountain:     return "Pressure brush";
            case BrushPencil:       return "Graphite pencil";
            case BrushMarker:       return "Chisel marker";
            case BrushHighlighter:  return "Highlighter";
            case WholeErase:        return "Erase whole stroke";
            case BrushErase:        return "Erase by brush";
            case ShapeLine:         return "Line";
            case ShapeArrow:        return "Arrow";
            case ShapeRect:         return "Rectangle";
            case ShapeCircle:       return "Circle";
            case ShapeTriangle:     return "Triangle";
            case ShapeAxes:         return "Coordinate axes";
            case AddText:           return "Insert text";
            case AddImage:          return "Insert image";
            case AddSticky:         return "Insert sticky note";
            case SelectItem:        return "Select & move item";
            case Smaller:           return "Zoom out";
            case Actual:            return "Reset zoom to 100%";
            case Larger:            return "Zoom in";
            case art::Fit:          return "Fit all content";
            case art::Move:         return "Pan canvas";
            case FingerDrawsToggle: return "Toggle finger drawing";
            case Guide:             return "Gesture guide";
            case Refresh:           return "Full E-Ink refresh";
            case Export:            return "Export SVG & PNG";
            case Leave:             return "Save & exit";
            case New:               return "New note";
            case Cancel:            return "Cancel";
            case Remove:            return "Delete item";
            case EditText:          return "Edit text";
            case Accept:            return "Place item";
            default:                return nullptr;
        }
    }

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
            case Panel::Brushes:     depth = 426; break;
            case Panel::Eraser:      depth = 164; break;
            case Panel::Shapes:      depth = 142; break;
            case Panel::Insert:      depth = 142; break;
            case Panel::Scale:       depth = 142; break;
            case Panel::Settings:    depth = 412; break;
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
        return layout.rect({c - 420, cardBottom - 208, c + 420, cardBottom - 12});
    }

    void draw(Surface8& s, float zoom, TemplateType paper, const std::string& name) {
        beginFrame(s.width, s.height, !hidden || !badgeHidden || !hint.empty(), 54);
        drawControls(s, zoom, paper, name);
        endFrame();
    }

    // Purely visual live S-curve stroke preview + dot-to-dot width slider (zero words)
    void drawWidthPreview(Surface8& s) const {
        int c = layout.span / 2;
        int cardBottom = -bar - 16;
        auto area = widthArea();
        s.fillRect(area.x0, area.y0, area.x1, area.y1, 255);

        // 1. Live S-curve rendered with the ACTUAL selected brush, width, and shade
        int py = cardBottom - 148;
        Stroke preview;
        preview.tool = activeBrush;
        preview.base_width = inkWidth();
        preview.gray = (activeBrush == ToolType::Highlighter) ? 195 : inkShade;
        int sx0 = layout.x(c - 320);
        int sx1 = layout.x(c + 320);
        int cy = layout.y(py);
        int amp = layout.px(22);
        constexpr int kPts = 44;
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

        // 2. Width slider with visual thin-dot (left) -> thick-dot (right) endpoints
        int sy = cardBottom - 56;
        s.fillCircle(float(layout.x(c - sliderRadius - 44)), float(layout.y(sy)), float(layout.px(6)), 80);
        s.fillCircle(float(layout.x(c + sliderRadius + 44)), float(layout.y(sy)), float(layout.px(16)), 0);
        fill(s, {c - sliderRadius, sy - 3, c + sliderRadius + 1, sy + 3}, 170);
        int thumbX = c - sliderRadius + (halfPixels - minWidth) * 2 * sliderRadius / (maxWidth - minWidth);
        fill(s, {c - sliderRadius, sy - 4, thumbX, sy + 4}, 0);
        s.fillCircle(float(layout.x(thumbX)), float(layout.y(sy)), float(layout.px(21)), 0);
        s.fillCircle(float(layout.x(thumbX)), float(layout.y(sy)), float(layout.px(9)), 255);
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

        // Object Placement floating dock (compact, purely visual icons)
        if (panel == Panel::Place || panel == Panel::Pick) {
            int c = w / 2;
            auto iconBtn = [&](int cx, int icon, int action, bool dark = false) {
                RectI vis{cx - 46, dock + 18, cx + 46, dock + 98};
                if (dark) box(s, vis, true, 16);
                stamp(s, cx, dock + 58, icon, dark);
                buttons.push_back({{cx - 56, dock + 6, cx + 56, -6}, action});
            };
            if (panel == Panel::Pick) {
                floatingCard(s, {c - 180, dock + 10, c + 180, -10});
                iconBtn(c - 90, art::Close, Cancel);
                stamp(s, c + 60, dock + 58, art::Select);
                if (!hint.empty()) drawHint(s);
                return;
            }
            int count = 2 + (existing ? 1 : 0) + (textItem ? 1 : 0);
            int half = count * 68 + 32;
            floatingCard(s, {c - half, dock + 10, c + half, -10});
            int cur = c - (count - 1) * 68;
            iconBtn(cur, art::Close, Cancel); cur += 136;
            if (existing) { iconBtn(cur, art::Trash, Remove); cur += 136; }
            if (textItem) { iconBtn(cur, art::Text, EditText); cur += 136; }
            iconBtn(cur, art::Check, Accept, true);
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

        // === Purely Visual Floating Popover Panels ===
        if (panel == Panel::Brushes) {
            int c = w / 2;
            int y0 = cardBottom - 410;
            floatingCard(s, {c - 460, y0, c + 460, cardBottom});

            // Row 1: 5 Visual Brush Icons (Fineliner, Fountain, Pencil, Marker, Highlighter) — ZERO text
            const ToolType bTypes[5] = {
                ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil,
                ToolType::Marker, ToolType::Highlighter
            };
            const int bActs[5] = {
                BrushFineliner, BrushFountain, BrushPencil, BrushMarker, BrushHighlighter
            };
            for (int i = 0; i < 5; ++i) {
                int bx = c + (i - 2) * 164;
                int by = y0 + 58;
                bool sel = (activeBrush == bTypes[i]);
                RectI tile{bx - 64, by - 42, bx + 64, by + 42};
                if (sel) box(s, tile, true, 16);
                drawBrushGlyph(s, bx, by, bTypes[i], sel);
                buttons.push_back({tile.expanded(8), bActs[i]});
            }

            // Row 2: 6 Visual Grayscale Shade Swatches — ZERO text
            fill(s, {c - 410, y0 + 114, c + 410, y0 + 116}, 215);
            int shadeY = y0 + 162;
            for (int i = 0; i < 6; ++i) {
                int sx = c - 325 + i * 130;
                uint8_t g = kShades[i];
                bool sel = (inkShade == g);
                float fx = float(layout.x(sx)), fy = float(layout.y(shadeY));
                if (sel) {
                    s.fillCircle(fx, fy, float(layout.px(35)), 0);
                    s.fillCircle(fx, fy, float(layout.px(30)), 255);
                } else {
                    s.fillCircle(fx, fy, float(layout.px(28)), 140);
                }
                s.fillCircle(fx, fy, float(layout.px(25)), g);
                buttons.push_back({{sx - 44, shadeY - 40, sx + 44, shadeY + 40}, Shade0 + i});
            }
            fill(s, {c - 410, y0 + 206, c + 410, y0 + 208}, 215);

            // Row 3 + 4: Live S-Curve Stroke Preview + Visual Width Slider
            drawWidthPreview(s);
            buttons.push_back({{c - 400, cardBottom - 102, c + 400, cardBottom - 12}, Slider});

        } else if (panel == Panel::Eraser) {
            int c = w / 2 - 260;
            floatingCard(s, {c - 178, cardBottom - 148, c + 178, cardBottom});
            auto tile = [&](int cx, int act, bool sel, bool brushMode, const char* lbl) {
                RectI r{cx - 74, cardBottom - 134, cx + 74, cardBottom - 14};
                if (sel) box(s, r, true, 16);
                drawEraserGlyph(s, cx, cardBottom - 92, brushMode, sel);
                label(s, cx, cardBottom - 36, lbl, sel);
                buttons.push_back({r.expanded(8), act});
            };
            tile(c - 84, WholeErase, !brushErase, false, "Stroke");
            tile(c + 84, BrushErase, brushErase, true, "Brush");

        } else if (panel == Panel::Shapes) {
            // Single-row 6-icon purely visual Shape Bar — ZERO words
            int c = w / 2;
            floatingCard(s, {c - 432, cardBottom - 124, c + 432, cardBottom});
            int cy = cardBottom - 62;
            const ShapeKind sks[6] = {
                ShapeKind::Line, ShapeKind::Arrow, ShapeKind::Rect,
                ShapeKind::Circle, ShapeKind::Triangle, ShapeKind::Axes
            };
            for (int i = 0; i < 6; ++i) {
                int bx = c - 340 + i * 136;
                bool sel = (tool == art::Line && activeShape == sks[i]);
                RectI tile{bx - 56, cy - 44, bx + 56, cy + 44};
                if (sel) box(s, tile, true, 16);
                drawShapeGlyph(s, bx, cy, sks[i], sel);
                buttons.push_back({tile.expanded(8), ShapeLine + i});
            }

        } else if (panel == Panel::Insert) {
            // Compact 4-icon purely visual Insert Pill — ZERO words
            int c = w / 2;
            floatingCard(s, {c - 280, cardBottom - 124, c + 280, cardBottom});
            int cy = cardBottom - 62;
            const int acts[4] = {AddText, AddImage, AddSticky, SelectItem};
            for (int i = 0; i < 4; ++i) {
                int ix = c - 195 + i * 130;
                if (i == 2) {
                    drawStickyGlyph(s, ix, cy, false);
                } else {
                    int sym = (i == 0) ? art::Text : (i == 1 ? art::Picture : art::Select);
                    stamp(s, ix, cy, sym);
                }
                buttons.push_back({{ix - 56, cardBottom - 118, ix + 56, cardBottom - 6}, acts[i]});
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
            int cy = cardBottom - 62;
            floatingCard(s, {c - 350, cardBottom - 124, c + 350, cardBottom});
            button(s, c - 266, cy, 120, Smaller, "-");
            button(s, c - 134, cy, 132, Actual, "100%");
            button(s, c - 2,   cy, 120, Larger, "+");
            {
                RectI r{c + 78, cy - 42, c + 190, cy + 42};
                stamp(s, (r.x0 + r.x1) / 2, cy, art::Fit);
                buttons.push_back({r.expanded(6), art::Fit});
            }
            {
                RectI r{c + 206, cy - 42, c + 318, cy + 42};
                if (tool == art::Move) box(s, r, true, 16);
                stamp(s, (r.x0 + r.x1) / 2, cy, art::Move, tool == art::Move);
                buttons.push_back({r.expanded(6), art::Move});
            }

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
            // Purely visual Settings card: 5 paper swatches + finger-ink switch + 4 icon actions
            int c = w / 2;
            int y0 = cardBottom - 394;
            floatingCard(s, {c - 500, y0, c + 500, cardBottom});

            // Row 1: 5 Paper pattern tiles (zero "Paper" label)
            for (int i = 0; i < 5; ++i) {
                int cx = c + (i - 2) * 184;
                RectI tile{cx - 76, y0 + 28, cx + 76, y0 + 150};
                box(s, tile, false);
                RectI inside = tile.expanded(-10);
                Camera cam;
                cam.zoom = 0.52f * layout.scale;
                s.drawTemplate(TemplateType(i), cam, layout.rect(inside));
                if (int(paper) == i) fill(s, {cx - 56, y0 + 164, cx + 56, y0 + 171}, 0);
                buttons.push_back({tile, Paper + i});
            }

            // Row 2: Crisp "Finger draw" label + capsule toggle switch
            fill(s, {c - 445, y0 + 194, c + 445, y0 + 196}, 215);
            int ty = y0 + 244;
            labelLeft(s, c - 420, ty, "Finger draw");
            {
                RectI sw{c + 308, ty - 26, c + 420, ty + 26};
                box(s, sw, fingerDraws, 26);
                int kx = fingerDraws ? (sw.x1 - 26) : (sw.x0 + 26);
                s.fillCircle(float(layout.x(kx)), float(layout.y(ty)), float(layout.px(18)), fingerDraws ? 255 : 0);
                buttons.push_back({{c - 430, ty - 42, c + 430, ty + 42}, FingerDrawsToggle});
            }

            // Row 3: 4 Icon-only actions (Help, Refresh, Export, Exit)
            fill(s, {c - 445, y0 + 292, c + 445, y0 + 294}, 215);
            int actions[] = {Guide, Refresh, Export, Leave};
            int symbols[] = {art::Help, art::Refresh, art::Save, art::Exit};
            for (int i = 0; i < 4; ++i) {
                int cx = c - 315 + i * 210;
                stamp(s, cx, y0 + 344, symbols[i]);
                buttons.push_back({{cx - 94, y0 + 298, cx + 94, cardBottom - 6}, actions[i]});
            }

        } else if (panel == Panel::ConfirmExit) {
            int c = w / 2;
            floatingCard(s, {c - 320, cardBottom - 204, c + 320, cardBottom});
            label(s, c, cardBottom - 146, "Save and exit?");
            button(s, c - 148, cardBottom - 62, 264, -1, "Cancel");
            button(s, c + 148, cardBottom - 62, 264, Leave, "Save & exit", true);
        }

        // Always render top-center notification / tooltip bubble if active (never overlaps bottom menus)
        if (!hint.empty()) drawHint(s);
    }

    void drawHint(Surface8& s) {
        drawTopBubble(s, hint, DismissHint);
    }

    // === Crisp Vector UI Glyphs (purely visual, scale cleanly with layout) ===
    void seg(Surface8& s, int x0, int y0, int x1, int y1, float rUnits, uint8_t g, bool textured = false) const {
        float r = std::max(1.0f, rUnits * layout.scale);
        s.drawCapsule(float(layout.x(x0)), float(layout.y(y0)), r,
                      float(layout.x(x1)), float(layout.y(y1)), r, g, false, nullptr, textured);
    }

    void drawBrushGlyph(Surface8& s, int cx, int cy, ToolType t, bool inv) const {
        uint8_t fg = inv ? 255 : 0;
        uint8_t mid = inv ? 175 : 155;
        if (t == ToolType::Fineliner) {
            stamp(s, cx, cy, art::Pen, inv);
        } else if (t == ToolType::Fountain) {
            stamp(s, cx, cy, art::Brush, inv);
        } else if (t == ToolType::Pencil) {
            // Classic angled wooden pencil + sharpened cone + graphite tip + grain trail
            seg(s, cx - 8, cy + 8, cx + 22, cy - 22, 6.5f, fg);
            seg(s, cx - 4, cy + 4, cx + 18, cy - 18, 2.2f, inv ? 40 : 220);
            seg(s, cx - 22, cy + 22, cx - 10, cy + 10, 3.0f, fg);
            seg(s, cx - 24, cy + 24, cx - 21, cy + 21, 1.8f, fg);
            // Tiny textured graphite wave underneath
            seg(s, cx - 24, cy + 26, cx + 16, cy + 26, 2.2f, fg, !inv);
        } else if (t == ToolType::Marker) {
            // Bold chisel-tip marker body + thick solid stroke underneath
            seg(s, cx - 6, cy + 4, cx + 20, cy - 22, 9.5f, fg);
            seg(s, cx - 18, cy + 16, cx - 8, cy + 6, 6.0f, mid);
            seg(s, cx - 26, cy + 24, cx + 18, cy + 24, 5.2f, fg);
        } else if (t == ToolType::Highlighter) {
            // Wide soft highlight band + angled highlighter chisel
            seg(s, cx - 28, cy + 20, cx + 26, cy + 20, 8.5f, mid);
            seg(s, cx - 6, cy + 6, cx + 20, cy - 20, 8.0f, fg);
            seg(s, cx - 2, cy + 2, cx + 16, cy - 16, 4.0f, inv ? 0 : 255);
            seg(s, cx - 16, cy + 16, cx - 8, cy + 8, 5.5f, fg);
        }
    }

    void drawShapeGlyph(Surface8& s, int cx, int cy, ShapeKind sk, bool inv) const {
        uint8_t fg = inv ? 255 : 0;
        const float r = 2.6f;
        switch (sk) {
            case ShapeKind::Line:
                seg(s, cx - 24, cy + 20, cx + 24, cy - 20, r, fg);
                break;
            case ShapeKind::Arrow:
                seg(s, cx - 24, cy + 20, cx + 22, cy - 18, r, fg);
                seg(s, cx + 22, cy - 18, cx + 6,  cy - 18, r, fg);
                seg(s, cx + 22, cy - 18, cx + 19, cy - 2,  r, fg);
                break;
            case ShapeKind::Rect:
                seg(s, cx - 24, cy - 18, cx + 24, cy - 18, r, fg);
                seg(s, cx + 24, cy - 18, cx + 24, cy + 18, r, fg);
                seg(s, cx + 24, cy + 18, cx - 24, cy + 18, r, fg);
                seg(s, cx - 24, cy + 18, cx - 24, cy - 18, r, fg);
                break;
            case ShapeKind::Circle: {
                constexpr int kN = 28;
                for (int i = 0; i < kN; ++i) {
                    float a0 = i * 6.2831853f / kN;
                    float a1 = (i + 1) * 6.2831853f / kN;
                    seg(s, cx + int(std::round(std::cos(a0) * 23)), cy + int(std::round(std::sin(a0) * 23)),
                           cx + int(std::round(std::cos(a1) * 23)), cy + int(std::round(std::sin(a1) * 23)), r, fg);
                }
                break;
            }
            case ShapeKind::Triangle:
                seg(s, cx, cy - 22, cx + 25, cy + 20, r, fg);
                seg(s, cx + 25, cy + 20, cx - 25, cy + 20, r, fg);
                seg(s, cx - 25, cy + 20, cx, cy - 22, r, fg);
                break;
            case ShapeKind::Axes:
                seg(s, cx - 20, cy + 20, cx - 20, cy - 22, r, fg);
                seg(s, cx - 20, cy - 22, cx - 27, cy - 12, r, fg);
                seg(s, cx - 20, cy - 22, cx - 13, cy - 12, r, fg);
                seg(s, cx - 20, cy + 20, cx + 24, cy + 20, r, fg);
                seg(s, cx + 24, cy + 20, cx + 14, cy + 13, r, fg);
                seg(s, cx + 24, cy + 20, cx + 14, cy + 27, r, fg);
                break;
        }
    }

    void drawEraserGlyph(Surface8& s, int cx, int cy, bool brushMode, bool inv) const {
        uint8_t fg = inv ? 255 : 0;
        if (!brushMode) {
            // Whole-stroke eraser: stroke line crossed out by crisp X
            seg(s, cx - 26, cy + 16, cx + 26, cy - 16, 2.4f, inv ? 180 : 140);
            seg(s, cx - 13, cy - 13, cx + 13, cy + 13, 3.0f, fg);
            seg(s, cx + 13, cy - 13, cx - 13, cy + 13, 3.0f, fg);
        } else {
            // Brush/pixel eraser: circular eraser nib ring + dot
            constexpr int kN = 24;
            for (int i = 0; i < kN; ++i) {
                float a0 = i * 6.2831853f / kN;
                float a1 = (i + 1) * 6.2831853f / kN;
                seg(s, cx + int(std::round(std::cos(a0) * 20)), cy + int(std::round(std::sin(a0) * 20)),
                       cx + int(std::round(std::cos(a1) * 20)), cy + int(std::round(std::sin(a1) * 20)), 2.5f, fg);
            }
            s.fillCircle(float(layout.x(cx)), float(layout.y(cy)), float(layout.px(6)), fg);
        }
    }

    void drawStickyGlyph(Surface8& s, int cx, int cy, bool inv) const {
        uint8_t fg = inv ? 255 : 0;
        const float r = 2.4f;
        // Square card with folded bottom-right dog-ear + 2 subtle note lines
        seg(s, cx - 22, cy - 22, cx + 22, cy - 22, r, fg);
        seg(s, cx - 22, cy - 22, cx - 22, cy + 22, r, fg);
        seg(s, cx - 22, cy + 22, cx + 8,  cy + 22, r, fg);
        seg(s, cx + 22, cy - 22, cx + 22, cy + 8,  r, fg);
        seg(s, cx + 8,  cy + 22, cx + 22, cy + 8,  r, fg);
        seg(s, cx + 8,  cy + 22, cx + 8,  cy + 8,  r, fg);
        seg(s, cx + 8,  cy + 8,  cx + 22, cy + 8,  r, fg);
        seg(s, cx - 13, cy - 8,  cx + 12, cy - 8,  1.8f, fg);
        seg(s, cx - 13, cy + 2,  cx + 2,  cy + 2,  1.8f, fg);
    }
};

} // namespace inkcanvas
