#pragma once
#include "../ui/chrome.hpp"
#include "rasterizer.hpp"
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>
#include <unordered_set>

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
        PressureCurve,
        TiltResponse,
        PredictPen,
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
        RotateInk,
        SearchNotes,
        ApplyWidth, CancelClear, JumpLayer,
        // Notebook pages and layers
        DocumentPagePrev = 170,
        DocumentPageNext,
        DocumentAddPage,
        DocumentAddLayer,
        DocumentOpen,
        DocumentLayerPrev,
        DocumentLayerNext,
        // Leave room between action ranges for rows from long lists.
        WelcomeDone = 180, Preferences, ShowGuide, ThemePaper, ThemeInk,
        ZoomLock, Back, AsSVG, AsPNG, WriteExport, ExitHome,
        File = 200,
        SortNotes = 210, JumpPage, ConfirmDelete,
        NewFolder = 215, ExitFolder, RenameFolder, MoveSelected, DeleteSelected,
        ConfirmDeleteKeepNotes, ConfirmDeleteWithNotes, MoveToRoot, FolderPrev, FolderNext,
        ContinueNote = 230, SearchScope, ShowTrash, RestoreNote, PurgeNote, ConfirmPurge,
        AsNotebook, AsPDF, PDFRange, RetrySave, RescueCopy,
        JumpDocument, RenamePage, RemovePage, RestorePage, ConfirmRemove,
        GridPage,
        PresetA = 255, PresetB, StoreA, StoreB, LayersTab, RenameLayer,
        LayerRow, LayerEye = LayerRow + 3, LayerLock = LayerEye + 3,
        FolderCard = 300,
        FolderPickRow = 800,
        Note = 1000,
        RenameRow = 1 << 24,
        DeleteRow = 1 << 25, MoreRow = 1 << 26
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

    enum class Screen { Library, Welcome, Settings, Delete, Format, Confirm, MoveFolder, Actions, Trash, Purge, Working, SaveError };
    Screen screen = Screen::Library;
    bool inkTheme = false;
    bool zoomLocked = false;
    int format = AsSVG;
    std::string exportName;
    size_t pdfFirst = 1, pdfLast = 1;
    Surface8 exportPreview;
    bool importing = false;
    Panel panel = Panel::None;
    size_t pageNumber = 1, pageCount = 1, layerNumber = 1, layerCount = 1;

    struct FolderRow {
        std::string name;
        size_t count = 0;
    };

    struct NoteRow {
        std::string id, title, folder;
        std::shared_ptr<Surface8> thumb;
    };
    std::vector<NoteRow> notes;
    std::vector<FolderRow> folderCards;
    std::vector<std::string> pickerFolders;
    std::string currentFolder;
    std::string resumeId, resumeTitle, trashTitle;
    bool globalSearch = false;
    size_t menuIndex = 0, trashIndex = 0, trashCount = 0;
    uint64_t trashBytes = 0;
    bool selecting = false;
    bool selectingFolders = false;
    std::unordered_set<std::string> selectedIds;

    struct FileRow {
        std::string name, path;
    };
    std::vector<FileRow> files;

    bool existing = false;
    bool textItem = false;
    bool canUndo = false;
    bool canRedo = false;
    bool confirmClear = false;
    int page = 0;
    std::string pageTitle;
    bool showLayers = false;
    size_t layerStart = 0;
    struct LayerRowInfo { std::string name; bool visible, locked; };
    std::vector<LayerRowInfo> layerRows;
    bool confirmRemoval = false, canRestorePage = false;
    size_t gridStart = 0;
    struct PageTile {
        std::string name;
        Surface8 image;
        uint32_t pageId = 0;
        uint64_t revision = 0;
    };
    std::vector<PageTile> tiles;
    struct Preset { ToolType brush; int width, shade; };
    Preset presets[2]{{ToolType::Fineliner, 6, 0}, {ToolType::Pencil, 8, 85}};

    static constexpr uint8_t kShades[6] = {0, 42, 85, 128, 170, 210};
    static constexpr int sliderRadius = 320, minWidth = 2, maxWidth = 24;
    int halfPixels = 6;
    uint8_t inkShade = 0;

    ToolType activeBrush = ToolType::Fineliner;
    ShapeKind activeShape = ShapeKind::Line;
    bool brushErase = false;
    int pressureCurve = 0;
    bool useTilt = false;
    bool predictPen = false;
    bool fingerDraws = false; // Two-finger gestures work either way.

    int tool = art::Pen;
    bool hidden = true;
    bool badgeHidden = false;
    std::string hint;
    std::string search;
    size_t librarySize = 0;
    bool alphabetic = false;
    std::string deletingNote;
    bool deletingFolders = false;
    size_t deletingFolderNoteCount = 0;
    bool canDeleteFolderContents = true;
    int folderPage = 0;
    static constexpr int folderPageSize = 6;

    int folderPageCount() const {
        return (int(folderCards.size()) + folderPageSize - 1) / folderPageSize;
    }

    int pageCountForScreen() const {
        if (panel == Panel::Images) return (int(files.size()) + pageSize - 1) / pageSize;
        if (screen == Screen::MoveFolder) return (int(pickerFolders.size()) + pageSize - 1) / pageSize;
        if (screen == Screen::Library) return (int(notes.size()) + notesPageSize - 1) / notesPageSize;
        return (int(files.size()) + pageSize - 1) / pageSize;
    }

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
    static constexpr int kDockCount = 14;

    int widthAt(float x) const {
        float center = float(panelLayout(Panel::Brushes).x(layout.span / 2));
        float fraction = std::clamp(0.5f + (x - center) / (2.0f * sliderRadius * layout.scale), 0.0f, 1.0f);
        return minWidth + int(std::lround((maxWidth - minWidth) * fraction));
    }
    float inkWidth() const { return halfPixels * 0.5f; }

    static const char* actionTooltip(int action) {
        if (action >= LayerEye && action < LayerEye + 3) return "Toggle layer visibility";
        if (action >= LayerLock && action < LayerLock + 3) return "Toggle layer lock";
        if (action >= Shade0 && action <= Shade5) return "Ink shade";
        if (action >= Paper && action < Paper + 5) {
            static constexpr const char* kPapers[5] = {
                "Blank paper", "Dot grid", "Square grid", "Ruled paper", "Isometric grid"
            };
            return kPapers[action - Paper];
        }
        if (action >= MoreRow) return "Note actions";
        if (action >= DeleteRow) return "Delete note";
        if (action >= RenameRow) return "Rename note";
        if (action >= Note)      return "Open note";
        if (action >= FolderPickRow && action < Note) return "Move here";
        if (action >= FolderCard && action < FolderPickRow) return "Open folder";
        switch (action) {
            case art::Pen:          return "Brushes, shades and width";
            case art::Erase:        return "Choose an eraser";
            case art::Circle:       return "Shapes";
            case art::Plus:         return "Add text or an image";
            case art::Undo:         return "Undo (tap with two fingers)";
            case art::Redo:         return "Redo (tap with three fingers)";
            case art::Zoom:         return "Zoom & pan";
            case art::Gear:         return "Paper & settings";
            case art::Menu:         return "Home";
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
            case ZoomLock:          return "Lock pinch zoom";
            case Smaller:           return "Zoom out";
            case Actual:            return "Reset zoom to 100%";
            case Larger:            return "Zoom in";
            case art::Fit:          return "Fit all content";
            case art::Move:         return "Pan canvas";
            case FingerDrawsToggle: return "Toggle finger drawing";
            case Guide:             return "Gesture guide";
            case Refresh:           return "Refresh the screen";
            case Export:            return "Export a copy";
            case Leave:             return "Save and exit";
            case New:               return "New note";
            case NewFolder:         return "New folder";
            case ExitFolder:        return "All notes";
            case RenameFolder:      return "Rename folder";
            case MoveSelected:      return "Move to folder";
            case DeleteSelected:    return "Delete";
            case MoveToRoot:        return "Move to Home";
            case FolderPrev:        return "Previous folders";
            case FolderNext:        return "Next folders";
            case SortNotes:         return "Sort notes";
            case SearchNotes:       return "Search notes";
            case Preferences:       return "Settings";
            case ExitHome:          return "Exit";
            case Cancel:            return "Cancel";
            case Remove:            return "Delete item";
            case EditText:          return "Edit text";
            case Accept:            return "Place item";
            case ApplyWidth:        return "Apply current pen width";
            case RotateInk:         return "Rotate ink 90 degrees";
            case LassoDup:          return "Duplicate selection";
            case LassoDelete:       return "Delete selection";
            case LassoDone:         return "Done";
            case ClearCanvas:       return "Clear active layer";
            case DocumentPagePrev:  return "Previous page";
            case DocumentPageNext:  return "Next page";
            case DocumentAddPage:   return "Add page";
            case DocumentAddLayer:  return "Add layer";
            case DocumentLayerPrev: return "Previous layer";
            case DocumentLayerNext: return "Next layer";
            case LayersTab: return "Switch between pages and layers";
            case StoreA: return "Save this brush as pen A";
            case StoreB: return "Save this brush as pen B";
            case RenamePage: return "Rename page";
            case RenameLayer: return "Rename layer";
            case JumpLayer: return "Go to layer number";
            case JumpDocument: return "Go to page number";
            case RestorePage: return "Restore removed page";
            case RemovePage: return "Remove page";
            case ContinueNote: return "Resume last note";
            case PresetA: return "Use pen A";
            case PresetB: return "Use pen B";
            case DocumentOpen:      return "Pages and layers";
            default:                return nullptr;
        }
    }

    static bool columnPanel(Panel p) { return p == Panel::Lasso || p == Panel::Pick || p == Panel::Place; }

    int columnCount(Panel p) const {
        if (p == Panel::Lasso) return 5;
        if (p == Panel::Pick) return 2;
        if (p == Panel::Place) return 2 + (existing ? 1 : 0) + (textItem ? 1 : 0);
        return kDockCount;
    }

    int dockUnit() const {
        int room = int(layout.height / layout.scale) - 2 * edgeReserve - 2 * sidePad - 3 * dividerGap;
        return std::clamp(room / kDockCount, 56, 108);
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
            case Panel::Eraser:      return {240, 124};
            case Panel::Shapes:      return {432, 124};
            case Panel::Insert:      return {154, 124};
            case Panel::Scale:       return {406, 124};
            case Panel::Settings:    return {500, 490};
            case Panel::Images:      return {500, imagesDepth()};
            case Panel::ConfirmExit: return {320, 204};
            case Panel::Document:    return {500, 700};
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
        if (p == Panel::Menu) return {0, 0, layout.width, layout.height};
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
    int imagesDepth() const { return listDepth(files.size(), 176, 104); }

    RectI widthArea() const {
        int c = layout.span / 2;
        return panelLayout(Panel::Brushes).rect({c - 420, -208, c + 420, -12});
    }

    void draw(Surface8& s, float zoom, TemplateType paper, const std::string& name) {
        beginFrame(s.width, s.height, panel != Panel::Menu && (!hidden || !badgeHidden || !hint.empty()), 54);
        if (panel == Panel::Menu) {
            drawHome(s, name);
            if (!hint.empty()) drawHint(s);
            return;
        }
        if (hidden) {
            if (!badgeHidden) drawBadge(s);
        } else {
            drawColumn(s, zoom);
            drawPanel(s, paper);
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
            slot(ApplyWidth, false, [&](int x, int y, bool) {
                for (int i = -1; i <= 1; ++i)
                    seg(s, x - 18, y + 13*i, x + 18, y + 13*i, 3.f + 1.5f*i, 0);
            });
            iconSlot(art::Refresh, RotateInk);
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
            PresetA, PresetB, DocumentOpen,
            art::Gear,
            art::Menu, // Home
            art::Down  // Collapse; drawn as an arrow toward the tool button
        };
        for (int i = 0; i < kDockCount; ++i) {
            if (i == 5 || i == 7 || i == 13) {
                fill(s, {mid - 24, slotY + dividerGap / 2 - 1, mid + 24, slotY + dividerGap / 2 + 1}, 195);
                slotY += dividerGap;
            }
            int icon = dockIcons[i];
            bool open = (icon == art::Pen && panel == Panel::Brushes) ||
                        (icon == art::Erase && panel == Panel::Eraser) ||
                        (icon == art::Circle && panel == Panel::Shapes) ||
                        (icon == art::Plus && (panel == Panel::Insert || panel == Panel::Images)) ||
                        (icon == art::Zoom && panel == Panel::Scale) ||
                        (icon == DocumentOpen && panel == Panel::Document) ||
                        (icon == art::Gear && panel == Panel::Settings);
            bool selected = (icon == art::Pen && tool == art::Pen) ||
                            (icon == art::Erase && tool == art::Erase) ||
                            (icon == art::Circle && tool == art::Line) ||
                            (icon == art::Zoom && tool == art::Move) ||
                            open;
            int act = (icon == art::Down) ? int(Hide) : (icon == art::Select ? int(SelectItem) : icon);
            slot(act, selected, [&](int cx, int cy, bool inv) {
                if (icon == DocumentOpen) {
                    stamp(s, cx, cy, art::Menu, inv);
                } else if (icon == PresetA || icon == PresetB) {
                    stamp(s, cx, cy, icon == PresetA ? art::BookmarkA : art::BookmarkB, inv);
                } else if (icon == art::Menu) {
                    stamp(s, cx, cy, art::Home, inv);
                } else if (icon == art::Zoom) {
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

    MaskAtlas headings;

    static int headingWidth(const std::string& text) {
        int w = 0;
        for (unsigned char ch : text) w += (art::advance[glyph(ch)] * 7 + 2) / 4;
        return w;
    }

    void heading(Surface8& s, int x, int y, const std::string& text) {
        headings.prepare(art::masks + art::Count * 48 * 48, 95, 32, 38, layout.px(56), layout.px(67));
        for (auto ch : text) {
            int i = glyph(ch);
            headings.draw(s, layout.x(x), layout.y(y - 28), i, inkTheme);
            x += (art::advance[i] * 7 + 2) / 4;
        }
    }

    void wordmark(Surface8& s, int x, int y) {
        // A looping pen stroke draws the mark at the same scale as the heading.
        int color = inkTheme ? 255 : 0;
        for (int i = 0; i < 80; ++i) {
            auto point = [&](int n) {
                float t = n / 80.f;
                return Vec2{x + 125*t + 23*std::sin(t*12.56f), y + 25*std::cos(t*12.56f) - 25*t};
            };
            auto a = point(i), b = point(i+1);
            seg(s, a.x, a.y, b.x, b.y, 1.5f + 4*std::sin(i*.039f), color);
        }
    }

    // Square targets stay fixed when the action is inactive or unavailable.
    void iconTarget(Surface8& s, int x, int y, int action, bool active, bool dark = false) {
        if (active) fillRoundedRect(s, layout.rect({x-36,y-36,x+36,y+36}), layout.px(16), dark ? 255 : 0);
        if (action >= 0) addHit({x-44, y-44, x+44, y+44}, action);
    }

    void actionIcon(Surface8& s, int x, int y, int action, int glyph, bool active = false,
                    bool enabled = true, bool dark = false) {
        iconTarget(s, x, y, enabled ? action : -1, active, dark);
        stamp(s, x, y, glyph, active != dark, !enabled);
    }

    void homeIcon(Surface8& s, int x, int y, int id, int icon, bool active = false, bool enabled = true) {
        actionIcon(s, x, y, id, icon, active, enabled, inkTheme);
    }

    void drawFolderGlyph(Surface8& s, int cx, int cy, int hw, int hh, uint8_t fg, float lw = 2.2f) const {
        const int x0 = cx - hw, x1 = cx + hw;
        const int y0 = cy - hh, y1 = cy + hh;
        const int tabH = std::max(4, hh / 3);
        const int tabW = std::max(6, (hw * 4) / 5);
        const int slant = std::max(2, tabH / 2);
        seg(s, x0, y0, x0 + tabW, y0, lw, fg);
        seg(s, x0 + tabW, y0, x0 + tabW + slant, y0 + tabH, lw, fg);
        seg(s, x0 + tabW + slant, y0 + tabH, x1, y0 + tabH, lw, fg);
        seg(s, x1, y0 + tabH, x1, y1, lw, fg);
        seg(s, x1, y1, x0, y1, lw, fg);
        seg(s, x0, y1, x0, y0, lw, fg);
    }

    void drawCheckbox(Surface8& s, int cx, int cy, bool checked, uint8_t fg, uint8_t bg, int half = 14) const {
        RectI r = layout.rect({cx - half, cy - half, cx + half, cy + half});
        int rad = layout.px(6);
        fillRoundedRect(s, r, rad, fg);
        if (!checked) {
            int border = std::max(1, layout.px(2));
            fillRoundedRect(s, r.expanded(-border), std::max(0, rad - border), bg);
        } else {
            seg(s, cx - 7, cy + 1, cx - 2, cy + 6, 2.7f, bg);
            seg(s, cx - 2, cy + 6, cx + 8, cy - 6, 2.7f, bg);
        }
    }

    static bool hasNonAscii(const std::string& text) {
        return std::any_of(text.begin(), text.end(), [](unsigned char ch) { return ch >= 128; });
    }

    void fittedLabel(Surface8& s, int left, int right, int y, const std::string& value,
                     bool inverse = false, bool centered = false) {
        if (nativeText && hasNonAscii(value)) {
            addLabel({left, y - 26, right, y + 26}, value, inverse);
            return;
        }
        int width = right - left;
        if (width <= 0) return;
        if (measure(value) <= width) {
            labelLeft(s, centered ? (left + right - measure(value)) / 2 : left, y, value, inverse);
            return;
        }
        // Keep the extension or the distinguishing end of a long title.
        size_t tail = value.size();
        int remaining = width - measure("...");
        while (tail && value.size() - tail < 6 && remaining > width / 2)
            remaining -= art::advance[glyph(value[--tail])];
        size_t prefix = 0;
        while (prefix < tail && (remaining -= art::advance[glyph(value[prefix])]) >= 0) ++prefix;
        auto shortened = value.substr(0, prefix) + "..." + value.substr(tail);
        labelLeft(s, centered ? (left+right-measure(shortened))/2 : left, y, shortened, inverse);
    }

    void field(Surface8& s, int x, int y, int width, int action, const std::string& value) {
        button(s, x, y, width, action, "");
        fittedLabel(s, x - width / 2 + 24, x + width / 2 - 24, y, value, false, true);
    }

    void pageControls(Surface8& s, int y) {
        int count = pageCountForScreen();
        if (count < 2) return;
        homeIcon(s, 474, y, Previous, art::Previous, false, page > 0);
        homeIcon(s, 866, y, Next, art::Next, false, page + 1 < count);
        addHit({526,y-44,814,y+44}, JumpPage);
        label(s, 670, y, std::to_string(page + 1) + " / " + std::to_string(count), inkTheme);
    }

    void drawHeaderTitle(Surface8& s, int x, int maxRight, int y, const std::string& value) {
        if ((!nativeText || !hasNonAscii(value)) && headingWidth(value) <= maxRight - x) {
            heading(s, x, y, value);
        } else {
            fittedLabel(s, x, maxRight, y, value, inkTheme, false);
        }
    }

    void drawHome(Surface8& s, const std::string& name) {
        auto home = layout;
        home.scale = std::min(s.width / 1340.f, s.height / 1340.f);
        home.span = 1340;
        home = home.anchored(670, 0, s.width / 2, 0);
        auto scope = withLayout(home);
        prepareGlyphs(54);

        const int vh = int(std::floor(s.height / home.scale));
        const int c = 670, left = 72, right = 1268, top = 80;
        const uint8_t bg = inkTheme ? 24 : 255;
        const uint8_t fg = inkTheme ? 255 : 0;
        const uint8_t cardBg = inkTheme ? 40 : 255;
        const uint8_t ruleShade = inkTheme ? 165 : 190;
        const uint8_t subRuleShade = inkTheme ? 96 : 215;

        s.clear(bg);

        auto text = [&](int y, const std::string& str) { label(s, c, y, str, inkTheme); };
        auto title = [&](int y, const std::string& str) {
            heading(s, c - headingWidth(str) / 2, y, str);
        };
        auto choice = [&](int y, int id, const std::string& caption, bool active = false) {
            button(s, c, y, 860, id, caption, active, inkTheme);
            if (active) stamp(s, 300, y, id == WriteExport || id == WelcomeDone ? art::Pen : art::Check, true);
        };
        auto headerBack = [&](int id, bool isClose) {
            homeIcon(s, left+36, top, id, isClose ? art::Close : art::Previous);
        };
        auto menuRow = [&](int y, int id, int glyph, const std::string& caption, bool selected = false) {
            if (selected) fillRoundedRect(s, layout.rect({c-430,y-44,c+430,y+44}),
                                          layout.px(16), inkTheme ? 54 : 235);
            stamp(s, c-372, y, glyph, inkTheme);
            fittedLabel(s, c-300, c+300, y, caption, inkTheme, true);
            if (selected) stamp(s, c+372, y, art::Check, inkTheme);
            addHit({c-430,y-44,c+430,y+44}, id);
        };
        // Collection size changes availability, never the positions of actions.
        auto libraryTools = [&](bool folder) {
            homeIcon(s, 744, top, New, art::Plus, true);
            homeIcon(s, 840, top, folder ? RenameFolder : NewFolder, folder ? art::Pen : art::AddFolder);
            homeIcon(s, 936, top, SortNotes, art::Sort, alphabetic, notes.size() > 1);
            homeIcon(s, 1032, top, SearchNotes, search.empty() ? art::Search : art::Close,
                     false, librarySize || !search.empty());
            homeIcon(s, 1128, top, Preferences, art::Gear);
            homeIcon(s, 1224, top, ExitHome, art::Exit);
        };

        // Top header bar
        if (screen == Screen::Library && selecting) {
            headerBack(Back, true);
            std::string selTitle = std::to_string(selectedIds.size()) + " selected";
            homeIcon(s, 1224, top, DeleteSelected, art::Trash, false,
                     selectingFolders || selectedIds.size() < librarySize);
            if (selectingFolders) homeIcon(s, 1128, top, RenameFolder, art::Pen, false, selectedIds.size() == 1);
            else homeIcon(s, 1128, top, MoveSelected, art::MoveFolder);
            drawHeaderTitle(s, left + 96, 1056, top, selTitle);
        } else if (screen == Screen::Library && !currentFolder.empty()) {
            headerBack(ExitFolder, false);
            libraryTools(true);
            drawHeaderTitle(s, left + 96, 676, top, currentFolder);
        } else if (screen == Screen::MoveFolder) {
            headerBack(Back, true);
            std::string moveTitle = selectedIds.size() == 1
                ? std::string("Move note")
                : ("Move " + std::to_string(selectedIds.size()) + " notes");
            drawHeaderTitle(s, left + 96, right - 24, top, moveTitle);
        } else {
            wordmark(s, left, top + 6);
            heading(s, left + 150, top, "InkCanvas");
            if (screen == Screen::Library) {
                libraryTools(false);
            } else if (screen != Screen::Welcome && screen != Screen::Delete) {
                homeIcon(s, 1224, top, Back, art::Close);
            }
        }

        // Hairline header rule
        fill(s, {left, top + 56, right, top + 58}, ruleShade);

        switch (screen) {
        case Screen::Welcome:
            title(top + 140, "Quick guide");
            for (int i = 0; i < 3; ++i) {
                int y = top + 240 + i * 100;
                static constexpr int icon[] = {art::Pen, art::Move, art::Save};
                static constexpr const char* tips[] = {
                    "Draw with the pen.",
                    "Pan with two fingers. Pinch to zoom.",
                    "Notes save automatically."
                };
                stamp(s, 274, y, icon[i], inkTheme);
                labelLeft(s, 344, y, tips[i], inkTheme);
            }
            choice(top + 576, WelcomeDone, "My notes", true);
            return;
        case Screen::Settings:
            title(top + 140, "Home theme");
            menuRow(top + 240, ThemePaper, art::Page, "Paper", !inkTheme);
            menuRow(top + 344, ThemeInk, art::Pen, "Ink", inkTheme);
            fill(s, {c - 430, top + 430, c + 430, top + 432}, subRuleShade);
            menuRow(top + 506, ShowGuide, art::Help, "Quick guide");
            menuRow(top + 610, ShowTrash, art::Trash, "Recently deleted");
            return;
        case Screen::Actions:
            if (menuIndex < notes.size()) {
                fittedLabel(s, left, right, top + 140, notes[menuIndex].title, inkTheme, true);
                menuRow(top+268, RenameRow+menuIndex, art::Pen, "Rename");
                menuRow(top+372, MoveSelected, art::MoveFolder, "Move to folder");
                if (librarySize > 1) menuRow(top+476, DeleteRow+menuIndex, art::Trash, "Move to trash");
            }
            return;
        case Screen::Trash:
        case Screen::Purge:
            title(top + 130, screen == Screen::Trash ? "Recently deleted" : "Delete permanently?");
            if (!trashCount) {
                text(top + 244, "Trash is empty.");
                return;
            }
            fittedLabel(s, left, right, top + 226, trashTitle, inkTheme, true);
            text(top + 294, std::to_string((trashBytes + 1023)/1024) + " KiB");
            if (screen == Screen::Purge) {
                choice(top + 404, Back, "Cancel");
                choice(top + 508, ConfirmPurge, "Delete permanently");
            } else {
                choice(top + 404, RestoreNote, "Restore", true);
                choice(top + 508, PurgeNote, "Delete permanently");
                text(top + 626, std::to_string(trashIndex+1) + " / " + std::to_string(trashCount));
                homeIcon(s, c-196, top+626, Previous, art::Previous, false, trashIndex > 0);
                homeIcon(s, c+196, top+626, Next, art::Next, false, trashIndex+1 < trashCount);
            }
            return;
        case Screen::Working:
            title(top + 180, importing ? "Opening image..." : "Exporting...");
            choice(top + 310, Back, "Cancel");
            return;
        case Screen::SaveError:
            title(top + 140, "Changes not saved");
            text(top + 230, "Check free space and storage access.");
            choice(top + 348, RetrySave, "Retry", true);
            choice(top + 452, RescueCopy, "Save an editable copy");
            choice(top + 556, Back, "Keep editing");
            return;
        case Screen::Format:
            title(top + 140, "Export");
            choice(top + 250, AsSVG, "SVG     Current page");
            choice(top + 354, AsPNG, "PNG     Visible area");
            choice(top + 458, AsNotebook, "INDB     Editable notebook");
            choice(top + 562, AsPDF, "PDF     Choose pages");
            return;
        case Screen::Confirm:
            title(top + 140, "Export to InkCanvas");
            fittedLabel(s, 150, 1190, top + 230, exportName, inkTheme, true);
            if (format == AsPDF) {
                blitThumb(s, exportPreview, {c-90, top+274, c+90, top+514});
                text(top+558, "Fit visible content on each page");
                choice(top+656, PDFRange, "Pages " + std::to_string(pdfFirst) + " to " + std::to_string(pdfLast));
                choice(top+758, WriteExport, "Export", true);
            } else choice(top + 340, WriteExport, "Export", true);
            return;
        case Screen::MoveFolder: {
            bool showMoveToRoot = !currentFolder.empty();
            if (!showMoveToRoot) {
                for (const auto& row : notes) {
                    if (!row.folder.empty() && selectedIds.count(row.id)) {
                        showMoveToRoot = true;
                        break;
                    }
                }
            }
            int actionY = top + 122;
            homeIcon(s, c-(showMoveToRoot ? 68 : 0), actionY, NewFolder, art::AddFolder);
            if (showMoveToRoot) homeIcon(s, c+68, actionY, MoveToRoot, art::Home);
            fill(s, {left, top + 186, right, top + 188}, subRuleShade);
            if (pickerFolders.empty()) {
                text(top + 280, "No other folders");
                return;
            }
            int rowStart = top + 250;
            for (int i = 0; i < pageSize; ++i) {
                int idx = page * pageSize + i;
                if (idx >= int(pickerFolders.size())) break;
                int ry = rowStart + i * 96;
                button(s, c, ry, 860, FolderPickRow + i, "", false, inkTheme);
                drawFolderGlyph(s, c - 388, ry, 16, 12, 0, 2.0f);
                fittedLabel(s, c - 352, c + 402, ry, pickerFolders[idx], false, false);
            }
            pageControls(s, vh - 86);
            return;
        }
        case Screen::Delete:
            if (deletingFolders) {
                int subY = top + 230;
                int btnBase = top + 340;
                if (selectedIds.size() == 1) {
                    const std::string& fname = *selectedIds.begin();
                    std::string fullTitle = "Delete \"" + fname + "\"?";
                    if ((!nativeText || !hasNonAscii(fname)) && headingWidth(fullTitle) <= 1120) {
                        title(top + 140, fullTitle);
                    } else {
                        title(top + 140, "Delete folder?");
                        fittedLabel(s, 130, 1210, top + 206, fname, inkTheme, true);
                        subY = top + 258;
                        btnBase = top + 360;
                    }
                } else {
                    title(top + 140, "Delete " + std::to_string(selectedIds.size()) + " folders?");
                }
                if (deletingFolderNoteCount > 0) {
                    text(subY, std::to_string(deletingFolderNoteCount) +
                               (deletingFolderNoteCount == 1 ? " note inside." : " notes inside."));
                    button(s, c, btnBase, 620, ConfirmDeleteKeepNotes, "Keep notes (move to Home)", true, inkTheme);
                    if (canDeleteFolderContents) {
                        button(s, c, btnBase + 108, 620, ConfirmDeleteWithNotes, "Trash notes and delete folder", false, inkTheme);
                        button(s, c, btnBase + 216, 620, Back, "Cancel", false, inkTheme);
                    } else {
                        text(btnBase + 108, "At least one note must remain.");
                        button(s, c, btnBase + 188, 620, Back, "Cancel", false, inkTheme);
                    }
                } else {
                    text(top + 224, selectedIds.size() == 1 ? "Empty folder." : "Empty folders.");
                    button(s, 450, top + 336, 380, Back, "Cancel", false, inkTheme);
                    button(s, 890, top + 336, 380, ConfirmDeleteKeepNotes, "Delete", true, inkTheme);
                }
                return;
            }
            if (selecting && !selectedIds.empty()) {
                title(top + 140, "Delete " + std::to_string(selectedIds.size()) +
                                 (selectedIds.size() == 1 ? " note?" : " notes?"));
                text(top + 230, "Restore from Settings > Recently deleted.");
                button(s, 450, top + 342, 380, Back, "Cancel", false, inkTheme);
                button(s, 890, top + 342, 380, ConfirmDelete, "Move to trash", true, inkTheme);
                return;
            }
            title(top + 140, "Move this note to trash?");
            if (!deletingNote.empty()) {
                for (const auto& note : notes) {
                    if (note.id != deletingNote) continue;
                    fittedLabel(s, 130, 1210, top + 224, note.title, inkTheme, true);
                    break;
                }
            }
            text(top + 296, "Restore from Settings > Recently deleted.");
            button(s, 450, top + 408, 380, Back, "Cancel", false, inkTheme);
            button(s, 890, top + 408, 380, ConfirmDelete, "Move to trash", true, inkTheme);
            return;
        case Screen::Library:
            break;
        }

        // Library body
        const bool showFolders = currentFolder.empty() && search.empty() && !folderCards.empty();
        if (!librarySize && notes.empty() && !showFolders) {
            drawEmptyLibrary(s, c, vh);
            return;
        }

        int curY = top + 84;
        if (!selecting && currentFolder.empty() && search.empty() && !resumeId.empty()) {
            int y = curY + 28;
            fillRoundedRect(s, layout.rect({left, y-42, right, y+42}), layout.px(16), inkTheme ? 54 : 235);
            stamp(s, left+48, y, art::Recent, inkTheme);
            fittedLabel(s, left+102, right-92, y, resumeTitle, inkTheme, false);
            stamp(s, right-44, y, art::Next, inkTheme);
            addHit({left, y-42, right, y+42}, ContinueNote);
            curY += 114;
        }
        if (showFolders) {
            const int fPages = folderPageCount();
            if (fPages > 1) curY += 12;
            const int fPage = std::clamp(folderPage, 0, std::max(0, fPages - 1));
            const int fStart = fPage * folderPageSize;
            const int fVisible = std::min(folderPageSize, int(folderCards.size()) - fStart);

            labelLeft(s, left, curY, "Folders", inkTheme);
            if (fPages > 1) {
                auto miniArrow = [&](int x, int dir, int act) {
                    addHit({x - 44, curY - 44, x + 44, curY + 44}, act);
                    for (int dy : {-10, 10})
                        seg(s, x + 5 * dir, curY, x - 5 * dir, curY + dy, 2.2f, fg);
                };
                if (fPage > 0) miniArrow(1004, -1, FolderPrev);
                label(s, 1123, curY, std::to_string(fPage + 1) + "/" + std::to_string(fPages), inkTheme);
                if (fPage + 1 < fPages) miniArrow(1242, 1, FolderNext);
            }

            const int fGapX = 24, fGapY = 16, fCardH = 82;
            const int fCardW = (right - left - fGapX * 2) / 3; // 382
            const int fGridTop = curY + 46;
            const int fRows = (fVisible + 2) / 3;
            for (int i = 0; i < fVisible; ++i) {
                int idx = fStart + i;
                const auto& f = folderCards[idx];
                int col = i % 3, rIdx = i / 3;
                int x0 = left + col * (fCardW + fGapX);
                int y0 = fGridTop + rIdx * (fCardH + fGapY);
                RectI card{x0, y0, x0 + fCardW, y0 + fCardH};
                int midY = y0 + fCardH / 2;

                bool isSel = selectingFolders && selectedIds.count(f.name);
                RectI edge = layout.rect(card);
                int rad = layout.px(14);
                int borderPx = std::max(1, layout.px(isSel ? 5 : 2));
                uint8_t borderCol = isSel ? fg : (inkTheme ? 140 : 120);
                fillRoundedRect(s, edge, rad, borderCol);
                fillRoundedRect(s, edge.expanded(-borderPx), std::max(0, rad - borderPx), cardBg);

                int textLeft = x0 + 74;
                if (selectingFolders) {
                    drawCheckbox(s, x0 + 36, midY, isSel, fg, cardBg, 13);
                    drawFolderGlyph(s, x0 + 80, midY, 15, 11, fg, 2.0f);
                    textLeft = x0 + 110;
                } else {
                    drawFolderGlyph(s, x0 + 40, midY, 16, 12, fg, 2.0f);
                }

                std::string countStr = std::to_string(f.count);
                labelRight(s, x0 + fCardW - 22, midY, countStr, inkTheme);
                int textRight = x0 + fCardW - 38 - measure(countStr);
                fittedLabel(s, textLeft, textRight, midY, f.name, inkTheme, false);

                addHit(card, FolderCard + i);
            }

            curY = fGridTop + fRows * fCardH + (fRows - 1) * fGapY + 20;
            fill(s, {left, curY, right, curY + 2}, subRuleShade);
            curY += 32;
        }

        // Notes section header
        std::string count = std::to_string(notes.size()) + (notes.size() == 1 ? " note" : " notes");
        if (search.empty()) {
            labelLeft(s, left, curY, count, inkTheme);
        } else {
            std::string matchLabel = count + " matching";
            labelLeft(s, left, curY, matchLabel, inkTheme);
            int end = currentFolder.empty() ? right : right - 328;
            fittedLabel(s, left + measure(matchLabel) + 28, end, curY, search, inkTheme, false);
            if (!currentFolder.empty()) {
                button(s, right - 154, curY+16, 308, SearchScope,
                       globalSearch ? "All notes" : "This folder", false, inkTheme);
                curY += 40;
            }
        }

        if (notes.empty()) {
            int msgY = std::min(vh / 2, curY + 240);
            if (!search.empty()) {
                title(msgY, "No matches");
                text(msgY + 74, "Clear the search to view all notes.");
            } else {
                text(msgY, currentFolder.empty() ? "No notes here yet." : "This folder is empty.");
            }
            return;
        }

        const int gridTop = curY + 34;
        const int pageY = vh - 76;
        drawCards(s, name, gridTop, pageY, left, right);
        pageControls(s, pageY);
    }

    void drawEmptyLibrary(Surface8& s, int c, int vh) {
        uint8_t color = inkTheme ? 255 : 0;
        int midY = std::min((vh + 138) / 2, 720);
        int topEdge = midY - 110;
        int botEdge = midY + 94;
        // Open sketchbook with a stitched fold and a line of handwriting.
        for (int d : {-1, 1}) {
            int x = c + 162 * d;
            seg(s, c, topEdge + 23, x, topEdge, 3, color);
            seg(s, x, topEdge, x, botEdge, 3, color);
            seg(s, x, botEdge, c, botEdge + 23, 3, color);
            seg(s, c, botEdge + 36, x + 12 * d, botEdge + 12, 2, color);
            seg(s, x + 12 * d, botEdge + 12, x + 12 * d, topEdge + 14, 2, color);
        }
        for (int y = topEdge + 26; y < botEdge + 16; y += 21) seg(s, c, y, c, y + 10, 2, color);
        wordmark(s, c - 143, midY - 15);
        for (int i = 0; i < 3; ++i)
            seg(s, c + 26, midY - 41 + i * 40, c + 134 - 16 * i, midY - 56 + i * 40, 2, color);
        label(s, c, botEdge + 96, "Tap + to create a note.", inkTheme);
    }

    void drawCards(Surface8& s, const std::string& name, int gridTop, int pageY, int left, int right) {
        constexpr int columns = 3, gapX = 24;
        const int cardW = (right - left - gapX * 2) / 3;
        const int gridLeft = left;

        const int bottomLimit = (pageCountForScreen() > 1) ? (pageY - 58) : (pageY + 32);
        const int availH = bottomLimit - gridTop;
        const int gapY = 24;
        const int layoutRows = (int(notes.size()) > columns) ? 2 : 1;
        const int cardH = (layoutRows == 2)
            ? std::clamp((availH - gapY) / 2, 220, 460)
            : std::clamp(availH, 260, 500);

        const bool noteSelecting = selecting && !selectingFolders;
        const uint8_t fg = inkTheme ? 255 : 0;
        const uint8_t borderNormal = inkTheme ? 155 : 138;

        for (int i = 0; i < notesPageSize; ++i) {
            int index = page * notesPageSize + i;
            if (index >= int(notes.size())) break;
            const auto& row = notes[index];
            bool isActive = (row.id == name);
            bool isSel = noteSelecting && selectedIds.count(row.id);

            int col = i % columns, rIdx = i / columns;
            int x0 = gridLeft + col * (cardW + gapX);
            int yCard = gridTop + rIdx * (cardH + gapY);
            RectI card{x0, yCard, x0 + cardW, yCard + cardH};

            const int footerH = 72;
            int footer = yCard + cardH - footerH;
            int fy = footer + footerH / 2;

            RectI edge = layout.rect(card);
            int radius = layout.px(16);
            int borderUnits = isSel ? 5 : (isActive && !selecting ? 4 : 2);
            int inset = std::max(1, layout.px(borderUnits));
            uint8_t borderCol = (isSel || (isActive && !selecting)) ? fg : borderNormal;
            fillRoundedRect(s, edge, radius, borderCol);
            fillRoundedRect(s, edge.expanded(-inset), std::max(0, radius - inset), 255);

            // Subtle sketchbook spine hairline along the left margin
            fill(s, {x0 + 16, yCard + borderUnits, x0 + (isActive && !selecting ? 21 : 18), footer},
                 isActive && !selecting ? 0 : 220);

            // Centered thumbnail preview preserving portrait aspect
            int thumbAvailH = std::max(40, (footer - 14) - (yCard + 14));
            int thumbAvailW = std::max(40, cardW - 44);
            int thumbW = std::min(thumbAvailW, (thumbAvailH * 3) / 4);
            int thumbMidX = x0 + cardW / 2 + 5;
            RectI thumbBox{thumbMidX - thumbW / 2, yCard + 14, thumbMidX + thumbW / 2, footer - 14};
            if (row.thumb && !row.thumb->pixels.empty()) {
                blitThumb(s, *row.thumb, thumbBox);
            } else {
                Camera cam;
                cam.zoom = 0.35f * layout.scale;
                s.drawTemplate(TemplateType::DotGrid, cam, layout.rect(thumbBox));
            }

            // Quiet monochrome folder tag on root search results
            if (!search.empty() && (currentFolder.empty() || globalSearch) && !row.folder.empty()) {
                int tagX0 = x0 + 28;
                int tagY0 = yCard + 18;
                int tagH = 40;
                int maxTagW = cardW - 46;
                int textW = (nativeText && hasNonAscii(row.folder))
                    ? std::min(maxTagW - 44, 180)
                    : std::min(maxTagW - 44, measure(row.folder));
                int tagW = std::min(maxTagW, textW + 44);
                RectI tagR = layout.rect({tagX0, tagY0, tagX0 + tagW, tagY0 + tagH});
                int tagRad = layout.px(8);
                int tagBorder = std::max(1, layout.px(1));
                fillRoundedRect(s, tagR, tagRad, 130);
                fillRoundedRect(s, tagR.expanded(-tagBorder), std::max(0, tagRad - tagBorder), 255);
                drawFolderGlyph(s, tagX0 + 18, tagY0 + tagH / 2, 9, 7, 40, 1.5f);
                fittedLabel(s, tagX0 + 34, tagX0 + tagW - 8, tagY0 + tagH / 2, row.folder, false, false);
            }

            // Selection checkbox overlay
            if (noteSelecting) {
                int cbX = x0 + 44, cbY = yCard + 40;
                RectI backR = layout.rect({cbX - 18, cbY - 18, cbX + 18, cbY + 18});
                fillRoundedRect(s, backR, layout.px(8), 255);
                drawCheckbox(s, cbX, cbY, isSel, 0, 255, 14);
            }

            // Footer hairline rule
            fill(s, {x0 + 14, footer, x0 + cardW - 14, footer + 2}, 205);

            if (selecting) {
                fittedLabel(s, x0 + 18, x0 + cardW - 18, fy, row.title, false, false);
                addHit(card, Note + index);
            } else {
                addHit({x0, yCard, x0 + cardW, footer}, Note + index);
                int more = x0 + cardW - 84;
                fittedLabel(s, x0 + 18, more - 6, fy, row.title, false, false);
                addHit({x0, footer, more, yCard + cardH}, RenameRow + index);
                for (int dx : {26, 42, 58})
                    s.fillCircle(layout.x(more + dx), layout.y(fy), layout.px(4), 0);
                addHit({more, footer, x0 + cardW, yCard + cardH}, MoreRow + index);
            }
        }
    }

    void drawNotebook(Surface8& s, int c) {
        constexpr int header = -628, body = -350, footer = -72;
        floatingCard(s, {c-500, -700, c+500, 0});
        for (int y : {-560, -140}) fill(s, {c-456, y-1, c+456, y+1}, 210);

        // The title and arrows always refer to the current selection.
        const size_t number = showLayers ? layerNumber : pageNumber;
        const size_t count = showLayers ? layerCount : pageCount;
        label(s, c, header, (showLayers ? "Layers   " : "Pages   ") +
              std::to_string(number) + " / " + std::to_string(count));
        actionIcon(s, c-420, header, showLayers ? DocumentLayerPrev : DocumentPagePrev,
                   art::Previous, false, number > 1);
        actionIcon(s, c+420, header, showLayers ? DocumentLayerNext : DocumentPageNext,
                   art::Next, false, number < count);

        if (showLayers) {
            for (int i = 0; i < int(layerRows.size()); ++i) {
                const auto& row = layerRows[i];
                int y = body + (2*i+1-int(layerRows.size()))*62;
                bool selected = layerStart+i+1 == number;
                RectI rect{c-436,y-54,c+436,y+54};
                if (selected) fillRoundedRect(s, layout.rect(rect), layout.px(16), 232);
                if (selected) stamp(s, c-376, y, art::Check);
                fittedLabel(s, c-222, c+222, y, row.name, false, true);
                actionIcon(s, c+268, y, LayerEye+i, row.visible ? art::Eye : art::EyeOff);
                actionIcon(s, c+376, y, LayerLock+i, row.locked ? art::Lock : art::Unlock, row.locked);
                addHit({rect.x0,rect.y0,c+224,rect.y1}, LayerRow+i);
            }
        } else {
            for (int i = 0; i < int(tiles.size()); ++i) {
                int x = c + (2*i+1-int(tiles.size()))*154;
                bool selected = gridStart+i+1 == number;
                RectI paper{x-124, body-178, x+124, body+132};
                RectI edge = layout.rect(paper);
                fillRoundedRect(s, edge, layout.px(16), selected ? 0 : 155);
                fillRoundedRect(s, edge.expanded(-layout.px(selected ? 6 : 2)), layout.px(12), 255);
                blitThumb(s, tiles[i].image, {x-108,body-167,x+108,body+121});
                fittedLabel(s, x-140, x+140, body+164, tiles[i].name, false, true);
                addHit({x-140,body-190,x+140,body+196}, GridPage+i);
            }
        }
        if (confirmRemoval) {
            label(s, c, footer, "Remove this page?");
            actionIcon(s, c-306, footer, RemovePage, art::Close);
            actionIcon(s, c+306, footer, ConfirmRemove, art::Check, true);
            return;
        }

        for (int x : {-204, 204}) fill(s, {c+x-1,footer-30,c+x+1,footer+30}, 195);
        actionIcon(s, c-408, footer, showLayers ? LayersTab : -1, art::Menu, !showLayers);
        actionIcon(s, c-272, footer, showLayers ? -1 : LayersTab, art::Layers, showLayers);
        actionIcon(s, c, footer, showLayers ? RenameLayer : RenamePage, art::Pen);
        if (!showLayers) {
            actionIcon(s, c-136, footer, RestorePage, art::Restore, false, canRestorePage);
            actionIcon(s, c+136, footer, RemovePage, art::Trash, false, count > 1);
        }
        actionIcon(s, c+272, footer, showLayers ? JumpLayer : JumpDocument, art::Jump);
        actionIcon(s, c+408, footer, showLayers ? DocumentAddLayer : DocumentAddPage, art::Plus, true);
    }

    void drawPanel(Surface8& s, TemplateType paper) {
        if (!panelExtent(panel).depth) return;
        // Panels are drawn upward from virtual y = 0 at their bottom edge.
        auto scope = withLayout(panelLayout(panel));
        const int w = layout.span;
        const int cardBottom = 0;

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
                int bx = c - 366 + i * 122;
                bool sel = (activeBrush == bTypes[i]);
                iconTarget(s, bx, by, bActs[i], sel);
                drawBrushGlyph(s, bx, by, bTypes[i], sel);
            }

            fill(s, {c + 182, by - 30, c + 184, by + 30}, 180);
            actionIcon(s, c + 244, by, StoreA, art::BookmarkA);
            actionIcon(s, c + 366, by, StoreB, art::BookmarkB);
            fill(s, {c - 410, y0 + 114, c + 410, y0 + 116}, 215);
            int shadeY = y0 + 162;
            if (activeBrush == ToolType::Highlighter) {
                s.fillCircle(float(layout.x(c)), float(layout.y(shadeY)),
                             float(layout.px(25)), 195);
            }
            for (int i = 0; activeBrush != ToolType::Highlighter && i < 6; ++i) {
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
            floatingCard(s, {c - 240, cardBottom - 124, c + 240, cardBottom});
            int cy = cardBottom - 62;
            if (confirmClear) {
                label(s, c, cy, "Clear layer?");
                actionIcon(s, c-174, cy, CancelClear, art::Close);
                actionIcon(s, c+174, cy, ClearCanvas, art::Check, true);
                return;
            }
            iconTarget(s, c-136, cy, WholeErase, !brushErase);
            drawEraserGlyph(s, c-136, cy, false, !brushErase);
            iconTarget(s, c, cy, BrushErase, brushErase);
            drawEraserGlyph(s, c, cy, true, brushErase);
            fill(s, {c+67,cy-30,c+69,cy+30}, 205);
            actionIcon(s, c+136, cy, ClearCanvas, art::Trash);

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
                iconTarget(s, bx, cy, ShapeLine+i, sel);
                drawShapeGlyph(s, bx, cy, sks[i], sel);
            }

        } else if (panel == Panel::Document) {
            drawNotebook(s, w / 2);
        } else if (panel == Panel::Insert) {
            int c = w / 2;
            floatingCard(s, {c - 154, cardBottom - 124, c + 154, cardBottom});
            int cy = cardBottom - 62;
            actionIcon(s, c-68, cy, AddText, art::Text);
            actionIcon(s, c+68, cy, AddImage, art::Picture);

        } else if (panel == Panel::Images) {
            int c = w / 2, y = cardBottom - imagesDepth();
            floatingCard(s, {c - 500, y, c + 500, cardBottom});
            label(s, c, y + 52, "Import a file");
            label(s, c, y + 104, "PNG, JPG, BMP, INKC, INDB");
            if (files.empty()) label(s, c, y + 196, "No supported files found");
            for (int i = 0; i < pageSize; ++i) {
                int index = page * pageSize + i;
                if (index >= int(files.size())) break;
                field(s, c, y+196+i*104, 860, File+i, files[index].name);
            }
            if (files.size() > pageSize) {
                actionIcon(s, c-196, -64, ImagePrev, art::Previous, false, page > 0);
                actionIcon(s, c+196, -64, ImageNext, art::Next, false, page+1 < pageCountForScreen());
                addHit({c-144,-108,c+144,-20}, JumpPage);
                label(s, c, -64, std::to_string(page+1) + " / " + std::to_string(pageCountForScreen()));
            }

        } else if (panel == Panel::Scale) {
            int c = w / 2;
            int cy = cardBottom - 62;
            floatingCard(s, {c - 406, cardBottom - 124, c + 406, cardBottom});
            actionIcon(s, c-325, cy, Smaller, art::Minus);
            iconTarget(s, c-195, cy, Actual, false);
            label(s, c-195, cy, "100%");
            actionIcon(s, c-65, cy, Larger, art::Plus);
            actionIcon(s, c+65, cy, art::Fit, art::Fit);
            actionIcon(s, c+195, cy, art::Move, art::Move, tool == art::Move);
            actionIcon(s, c+325, cy, ZoomLock, zoomLocked ? art::Lock : art::Unlock, zoomLocked);

        } else if (panel == Panel::Settings) {
            int c = w / 2;
            int y0 = cardBottom - panelExtent(Panel::Settings).depth;
            floatingCard(s, {c - 500, y0, c + 500, cardBottom});

            const char* curves[] = {"Normal", "Light", "Firm"};
            button(s, c - 306, y0 + 60, 286, PressureCurve, std::string("Pen: ") + curves[pressureCurve]);
            button(s, c, y0 + 60, 266, TiltResponse, "Tilt", useTilt);
            button(s, c + 306, y0 + 60, 286, PredictPen, "Prediction", predictPen);
            y0 += 94;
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
            int symbols[] = {art::Help, art::Refresh, art::Export, art::Menu, art::Exit};
            for (int i = 0; i < 5; ++i)
                actionIcon(s, c - 400 + i * 200, y0 + 344, actions[i], symbols[i]);

        } else if (panel == Panel::ConfirmExit) {
            int c = w / 2;
            floatingCard(s, {c - 320, cardBottom - 204, c + 320, cardBottom});
            label(s, c, cardBottom - 146, "Save and exit?");
            button(s, c - 148, cardBottom - 62, 264, -1, "Cancel");
            button(s, c + 148, cardBottom - 62, 264, Leave, "Save and exit", true);
        }
    }

    void drawHint(Surface8& s) {
        drawTopBubble(s, hint, DismissHint, panel == Panel::Menu);
    }

    // Procedural vector primitives for UI icons and glyphs.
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

};

} // namespace inkcanvas
