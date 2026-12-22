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
        BrowserUp, BrowserChooseDir, ExportPickFolder, ExportRename, ShareNote,
        BrowserPlace = 276,
        ShareTarget = 284,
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
        Insert,
        Scale,
        Menu,
        Settings,
        ConfirmExit,
        Pick,
        Place,
        Lasso,
        Document
    };

    enum class Screen { Library, Welcome, Settings, Delete, Format, Confirm, MoveFolder, Actions, Trash, Purge, Working, SaveError, Browser };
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
        bool isDir = false;
        uint64_t bytes = 0;
    };
    struct PlaceEntry {
        std::string label, path;
    };
    std::vector<FileRow> files;
    static constexpr int browserPageSize = 6;
    bool browserPickFolder = false;
    std::string browserRoot;
    std::string browserDir;
    std::string browserBreadcrumb;
    std::vector<PlaceEntry> browserPlaces;
    std::string exportDir;
    std::string exportDirLabel;
    std::vector<PlaceEntry> shareTargets;
    bool shareFromHome = false;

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
        if (screen == Screen::Browser) return (int(files.size()) + browserPageSize - 1) / browserPageSize;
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
    static constexpr int kDockCount = 11;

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
            case art::Plus:         return "Shapes, text and images";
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
            case AddImage:          return "Browse files to import";
            case Export:            return "Share & export";
            case BrowserUp:         return "Parent folder";
            case BrowserChooseDir:  return "Use this folder";
            case ExportPickFolder:  return "Choose folder";
            case ExportRename:      return "Rename file";
            case ShareNote:         return "Share / Export";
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
            case Panel::Brushes:     return {460, 508};
            case Panel::Eraser:      return {240, 124};
            case Panel::Insert:      return {432, 236};
            case Panel::Scale:       return {406, 124};
            case Panel::Settings:    return {500, 490};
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

    RectI widthArea() const {
        int c = layout.span / 2;
        return panelLayout(Panel::Brushes).rect({c - 420, -208, c + 420, -12});
    }

    void draw(Surface8& s, float zoom, TemplateType paper, const std::string& name);

    RectI miniMapRect() const {
        return layout.topRect({layout.span - 168, 28, layout.span - 24, 256}).expanded(8);
    }

    void drawMiniMap(Surface8& s, const RectF& content, const Camera& camera) const;
    void drawWidthPreview(Surface8& s);

private:
    void drawBadge(Surface8& s);
    void drawColumn(Surface8& s, float zoom);
    void drawArrowToBadge(Surface8& s, int cx, int cy, bool inv);

    MaskAtlas headings;

    static int headingWidth(const std::string& text) {
        int w = 0;
        for (unsigned char ch : text) w += (art::advance[glyph(ch)] * 7 + 2) / 4;
        return w;
    }

    void heading(Surface8& s, int x, int y, const std::string& text);
    void wordmark(Surface8& s, int x, int y);
    void iconTarget(Surface8& s, int x, int y, int action, bool active, bool dark = false);
    void actionIcon(Surface8& s, int x, int y, int action, int glyph, bool active = false,
                    bool enabled = true, bool dark = false);
    void homeIcon(Surface8& s, int x, int y, int id, int icon, bool active = false, bool enabled = true);
    void drawFolderGlyph(Surface8& s, int cx, int cy, int hw, int hh, uint8_t fg, float lw = 2.2f) const;
    void drawCheckbox(Surface8& s, int cx, int cy, bool checked, uint8_t fg, uint8_t bg, int half = 14) const;

    static bool hasNonAscii(const std::string& text) {
        return std::any_of(text.begin(), text.end(), [](unsigned char ch) { return ch >= 128; });
    }

    void fittedLabel(Surface8& s, int left, int right, int y, const std::string& value,
                     bool inverse = false, bool centered = false);
    void field(Surface8& s, int x, int y, int width, int action, const std::string& value);
    void pageControls(Surface8& s, int y);
    void drawHeaderTitle(Surface8& s, int x, int maxRight, int y, const std::string& value);
    void drawHome(Surface8& s, const std::string& name);
    void drawEmptyLibrary(Surface8& s, int c, int vh);
    void drawCards(Surface8& s, const std::string& name, int gridTop, int pageY, int left, int right);
    void drawNotebook(Surface8& s, int c);
    void drawPanel(Surface8& s, TemplateType paper);
    void drawHint(Surface8& s);
    void seg(Surface8& s, int x0, int y0, int x1, int y1, float rUnits, uint8_t g, bool textured = false) const;
    void drawBrushGlyph(Surface8& s, int cx, int cy, ToolType t, bool inv) const;
    void drawShapeGlyph(Surface8& s, int cx, int cy, ShapeKind sk, bool inv) const;
    void drawEraserGlyph(Surface8& s, int cx, int cy, bool brushMode, bool inv) const;

};

} // namespace inkcanvas
