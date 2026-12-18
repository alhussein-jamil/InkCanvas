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
        // Toolbar actions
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
        // Brushes and shades
        BrushFineliner = 100,
        BrushFountain,
        BrushPencil,
        BrushMarker,
        BrushHighlighter,
        Shade0 = 110,
        Shade5 = 115,
        // Paper templates
        Paper = 120,
        // Width and settings
        Slider = 130,
        FingerDrawsToggle,
        WholeErase,
        BrushErase,
        // Shapes
        ShapeLine = 140,
        ShapeArrow,
        ShapeRect,
        ShapeCircle,
        ShapeTriangle,
        ShapeAxes,
        // Insert and place items
        AddText = 150,
        AddImage,
        SelectItem,
        ImagePrev,
        ImageNext,
        EditText,
        Accept,
        Cancel,
        Remove,
        LassoDup,
        LassoDelete,
        LassoDone,
        ClearCanvas,
        // Notebook pages and layers
        DocumentPagePrev = 170,
        DocumentPageNext,
        DocumentAddPage,
        DocumentAddLayer,
        DocumentToggleLayerVisible,
        DocumentToggleLayerLocked,
        DocumentOpen,
        DocumentLayerPrev,
        DocumentLayerNext,
        // Leave room between action ranges for rows from long lists.
        File = 200,
        Note = 1000,
        RenameRow = 1 << 24,
        DeleteRow = 2 << 24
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
        Place,
        Lasso,
        Document
    };

    Panel panel = Panel::None;
    size_t pageNumber = 1, pageCount = 1, layerNumber = 1, layerCount = 1;
    bool layerVisible = true, layerLocked = false;

    struct NoteRow {
        std::string id, title, meta;
        std::shared_ptr<Surface8> thumb;
    };
    std::vector<NoteRow> notes;
    std::string confirmDeleteId;

    struct FileRow {
        std::string name, path;
    };
    std::vector<FileRow> files;

    bool existing = false;
    bool textItem = false;
    bool canUndo = false;
    bool canRedo = false;
    bool showWhisper = false;
    bool confirmClear = false;
    int page = 0;

    static constexpr uint8_t kShades[6] = {0, 42, 85, 128, 170, 210};
    static constexpr int sliderRadius = 320, minWidth = 2, maxWidth = 24;
    int halfPixels = 6;
    uint8_t inkShade = 0;

    ToolType activeBrush = ToolType::Fineliner;
    ShapeKind activeShape = ShapeKind::Line;
    bool brushErase = false;
    bool fingerDraws = false; // Two-finger gestures work either way.

    int tool = art::Pen;
    bool hidden = true;
    bool badgeHidden = false;
    std::string hint;

    // The tool button sits on either side edge; badgeY is its center as a fraction of the height.
    // The toolbar opens as a column on the same edge, clear of the reader's top and bottom swipes.
    bool badgeLeft = false;
    float badgeY = 0.86f;
    bool badgeDragging = false;
    Vec2 badgeDragPos;

    static constexpr int pageSize = 5;
    static constexpr int notesPageSize = 6; // 3 by 2 thumbnail grid
    static constexpr int sideW = 104, sideGap = 14, sidePad = 14, dividerGap = 18;
    static constexpr int edgeReserve = 150; // Keep chrome out of the system swipe zones.
    static constexpr int badgeSize = 82, badgePad = 22;
    static constexpr int kDockCount = 11;

    int widthAt(float x) const {
        float center = float(panelLayout(Panel::Brushes).x(layout.span / 2));
        float fraction = std::clamp(0.5f + (x - center) / (2.0f * sliderRadius * layout.scale), 0.0f, 1.0f);
        return minWidth + int(std::lround((maxWidth - minWidth) * fraction));
    }
    float inkWidth() const { return halfPixels * 0.5f; }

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
            case art::Pen:          return "Brushes, shades and width";
            case art::Erase:        return "Choose an eraser";
            case art::Circle:       return "Shapes";
            case art::Plus:         return "Add text or an image";
            case art::Undo:         return "Undo (tap with two fingers)";
            case art::Redo:         return "Redo (tap with three fingers)";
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
            case WholeErase:        return "Erase whole strokes";
            case BrushErase:        return "Erase with a brush";
            case ShapeLine:         return "Line";
            case ShapeArrow:        return "Arrow";
            case ShapeRect:         return "Rectangle";
            case ShapeCircle:       return "Circle";
            case ShapeTriangle:     return "Triangle";
            case ShapeAxes:         return "Coordinate axes";
            case AddText:           return "Insert text";
            case AddImage:          return "Insert image";
            case SelectItem:        return "Select and move items";
            case Smaller:           return "Zoom out";
            case Actual:            return "Reset zoom to 100%";
            case Larger:            return "Zoom in";
            case art::Fit:          return "Fit all content";
            case art::Move:         return "Pan canvas";
            case FingerDrawsToggle: return "Toggle finger drawing";
            case Guide:             return "Gesture guide";
            case Refresh:           return "Refresh the screen";
            case Export:            return "Export PDF, SVG and PNG";
            case Leave:             return "Save and exit";
            case New:               return "New note";
            case Cancel:            return "Cancel";
            case Remove:            return "Delete item";
            case EditText:          return "Edit text";
            case Accept:            return "Place item";
            case LassoDup:          return "Duplicate selection";
            case LassoDelete:       return "Delete selection";
            case LassoDone:         return "Done";
            case ClearCanvas:       return "Clear canvas";
            case DocumentPagePrev:  return "Previous page";
            case DocumentPageNext:  return "Next page";
            case DocumentAddPage:   return "Add page";
            case DocumentAddLayer:  return "Add layer";
            case DocumentToggleLayerVisible: return "Toggle active layer visibility";
            case DocumentToggleLayerLocked: return "Toggle active layer lock";
            case DocumentLayerPrev: return "Previous layer";
            case DocumentLayerNext: return "Next layer";
            case DocumentOpen:      return "Pages and layers";
            default:                return nullptr;
        }
    }

    static bool columnPanel(Panel p) { return p == Panel::Lasso || p == Panel::Pick || p == Panel::Place; }

    int columnCount(Panel p) const {
        if (p == Panel::Lasso) return 3;
        if (p == Panel::Pick) return 2;
        if (p == Panel::Place) return 2 + (existing ? 1 : 0) + (textItem ? 1 : 0);
        return kDockCount;
    }

    int dockUnit() const {
        int room = int(layout.height / layout.scale) - 2 * edgeReserve - 2 * sidePad - 3 * dividerGap;
        return std::clamp(room / kDockCount, 72, 108);
    }

    int columnLength(Panel p) const {
        return 2 * sidePad + columnCount(p) * dockUnit() + (columnPanel(p) ? 0 : 3 * dividerGap);
    }

    // Screen rect of the toolbar card for panel p, without its shadow.
    RectI columnCard(Panel p) const {
        int w = layout.px(sideW), h = layout.px(columnLength(p)), gap = layout.px(sideGap);
        int x0 = badgeLeft ? gap : layout.width - gap - w;
        int y0 = (layout.height - h) / 2;
        return {x0, y0, x0 + w, y0 + h};
    }

    RectI dockRect(Panel p) const {
        if (hidden) return {};
        return columnCard(p).expanded(layout.px(sideGap)).clipped(layout.width, layout.height);
    }
    RectI dockRect() const { return dockRect(panel); }

    struct Extent {
        int half = 0, depth = 0;
    };

    // Virtual half-width and height of each floating panel card.
    Extent panelExtent(Panel p) const {
        switch (p) {
            case Panel::Brushes:     return {460, 410};
            case Panel::Eraser:      return {266, 148};
            case Panel::Shapes:      return {432, 124};
            case Panel::Insert:      return {154, 124};
            case Panel::Scale:       return {350, 124};
            case Panel::Settings:    return {500, 396};
            case Panel::Menu:        return {486, notesDepth()};
            case Panel::Images:      return {500, imagesDepth()};
            case Panel::ConfirmExit: return {320, 204};
            case Panel::Document:    return {470, 302};
            default:                 return {};
        }
    }

    // Panels sit beside the toolbar, centered in the free area and on the screen's middle.
    UiLayout panelLayout(Panel p) const {
        RectI col = columnCard(Panel::None);
        int gap = layout.px(24);
        int x0 = badgeLeft ? col.x1 + gap : 0;
        int x1 = badgeLeft ? layout.width : col.x0 - gap;
        int bottom = (layout.height + layout.px(panelExtent(p).depth)) / 2;
        return layout.anchored(layout.span / 2, 0, (x0 + x1) / 2, bottom);
    }

    RectI panelRect(Panel p) const {
        Extent e = panelExtent(p);
        if (hidden || e.depth == 0) return {};
        int c = layout.span / 2;
        return panelLayout(p).rect({c - e.half, -e.depth, c + e.half, 0})
            .expanded(layout.px(12)).clipped(layout.width, layout.height);
    }

    // Everything the UI covers for panel p: the toolbar and panel, or the tool button.
    RectI chromeRect(Panel p) const {
        if (hidden) return badgeHidden ? RectI{} : badgeRect().expanded(14).clipped(layout.width, layout.height);
        RectI r = dockRect(p);
        r.include(panelRect(p));
        return r;
    }

    bool overChrome(const RectI& r) const {
        if (!hint.empty() && !r.empty() && r.y0 < hintBandHeight()) return true;
        RectI c = chromeRect(panel);
        return !r.empty() && !c.empty() && r.x0 < c.x1 && c.x0 < r.x1 && r.y0 < c.y1 && c.y0 < r.y1;
    }

    int badgeMinY() const { return layout.px(edgeReserve + badgeSize / 2); }
    int badgeMaxY() const { return layout.height - badgeMinY(); }

    RectI badgeRect() const {
        int sz = layout.px(badgeSize), pad = layout.px(badgePad);
        int cx = badgeDragging ? int(badgeDragPos.x)
                               : (badgeLeft ? pad + sz / 2 : layout.width - pad - sz + sz / 2);
        int cy = badgeDragging ? int(badgeDragPos.y) : int(std::lround(badgeY * layout.height));
        cx = std::clamp(cx, pad + sz / 2, std::max(pad + sz / 2, layout.width - pad - sz + sz / 2));
        cy = std::clamp(cy, badgeMinY(), std::max(badgeMinY(), badgeMaxY()));
        return {cx - sz / 2, cy - sz / 2, cx - sz / 2 + sz, cy - sz / 2 + sz};
    }

    // Snap a dragged badge to the nearer side edge.
    void dropBadge() {
        if (!badgeDragging) return;
        RectI r = badgeRect();
        badgeDragging = false;
        badgeLeft = (r.x0 + r.x1) < layout.width;
        badgeY = float(r.y0 + r.y1) * 0.5f / float(std::max(1, layout.height));
    }

    static int listDepth(size_t count, int header, int row) {
        return header + row * std::clamp(int(count), 1, pageSize) + (count > pageSize ? 104 : 0);
    }
    int notesDepth() const {
        int visible = std::clamp(int(notes.size()) - page * notesPageSize, 1, notesPageSize);
        int rows = (visible + 2) / 3;
        return 134 + rows * 316 + (int(notes.size()) > notesPageSize ? 92 : 16);
    }
    int imagesDepth() const { return listDepth(files.size(), 176, 104); }

    RectI widthArea() const {
        int c = layout.span / 2;
        return panelLayout(Panel::Brushes).rect({c - 420, -208, c + 420, -12});
    }

    void draw(Surface8& s, float zoom, TemplateType paper, const std::string& name) {
        beginFrame(s.width, s.height, !hidden || !badgeHidden || !hint.empty() || showWhisper, 54);
        if (showWhisper && hint.empty()) drawWhisper(s);
        if (hidden) {
            if (!badgeHidden) drawBadge(s);
        } else {
            drawColumn(s, zoom);
            drawPanel(s, paper, name);
        }
        if (!hint.empty()) drawHint(s);
    }

    RectI miniMapRect() const {
        return layout.topRect({layout.span - 168, 28, layout.span - 24, 256}).expanded(8);
    }

    void drawMiniMap(Surface8& s, const RectF& content, const Camera& camera) const {
        const auto view = camera.visibleWorld(s.width, s.height);
        RectI mr = layout.topRect({layout.span - 164, 32, layout.span - 28, 208});
        if (mr.empty()) return;
        s.fillRect(mr.x0, mr.y0, mr.x1, mr.y1, 255);
        s.strokeRect(mr.x0, mr.y0, mr.x1, mr.y1, std::max(1, layout.px(2)), 60);

        const auto percent = std::to_string(int(std::round(camera.zoom * 100))) + "%";
        s.fillRect(mr.x0, mr.y1, mr.x1, layout.topY(252), 0);
        int xLabel = layout.span - 96 - measure(percent) / 2;
        for (char ch : percent) {
            const int i = glyph(ch);
            letters.draw(s, layout.x(xLabel), layout.topY(214), i, true);
            xLabel += art::advance[i];
        }

        RectF world = view;
        if (!content.empty()) world.include(content);
        float padW = std::max(100.0f, world.width() * 0.12f);
        float padH = std::max(100.0f, world.height() * 0.12f);
        world.x0 -= padW; world.x1 += padW;
        world.y0 -= padH; world.y1 += padH;

        RectI inner = mr.expanded(-std::max(4, layout.px(8)));
        float sx = float(inner.width()) / std::max(1.0f, world.width());
        float sy = float(inner.height()) / std::max(1.0f, world.height());
        float sc = std::min(sx, sy);
        float ox = inner.x0 + (inner.width() - world.width() * sc) * 0.5f;
        float oy = inner.y0 + (inner.height() - world.height() * sc) * 0.5f;

        auto mapRect = [&](const RectF& r) -> RectI {
            return RectI{
                int(std::lround(ox + (r.x0 - world.x0) * sc)),
                int(std::lround(oy + (r.y0 - world.y0) * sc)),
                int(std::lround(ox + (r.x1 - world.x0) * sc)),
                int(std::lround(oy + (r.y1 - world.y0) * sc))
            }.clipped(inner.x1, inner.y1);
        };
        if (!content.empty()) {
            RectI cr = mapRect(content);
            if (!cr.empty()) s.fillRect(cr.x0, cr.y0, cr.x1, cr.y1, 205);
        }
        RectI vr = mapRect(view);
        if (inner.width() < 4 || inner.height() < 4) return;
        int x = std::clamp(vr.x0, inner.x0, inner.x1 - 4);
        int y = std::clamp(vr.y0, inner.y0, inner.y1 - 4);
        s.strokeRect(x, y, std::max(x + 4, vr.x1), std::max(y + 4, vr.y1),
                     std::max(1, layout.px(2)), 0);
    }

    void drawWidthPreview(Surface8& s) {
        auto scope = withLayout(panelLayout(Panel::Brushes));
        int c = layout.span / 2;
        const int cardBottom = 0;
        auto area = widthArea();
        s.fillRect(area.x0, area.y0, area.x1, area.y1, 255);

        // Use the canvas brush so the preview matches the next stroke.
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
        rasterizeStrokeBounded(s, preview, idCam, &area);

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
    void drawWhisper(Surface8& s) {
        std::string msg = "Pan or pinch with two fingers; tap with two to undo. Tap the tool button for tools.";
        int cx = layout.span / 2 - measure(msg) / 2;
        for (auto ch : msg) {
            int i = glyph(ch);
            letters.draw(s, layout.x(cx), layout.y(-64), i, false, true);
            cx += art::advance[i];
        }
    }

    // The collapsed toolbar: one button drawn in its own badgeSize square.
    void drawBadge(Surface8& s) {
        RectI br = badgeRect();
        auto scope = withLayout(layout.anchored(0, 0, br.x0, br.y0));
        RectI vb{0, 0, badgeSize, badgeSize};
        // A dark button shows the hold took and the button now follows the finger.
        if (badgeDragging) box(s, vb, true, 18);
        else floatingCard(s, vb);
        int bc = badgeSize / 2;
        if (tool == art::Erase) stamp(s, bc, bc, art::Erase, badgeDragging);
        else if (tool == art::Line) drawShapeGlyph(s, bc, bc, activeShape, badgeDragging);
        else if (tool == art::Move) stamp(s, bc, bc, art::Move, badgeDragging);
        else drawBrushGlyph(s, bc, bc, activeBrush, badgeDragging);
        addHit(vb.expanded(12), CornerToggle);
    }

    void drawColumn(Surface8& s, float zoom) {
        // Each toolbar layout is a column of slots on the chosen side.
        const int unit = dockUnit();
        const int mid = sideW / 2;
        RectI card = columnCard(panel);
        auto scope = withLayout(layout.anchored(0, 0, card.x0, card.y0));
        floatingCard(s, {0, 0, sideW, columnLength(panel)});
        int slotY = sidePad;
        auto slot = [&](int action, bool dark, auto drawFn) {
            int cy = slotY + unit / 2;
            int half = std::min(38, unit / 2 - 4);
            if (dark) box(s, {mid - 42, cy - half, mid + 42, cy + half}, true, 16);
            drawFn(mid, cy, dark);
            if (action >= 0) addHit({-sideGap, slotY, sideW + sideGap, slotY + unit}, action);
            slotY += unit;
        };
        auto iconSlot = [&](int icon, int action, bool dark = false) {
            slot(action, dark, [&](int cx, int cy, bool inv) { stamp(s, cx, cy, icon, inv); });
        };

        // Keep lasso actions close while the selection is active.
        if (panel == Panel::Lasso) {
            slot(LassoDup, false, [&](int cx, int cy, bool inv) {
                uint8_t fg = inv ? 255 : 0;
                seg(s, cx - 18, cy - 16, cx + 8,  cy - 16, 2.2f, fg);
                seg(s, cx - 18, cy - 16, cx - 18, cy + 10, 2.2f, fg);
                seg(s, cx - 18, cy + 10, cx - 6,  cy + 10, 2.2f, fg);
                seg(s, cx + 8,  cy - 16, cx + 8,  cy - 6,  2.2f, fg);
                seg(s, cx - 6,  cy - 4,  cx + 18, cy - 4,  2.4f, fg);
                seg(s, cx + 18, cy - 4,  cx + 18, cy + 18, 2.4f, fg);
                seg(s, cx + 18, cy + 18, cx - 6,  cy + 18, 2.4f, fg);
                seg(s, cx - 6,  cy + 18, cx - 6,  cy - 4,  2.4f, fg);
            });
            iconSlot(art::Trash, LassoDelete);
            iconSlot(art::Check, LassoDone, true);
            return;
        }

        if (panel == Panel::Pick) {
            iconSlot(art::Close, Cancel);
            iconSlot(art::Select, -1);
            return;
        }

        if (panel == Panel::Place) {
            iconSlot(art::Close, Cancel);
            if (existing) iconSlot(art::Trash, Remove);
            if (textItem) iconSlot(art::Text, EditText);
            iconSlot(art::Check, Accept, true);
            return;
        }

        constexpr int dockIcons[kDockCount] = {
            art::Pen,
            art::Erase,
            art::Circle, // Shape picker
            art::Select,
            art::Plus,
            art::Undo,
            art::Redo,
            art::Zoom,
            art::Gear,
            art::Menu, // Notes
            art::Down  // Collapse; drawn as an arrow toward the tool button
        };
        for (int i = 0; i < kDockCount; ++i) {
            if (i == 5 || i == 7 || i == 10) {
                fill(s, {mid - 24, slotY + dividerGap / 2 - 1, mid + 24, slotY + dividerGap / 2 + 1}, 195);
                slotY += dividerGap;
            }
            int icon = dockIcons[i];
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
            int act = (icon == art::Down) ? int(Hide) : (icon == art::Select ? int(SelectItem) : icon);
            slot(act, selected, [&](int cx, int cy, bool inv) {
                if (icon == art::Zoom) {
                    label(s, cx, cy, std::to_string(int(std::round(zoom * 100))) + "%", inv);
                } else if (icon == art::Pen && !open) {
                    drawBrushGlyph(s, cx, cy, activeBrush, inv);
                } else if (icon == art::Down) {
                    drawArrowToBadge(s, cx, cy, inv);
                } else {
                    int drawIcon = icon;
                    if (icon == art::Circle && activeShape == ShapeKind::Line) drawIcon = art::Line;
                    bool dim = (icon == art::Undo && !canUndo) || (icon == art::Redo && !canRedo);
                    stamp(s, cx, cy, open ? art::Close : drawIcon, inv, dim);
                }
            });
        }
    }

    // An arrow from the collapse slot to where the toolbar folds away: the tool button.
    void drawArrowToBadge(Surface8& s, int cx, int cy, bool inv) {
        RectI b = badgeRect();
        float dx = float(b.x0 + b.x1) * 0.5f - float(layout.x(cx));
        float dy = float(b.y0 + b.y1) * 0.5f - float(layout.y(cy));
        float len = std::hypot(dx, dy);
        if (len < 1.0f) { dx = 0; dy = 1; len = 1; }
        dx /= len;
        dy /= len;
        auto at = [&](float along, float across) {
            return std::pair<int, int>{cx + int(std::lround(dx * along - dy * across)),
                                       cy + int(std::lround(dy * along + dx * across))};
        };
        uint8_t fg = inv ? 255 : 0;
        auto [tx, ty] = at(18, 0);
        auto [bx, by] = at(-18, 0);
        auto [lx, ly] = at(4, -14);
        auto [rx, ry] = at(4, 14);
        seg(s, bx, by, tx, ty, 2.6f, fg);
        seg(s, lx, ly, tx, ty, 2.6f, fg);
        seg(s, rx, ry, tx, ty, 2.6f, fg);
    }

    void drawPanel(Surface8& s, TemplateType paper, const std::string& name) {
        if (!panelExtent(panel).depth) return;
        // Panels are drawn upward from virtual y = 0 at their bottom edge.
        auto scope = withLayout(panelLayout(panel));
        const int w = layout.span;
        const int cardBottom = 0;

        // ############################################
        // ##  What's in the toolbar?                ##
        // ############################################
        if (panel == Panel::Brushes) {
            int c = w / 2;
            int y0 = cardBottom - 410;
            floatingCard(s, {c - 460, y0, c + 460, cardBottom});

            const ToolType bTypes[5] = {
                ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil,
                ToolType::Marker, ToolType::Highlighter
            };
            const int bActs[5] = {
                BrushFineliner, BrushFountain, BrushPencil, BrushMarker, BrushHighlighter
            };
            int by = y0 + 58;
            for (int i = 0; i < 5; ++i) {
                int bx = c + (i - 2) * 164;
                bool sel = (activeBrush == bTypes[i]);
                RectI tile{bx - 64, by - 42, bx + 64, by + 42};
                if (sel) box(s, tile, true, 16);
                drawBrushGlyph(s, bx, by, bTypes[i], sel);
                addHit(tile.expanded(8), bActs[i]);
            }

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
                addHit({sx - 44, shadeY - 40, sx + 44, shadeY + 40}, Shade0 + i);
            }
            fill(s, {c - 410, y0 + 206, c + 410, y0 + 208}, 215);

            drawWidthPreview(s);
            addHit({c - 400, cardBottom - 102, c + 400, cardBottom - 12}, Slider);

        } else if (panel == Panel::Eraser) {
            int c = w / 2;
            floatingCard(s, {c - 266, cardBottom - 148, c + 266, cardBottom});
            auto tile = [&](int cx, int act, bool sel, bool brushMode, const char* lbl) {
                RectI r{cx - 72, cardBottom - 134, cx + 72, cardBottom - 14};
                if (sel) box(s, r, true, 16);
                drawEraserGlyph(s, cx, cardBottom - 92, brushMode, sel);
                label(s, cx, cardBottom - 36, lbl, sel);
                addHit(r.expanded(6), act);
            };
            tile(c - 176, WholeErase, !brushErase, false, "Stroke");
            tile(c - 16,  BrushErase, brushErase, true, "Brush");
            fill(s, {c + 76, cardBottom - 122, c + 78, cardBottom - 26}, 205);
            {
                int cx = c + 170;
                RectI r{cx - 74, cardBottom - 134, cx + 74, cardBottom - 14};
                if (confirmClear) {
                    box(s, r, true, 16);
                    label(s, cx, cardBottom - 74, "Clear?", true);
                } else {
                    drawStopClearGlyph(s, cx, cardBottom - 92);
                    label(s, cx, cardBottom - 36, "Clear");
                }
                addHit(r.expanded(8), ClearCanvas);
            }

        } else if (panel == Panel::Shapes) {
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
                addHit(tile.expanded(8), ShapeLine + i);
            }

        } else if (panel == Panel::Document) {
            int c = w / 2;
            floatingCard(s, {c - 470, cardBottom - 302, c + 470, cardBottom});
            auto row = [&](int y, const std::string& title, size_t index, size_t count,
                           int prev, int next, int add) {
                button(s, c - 384, y, 120, prev, "<");
                label(s, c - 134, y, title + " " + std::to_string(index) + " / " + std::to_string(count));
                button(s, c + 108, y, 120, next, ">");
                button(s, c + 312, y, 258, add, "Add " + title);
            };
            row(cardBottom - 248, "Page", pageNumber, pageCount,
                DocumentPagePrev, DocumentPageNext, DocumentAddPage);
            row(cardBottom - 152, "Layer", layerNumber, layerCount,
                DocumentLayerPrev, DocumentLayerNext, DocumentAddLayer);
            button(s, c - 222, cardBottom - 56, 430, DocumentToggleLayerVisible,
                   layerVisible ? "Hide layer" : "Show layer", !layerVisible);
            button(s, c + 222, cardBottom - 56, 430, DocumentToggleLayerLocked,
                   layerLocked ? "Unlock layer" : "Lock layer", layerLocked);

        } else if (panel == Panel::Insert) {
            int c = w / 2;
            floatingCard(s, {c - 154, cardBottom - 124, c + 154, cardBottom});
            int cy = cardBottom - 62;
            stamp(s, c - 72, cy, art::Text);
            addHit({c - 140, cardBottom - 118, c - 4, cardBottom - 6}, AddText);
            stamp(s, c + 72, cy, art::Picture);
            addHit({c + 4, cardBottom - 118, c + 140, cardBottom - 6}, AddImage);

        } else if (panel == Panel::Images) {
            int c = w / 2, y = cardBottom - imagesDepth();
            floatingCard(s, {c - 500, y, c + 500, cardBottom});
            label(s, c, y + 52, "Images");
            label(s, c, y + 104, "PNG, JPG, BMP, PDF, INKC or INDB");
            if (files.empty()) label(s, c, y + 196, "No images found");
            for (int i = 0; i < pageSize; ++i) {
                int index = page * pageSize + i;
                if (index >= int(files.size())) break;
                auto fname = files[index].name;
                int cy = y + 196 + i * 104;
                if (nativeText && fname.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 /._-") != std::string::npos) {
                    addLabel({c - 415, cy - 30, c + 415, cy + 30}, fname);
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
                addHit(r.expanded(6), art::Fit);
            }
            {
                RectI r{c + 206, cy - 42, c + 318, cy + 42};
                if (tool == art::Move) box(s, r, true, 16);
                stamp(s, (r.x0 + r.x1) / 2, cy, art::Move, tool == art::Move);
                addHit(r.expanded(6), art::Move);
            }

        } else if (panel == Panel::Menu) {
            int c = w / 2;
            const int halfW = 486;
            const int left = c - halfW, right = c + halfW;
            const int y0 = cardBottom - notesDepth();
            floatingCard(s, {left, y0, right, cardBottom});

            std::string heading = "Notes (" + std::to_string(notes.size()) + ")";
            labelLeft(s, left + 40, y0 + 58, heading);
            {
                RectI nb{right - 216, y0 + 24, right - 36, y0 + 92};
                box(s, nb, true, 16);
                label(s, (nb.x0 + nb.x1) / 2, (nb.y0 + nb.y1) / 2, "+ New", true);
                addHit(nb.expanded(8), New);
            }
            fill(s, {left + 32, y0 + 114, right - 32, y0 + 116}, 205);

            const int cardW = 286, cardH = 296, gapX = 24, gapY = 20;
            const int gridLeft = c - (cardW * 3 + gapX * 2) / 2;
            const int gridTop = y0 + 132;
            for (int i = 0; i < notesPageSize; ++i) {
                int index = page * notesPageSize + i;
                if (index >= int(notes.size())) break;
                const auto& row = notes[index];
                bool isActive = (row.id == name);
                bool confirming = (!confirmDeleteId.empty() && confirmDeleteId == row.id);
                int col = i % 3, rIdx = i / 3;
                int x0 = gridLeft + col * (cardW + gapX);
                int yCard = gridTop + rIdx * (cardH + gapY);
                RectI card{x0, yCard, x0 + cardW, yCard + cardH};

                // The double border marks the open note.
                box(s, card, false, 14);
                if (isActive) {
                    box(s, card.expanded(-3), false, 12);
                }

                RectI thumbBox{x0 + 14, yCard + 14, x0 + cardW - 14, yCard + 216};
                if (row.thumb && !row.thumb->pixels.empty()) {
                    blitThumb(s, *row.thumb, thumbBox);
                } else {
                    Camera cam;
                    cam.zoom = 0.35f * layout.scale;
                    s.drawTemplate(TemplateType::DotGrid, cam, layout.rect(thumbBox));
                }
                fill(s, {x0 + 14, yCard + 216, x0 + cardW - 14, yCard + 218}, 220);

                addHit({x0, yCard, x0 + cardW, yCard + 220}, Note + index);

                int fy = yCard + 256;
                if (confirming) {
                    RectI cf{x0 + 24, fy - 28, x0 + cardW - 24, fy + 28};
                    box(s, cf, true, 12);
                    label(s, (cf.x0 + cf.x1) / 2, fy, "Delete?", true);
                    addHit(cf.expanded(6), DeleteRow + index);
                } else {
                    bool canDel = (notes.size() > 1);
                    int actLeft = canDel ? (x0 + cardW - 118) : (x0 + cardW - 64);
                    int maxTitleW = actLeft - (x0 + 16);
                    std::string t = row.title;
                    if (nativeText && std::any_of(t.begin(), t.end(), [](unsigned char ch) { return ch >= 128; })) {
                        addLabel({x0 + 14, fy - 24, actLeft, fy + 24}, t);
                        t.clear();
                    } else if (measure(t) > maxTitleW) {
                        while (!t.empty() && measure(t) > std::max(40, maxTitleW - 32)) t.pop_back();
                        t += "...";
                    }
                    if (!t.empty()) labelLeft(s, x0 + 16, fy, t);

                    int renX = canDel ? (x0 + cardW - 86) : (x0 + cardW - 36);
                    stamp(s, renX, fy, art::Pen, false);
                    addHit({renX - 28, yCard + 222, renX + 28, yCard + cardH}, RenameRow + index);
                    if (canDel) {
                        int delX = x0 + cardW - 32;
                        stamp(s, delX, fy, art::Trash, false);
                        addHit({delX - 28, yCard + 222, delX + 28, yCard + cardH}, DeleteRow + index);
                    }
                }
            }

            if (int(notes.size()) > notesPageSize) {
                fill(s, {left + 32, cardBottom - 92, right - 32, cardBottom - 90}, 215);
                if (page > 0) button(s, left + 136, cardBottom - 46, 180, Previous, "< Prev");
                if ((page + 1) * notesPageSize < int(notes.size())) button(s, right - 136, cardBottom - 46, 180, Next, "Next >");
                int pages = (int(notes.size()) + notesPageSize - 1) / notesPageSize;
                label(s, c, cardBottom - 46, std::to_string(page + 1) + " / " + std::to_string(pages));
            }

        } else if (panel == Panel::Settings) {
            int c = w / 2;
            int y0 = cardBottom - panelExtent(Panel::Settings).depth;
            floatingCard(s, {c - 500, y0, c + 500, cardBottom});

            for (int i = 0; i < 5; ++i) {
                int cx = c + (i - 2) * 184;
                RectI tile{cx - 76, y0 + 28, cx + 76, y0 + 150};
                box(s, tile, false);
                RectI inside = tile.expanded(-10);
                Camera cam;
                cam.zoom = 0.52f * layout.scale;
                s.drawTemplate(TemplateType(i), cam, layout.rect(inside));
                if (int(paper) == i) fill(s, {cx - 56, y0 + 164, cx + 56, y0 + 171}, 0);
                addHit(tile, Paper + i);
            }

            fill(s, {c - 445, y0 + 194, c + 445, y0 + 196}, 215);
            int ty = y0 + 244;
            labelLeft(s, c - 420, ty, "Finger drawing");
            {
                RectI sw{c + 308, ty - 26, c + 420, ty + 26};
                box(s, sw, fingerDraws, 26);
                int kx = fingerDraws ? (sw.x1 - 26) : (sw.x0 + 26);
                s.fillCircle(float(layout.x(kx)), float(layout.y(ty)), float(layout.px(18)), fingerDraws ? 255 : 0);
                addHit({c - 430, ty - 42, c + 430, ty + 42}, FingerDrawsToggle);
            }

            fill(s, {c - 445, y0 + 292, c + 445, y0 + 294}, 215);
            int actions[] = {Guide, Refresh, Export, DocumentOpen, Leave};
            int symbols[] = {art::Help, art::Refresh, art::Save, art::Menu, art::Exit};
            for (int i = 0; i < 5; ++i) {
                int cx = c - 420 + i * 210;
                stamp(s, cx, y0 + 344, symbols[i]);
                addHit({cx - 94, y0 + 298, cx + 94, cardBottom - 6}, actions[i]);
            }

        } else if (panel == Panel::ConfirmExit) {
            int c = w / 2;
            floatingCard(s, {c - 320, cardBottom - 204, c + 320, cardBottom});
            label(s, c, cardBottom - 146, "Save and exit?");
            button(s, c - 148, cardBottom - 62, 264, -1, "Cancel");
            button(s, c + 148, cardBottom - 62, 264, Leave, "Save and exit", true);
        }
    }

    void drawHint(Surface8& s) {
        drawTopBubble(s, hint, DismissHint);
    }

    // ############################################
    // ##  Tiny ink drawings                     ##
    // ############################################
    void seg(Surface8& s, int x0, int y0, int x1, int y1, float rUnits, uint8_t g, bool textured = false) const {
        float r = std::max(1.0f, rUnits * layout.scale);
        s.drawCapsule(float(layout.x(x0)), float(layout.y(y0)), r,
                      float(layout.x(x1)), float(layout.y(y1)), r, g, false, nullptr, textured);
    }

    void drawBrushGlyph(Surface8& s, int cx, int cy, ToolType t, bool inv) const {
        uint8_t fg = inv ? 255 : 0;
        uint8_t bg = inv ? 0 : 255;
        uint8_t mid = inv ? 165 : 175;
        const float lw = 2.4f;
        if (t == ToolType::Fineliner) {
            stamp(s, cx, cy, art::Pen, inv);
        } else if (t == ToolType::Fountain) {
            stamp(s, cx, cy, art::Brush, inv);
        } else if (t == ToolType::Pencil) {
            // Eraser and ferrule at one end, sharpened wood and graphite at the other.
            seg(s, cx - 14, cy + 2,  cx + 10, cy - 22, lw, fg);
            seg(s, cx - 2,  cy + 14, cx + 22, cy - 10, lw, fg);
            seg(s, cx + 10, cy - 22, cx + 22, cy - 10, lw, fg);
            seg(s, cx + 4,  cy - 16, cx + 16, cy - 4,  lw, fg);
            seg(s, cx + 1,  cy - 13, cx + 13, cy - 1,  1.6f, fg);
            seg(s, cx - 8,  cy + 8,  cx + 7,  cy - 7,  1.5f, fg);
            seg(s, cx - 14, cy + 2,  cx - 22, cy + 22, lw, fg);
            seg(s, cx - 2,  cy + 14, cx - 22, cy + 22, lw, fg);
            seg(s, cx - 14, cy + 2,  cx - 2,  cy + 14, 1.6f, fg);
            seg(s, cx - 18, cy + 16, cx - 22, cy + 22, 3.0f, fg);
            seg(s, cx - 16, cy + 18, cx - 22, cy + 22, 3.0f, fg);
        } else if (t == ToolType::Marker) {
            // The broad nib and ink dash set the marker apart from the pen.
            seg(s, cx - 12, cy - 24, cx + 12, cy - 24, lw, fg);
            seg(s, cx - 12, cy - 24, cx - 12, cy + 4,  lw, fg);
            seg(s, cx + 12, cy - 24, cx + 12, cy + 4,  lw, fg);
            seg(s, cx - 12, cy + 4,  cx + 12, cy + 4,  lw, fg);
            seg(s, cx - 11, cy - 14, cx + 11, cy - 14, 1.8f, fg);
            seg(s, cx - 8,  cy + 4,  cx - 6,  cy + 13, lw, fg);
            seg(s, cx + 8,  cy + 4,  cx + 6,  cy + 13, lw, fg);
            seg(s, cx - 6,  cy + 13, cx + 6,  cy + 13, lw, fg);
            seg(s, cx - 5,  cy + 15, cx + 5,  cy + 21, 3.8f, fg);
            seg(s, cx - 5,  cy + 21, cx + 5,  cy + 15, 3.8f, fg);
            seg(s, cx - 22, cy + 26, cx + 22, cy + 26, 3.4f, fg);
        } else if (t == ToolType::Highlighter) {
            // Draw the pale highlight behind the chisel tip.
            seg(s, cx - 26, cy + 21, cx + 26, cy + 21, 6.5f, mid);
            seg(s, cx - 10, cy - 4,  cx + 12, cy - 24, lw, fg);
            seg(s, cx + 4,  cy + 10, cx + 24, cy - 10, lw, fg);
            seg(s, cx + 12, cy - 24, cx + 24, cy - 10, lw, fg);
            seg(s, cx - 10, cy - 4,  cx + 4,  cy + 10, lw, fg);
            seg(s, cx - 10, cy - 4,  cx - 21, cy + 12, lw, fg);
            seg(s, cx + 4,  cy + 10, cx - 11, cy + 20, lw, fg);
            seg(s, cx - 21, cy + 12, cx - 11, cy + 20, 3.2f, fg);
            (void)bg;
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
            // Cross out a stroke for whole-stroke erase.
            seg(s, cx - 26, cy + 16, cx + 26, cy - 16, 2.4f, inv ? 180 : 140);
            seg(s, cx - 13, cy - 13, cx + 13, cy + 13, 3.0f, fg);
            seg(s, cx + 13, cy - 13, cx - 13, cy + 13, 3.0f, fg);
        } else {
            // Show the nib's footprint for brush erase.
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

    void drawStopClearGlyph(Surface8& s, int cx, int cy) const {
        constexpr int kN = 28;
        const float r = 2.8f;
        for (int i = 0; i < kN; ++i) {
            float a0 = i * 6.2831853f / kN;
            float a1 = (i + 1) * 6.2831853f / kN;
            seg(s, cx + int(std::round(std::cos(a0) * 23)), cy + int(std::round(std::sin(a0) * 23)),
                   cx + int(std::round(std::cos(a1) * 23)), cy + int(std::round(std::sin(a1) * 23)), r, 0);
        }
        seg(s, cx - 16, cy - 16, cx + 16, cy + 16, r, 0);
    }
};

} // namespace inkcanvas
