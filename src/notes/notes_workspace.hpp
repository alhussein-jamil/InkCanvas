#pragma once

#include "../app/workspace.hpp"
#include "../input/finger_gesture.hpp"
#include "canvas.hpp"
#include "draft.hpp"
#include "navigation_preview.hpp"
#include "library.hpp"
#include "trash.hpp"
#include "export.hpp"
#include "notes_ui.hpp"
#include "rasterizer.hpp"
#include "shapes.hpp"
#include "storage.hpp"
#include "workspace/deferred_repaint.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace inkcanvas {

class NotesWorkspace final : public WorkspaceView {
public:
    static constexpr int64_t kStylusDropGraceMs = 20;
    static constexpr float kStylusJumpSplitPx = 28.0f;

    explicit NotesWorkspace(bool homeOnLaunch = false) : homeOnLaunch_(homeOnLaunch) {}
    enum PromptId : int {
        PromptNoteTitle = 1,
        PromptCanvasLabel = 2,
        PromptSearch,
        PromptPage,
        PromptNewFolder,
        PromptRenameFolder,
        PromptDocumentPage, PromptPageName, PromptPDFRange, PromptLayerName, PromptLayerNumber,
        PromptExportName,
    };

    Canvas canvas;
    Surface8 surface;
    Controls ui;

    void setNativeTextAvailable(bool available) override;

    const Surface8& framebuffer() const override { return surface; }
    const std::vector<NativeLabel>& nativeLabels() const override { return ui.nativeLabels; }

    void onTextInput(int prompt_id, const std::string& value, bool accepted) override;

    void init(int w, int h, const std::string& dir, PlatformHost& host) override;
    void setLabel(std::string value);

    static std::string cleanTitle(std::string value) {
        return Storage::cleanName(std::move(value));
    }

    void setTitle(std::string value);
    void init(int w, int h, const std::string& dir);
    void resize(int w, int h) override;

    bool idle() const override { return mode == Mode::Idle && homePress_ == -1; }
    bool activeStylus() const override { return penDown; }

    void reconcileDisplay() override;
    RefreshRequest consumeRefresh() override;
    bool forceSave();
    void onTick(int64_t now) override;
    void rebuildFull(RefreshKind kind = RefreshKind::Partial);
    void onKey(int key, int64_t now) override;
    void onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) override;
    void onPointerCancel(bool awaitClear = false) override;
    void suspend(bool contactMayContinue = false) override;

private:
    using DeferredRepaint = inkcanvas::DeferredRepaint;

    bool homeOnLaunch_;
    int homePress_ = -1;
    bool homePressPen_ = false;
    int64_t homePressStart_ = 0;
    bool homePressTriggered_ = false;
    std::string renameFolderTarget_;
    int savedNotePage_ = 0;
    bool atHome() const { return ui.panel == Controls::Panel::Menu; }
    PlatformHost* host_ = nullptr;

    bool askText(PromptId pid, const char* dialogTitle, const std::string& initial, int maxLen);
    void flushNow();
    void exitApp();

    enum class Mode { Idle, DragItem, ResizeItem, Sliding, Button, TouchButton, BadgeDrag, TouchHold, Ignore, SystemEdge, Ink, Shape, Erase, Pan, Pinch, LassoDraw, LassoDrag };
    Mode mode = Mode::Idle;

    std::string data, current = "notebook_1", renameTarget;
    NotebookDocument document;
    bool navigationPending = false, saved = false, penDown = false, seenPen = false;
    bool fingerPrefSet = false, waitForClear = false, rememberPen = false;
    bool cancelStylusUntilUp = false;
    bool cancelTouchUntilClear = false;
    int64_t penMissingSince = 0;
    bool moved = false, awaitingEnd = false, shapePending = false, tooltipShown = false;
    bool snapped = false;
    bool pinching = false, miniMapVisible = false;
    int touchAction = -1;
    FingerGesture fingers;
    int historyAction = -1;
    int64_t historyDue = 0;

    void applyHistoryTap();

    RectF navContentBounds;

    int64_t nextCheckpoint = 0;
    int64_t lastInput = 0, rejectUntil = 0, expire = 0, downTime = 0, holdStart = 0;
    int64_t nextPan = 0, nextErase = 0, nextPreview = 0, badgeShowAt = 0, nextBadgeFrame = 0;
    bool badgeMovePending = false;
    RectI badgeShown; // Badge area on screen during a drag, shadow included.
    RectI badgeTrail; // Everything the drag painted, for the grayscale repaint on drop.
    static constexpr int64_t kBadgeDelayMs = 900;
    static constexpr int64_t kSnapHoldMs = 500;

    bool isActiveStrokeMode() const {
        return mode == Mode::Ink || mode == Mode::Erase || mode == Mode::Shape;
    }

    Stroke stroke;
    Canvas::Erasure erasure;
    Surface8 background;
    AsyncSaver saver;
    Storage::InactivePages inactivePages;
    int64_t saveDeadline = 0;
    RefreshRequest pending;
    RectI hintRefresh, grayInk;
    int64_t nextGrayFrame = 0;

    void flushGrayInk(int64_t now);

    DeferredRepaint deferredUi, deferredPanel;
    DraftController draft;
    Camera renderedCamera;
    bool renderedFast = false, fixedPaperPreview = false;
    Surface8 mapUnderlay;

    void paintNavigationMap();
    void restoreNavigationMap();

    Vec2 origin, last, anchor, gestureStart, startPoint, holdAnchor;
    PanTiles panTiles;
    NavigationPreview navigationPreview;
    Camera gestureCamera;
    bool gestureDirty = false;
    Vec2 gestureAnchor{};
    bool gestureAwaitingEnd = false;
    bool navigationBadgeHiddenBefore = false;
    bool badgeLeftBeforeDrag = false;
    float badgeYBeforeDrag = 0.86f;
    BoardItem interactionDraft;
    bool interactionDraftValid = false;
    float initialSpan = 1.0f, initialZoom = 1.0f;
    RectI preview, eraserRingRect;
    ShapeUnderlay shapeUnderlay;
    bool directShape = false;
    std::vector<Vec2> eraseCenters;
    std::vector<Vec2> lassoWorld;
    struct {
        RectF bounds;
        Vec2 anchor, diagonal, delta;
        float scale = 1.0f;
        RectI painted, swept, wireBox;
        int64_t nextPaint = 0;
        bool cached = false, dirty = false;

        RectF transformed() const {
            if (scale == 1.0f)
                return {bounds.x0 + delta.x, bounds.y0 + delta.y, bounds.x1 + delta.x, bounds.y1 + delta.y};
            return {anchor.x + (bounds.x0 - anchor.x) * scale, anchor.y + (bounds.y0 - anchor.y) * scale,
                    anchor.x + (bounds.x1 - anchor.x) * scale, anchor.y + (bounds.y1 - anchor.y) * scale};
        }
    } lasso;

    std::string thumbPath() const { return data + "/" + current + ".thumb"; }
    std::string documentPath() const { return data + "/" + current + ".indb"; }
    bool placing() const { return ui.panel == Controls::Panel::Place && draft.active; }
    bool selecting() const { return ui.panel == Controls::Panel::Pick || ui.panel == Controls::Panel::Lasso; }

    std::string unusedName() const;

    // Retain a single validated payload during a visit. Reuse it only when
    // neither the page contents nor the saved camera have changed.
    std::shared_ptr<const std::string> originalPage;
    Camera originalCamera;

    template<class Operation>
    bool withDocument(Operation operation);

    void saveAtStrokeBoundary(int64_t now);
    void queueSave();
    void saveFailed();
    void activateBoard(std::string name, NotebookDocument next, bool persisted);
    static size_t readPosition(const std::string& base, size_t count, size_t fallback, uint32_t* id = nullptr);
    void savePosition();

    bool positionChanged = false;
    int64_t nextPositionAttempt = 0;

    bool loadBoard(const std::string& name);

    const Stroke* activeStroke() const {
        return mode == Mode::Ink || mode == Mode::Shape ? &stroke : nullptr;
    }

    RefreshKind renderCanvas(const RectI& clip) {
        return canvas.render(surface, clip, activeStroke());
    }

    void renderPagePreview(size_t index, Surface8& image) const;
    void overlay();
    void clearMiniMap();
    void setBadgeHidden(bool hide, bool deferRefresh = false);
    void dismissToolsForDrawing();

    // The dragged button is black and white, so it moves with Handwrite (DU) updates,
    // the panel's quickest path and the one ink uses. Every sample moves the target;
    // the screen gets at most one frame per kBadgeFrameMs. The drop repaints the whole
    // trail in grayscale.
    static constexpr int64_t kBadgeFrameMs = 40;

    void moveBadge(Vec2 pos);
    void paintBadgeMove(int64_t now);
    void dropBadge();
    void showBubble(std::string msg, int64_t now, int64_t durationMs = 2600);
    void clearBubble();
    void refreshHintBand();
    void releaseButton(int64_t now);
    void adjustWidth(float x);
    void toggleTools();
    void clearAnchor();

    NoteLibrary library;

    void clearSelection();
    std::vector<std::string> allFolderNames() const;
    bool moveNotesToFolder(const std::unordered_set<std::string>& ids, const std::string& dest);
    void listNotes();
    void filterNotes(const std::string& focus = {});

    int thumbnailPage = -1;

    void changePage(int target);
    void loadVisibleThumbnails();
    bool switchBoard(const std::string& name, bool create);
    void openNextValidNote();
    static constexpr const char* exportExtension(int format) {
        return format == Controls::AsSVG ? ".svg"
             : format == Controls::AsPDF ? ".pdf"
             : format == Controls::AsNotebook ? ".indb" : ".png";
    }
    bool isDataDir(const std::string& dir) const {
        return std::filesystem::path(dir).lexically_normal() ==
               std::filesystem::path(data).lexically_normal();
    }
    std::filesystem::path storageRootPath() const;
    void openFileBrowser(bool pickFolder, const std::string& initialDir = {});
    void scanBrowserDir(const std::string& dir);
    void openImportFile(const std::string& path, const std::string& displayName);
    void refreshShareTargets();
    void updateExportPath();
    void startDraft(BoardItem item, size_t index);
    void paintDraft(bool wireframeMode = false);
    RectI selectionBox(const RectF& bounds) const;
    bool startLassoTransform(Vec2 pos);
    void paintLasso(int64_t now);
    void itemAction(int action);
    void editDocument(int action, RectI dirty);

    FileJob fileJob;

    void previewPDF();
    void chooseExport(int format);
    void finishFileJob(int64_t now);

    template<class Work>
    void startFileJob(bool importing, Work work);

    void exportCopy();

    std::vector<std::string> trashed;

    void browseTrash();
    bool homeAction(int action);
    void execute(int action);
    void contact(const PointerSample& p, bool pen);
    PenLead predictLead() const;
    void ink(Vec2 pos, int pressure, int tiltX = 0, int tiltY = 0, int64_t timestampUs = 0);
    void paintPending(int64_t now);
    void previewShape(int64_t now);
    void drawCursor(Vec2 pos);
    void shape(Vec2 pos, bool livePreview = false);

    RectI screenBounds(const RectF& bounds) const { return screenBounds(bounds, canvas.camera); }
    RectI screenBounds(const RectF& bounds, const Camera& view) const;

    void erase(Vec2 pos);
    void paintErasure();
    void previewNavigation(int64_t now);
    void presentNavigation(int64_t now);
    void navigate(Vec2 center, float distance, Mode type);
    void cancelPreview();
    void finish(bool released = false);
    void endStylusLift(int64_t now, bool touchStillDown);
};

// While editing, the workspace owns the active canvas. Return it to its
// page for document operations, then take the selected page back.
template<class Operation>
bool NotesWorkspace::withDocument(Operation operation) {
    const size_t oldCount = document.pageCount();
    size_t previous = document.active;
    const auto previousId = document.activePage()->id;
    if (canvas.dirty_flag) document.dirty = true;
    document.activePage()->canvas = std::move(canvas);
    auto result = operation(document);
    if (document.active != previous || document.canRestorePage()) {
        size_t budget = 32 * 1024 * 1024;
        for (size_t i = 0; i < document.pageCount(); ++i) {
            size_t index = (previous + document.pageCount() - i) % document.pageCount();
            if (index != document.active)
                budget -= document.pages[index].canvas.trimHistory(budget);
        }
    }
    auto encoded = document.activePage()->encoded;
    if (!Storage::unpack(*document.activePage())) {
        if (document.pageCount() == oldCount) document.active = previous;
        else document.undo();
        result = false;
        ui.hint = "Could not read page.";
    }
    if (document.activePage()->id != previousId) {
        if (originalPage && previous < document.pageCount() && document.pages[previous].id == previousId) {
            auto& page = document.pages[previous];
            const auto& cam = page.canvas.camera;
            if (!page.canvas.dirty_flag && !page.canvas.revision &&
                cam.x == originalCamera.x && cam.y == originalCamera.y && cam.zoom == originalCamera.zoom) {
                page.encoded = std::move(originalPage);
                page.canvas = {};
            }
        }
        originalPage = std::move(encoded);
        originalCamera = document.activePage()->canvas.camera;
    }
    if (oldCount != document.pageCount()) ui.tiles.clear();
    if (oldCount != document.pageCount() || previous != document.active) positionChanged = true;
    inactivePages.checkout(document.activePage()->id);
    canvas = std::move(document.activePage()->canvas);
    return result;
}

template<class Work>
void NotesWorkspace::startFileJob(bool importing, Work work) {
    ui.importing = importing;
    ui.panel = Controls::Panel::Menu;
    ui.screen = Controls::Screen::Working;
    ui.hint.clear();
    bool background = host_ && host_->periodicTicks;
    fileJob.start(std::move(work), background);
    if (!background) finishFileJob(lastInput);
    else rebuildFull();
}

using InkCanvasApp = NotesWorkspace;

} // namespace inkcanvas
