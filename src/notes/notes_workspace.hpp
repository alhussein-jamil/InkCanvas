#pragma once

#include "../app/workspace.hpp"
#include "../input/finger_gesture.hpp"
#include "canvas.hpp"
#include "draft.hpp"
#include "notes_ui.hpp"
#include "rasterizer.hpp"
#include "shapes.hpp"
#include "storage.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace inkcanvas {

class NotesWorkspace final : public WorkspaceView {
public:
    enum PromptId : int {
        PromptNoteTitle = 1,
        PromptCanvasLabel = 2,
    };

    Canvas canvas;
    Surface8 surface;
    Controls ui;

    void setNativeTextAvailable(bool available) override {
        ui.nativeText = available;
    }

    const Surface8& framebuffer() const override { return surface; }
    const std::vector<NativeLabel>& nativeLabels() const override { return ui.nativeLabels; }

    void onTextInput(int prompt_id, const std::string& value, bool accepted) override {
        if (prompt_id == PromptCanvasLabel) {
            setLabel(accepted ? value : "");
        } else if (prompt_id == PromptNoteTitle) {
            if (accepted && !value.empty()) setTitle(value);
            else rebuildFull();
        }
    }

    void init(int w, int h, const std::string& dir, PlatformHost& host) override {
        host_ = &host;
        ui.nativeText = host.nativeTextAvailable;
        init(w, h, dir);
    }

    void setLabel(std::string value) {
        if (value.find_first_not_of(" ") == std::string::npos) {
            rebuildFull();
            return;
        }
        // Type math symbols with the PocketBook keyboard.
        for (auto [input, symbol] : std::initializer_list<std::pair<std::string_view, std::string_view>>{
                 {"^2", "²"}, {"^3", "³"}, {"+/-", "±"}, {"<=", "≤"}, {">=", "≥"}, {"!=", "≠"},
                 {"->", "→"}, {"\\pi", "π"}, {"\\sqrt", "√"}, {"\\theta", "θ"}, {"\\sum", "∑"}}) {
            for (size_t pos = 0; (pos = value.find(input, pos)) != std::string::npos; pos += symbol.size())
                value.replace(pos, input.size(), symbol);
        }
        auto img = labelBitmap(value);
        if (!img) {
            ui.hint = "Text is too long or contains an unsupported symbol.";
        } else if (placing()) {
            draft.item.text = value;
            draft.item.bitmap = img;
            ui.hint.clear();
        } else {
            startDraft({{}, 1.0f, value, img}, canvas.items.size());
        }
        rebuildFull();
    }

    void setTitle(std::string value) {
        for (char& c : value)
            if (static_cast<unsigned char>(c) < 32) c = ' ';
        if (value.size() > 48) {
            // Trim without splitting a UTF-8 character.
            size_t len = 48;
            while (len > 0 && (static_cast<unsigned char>(value[len]) & 0xC0u) == 0x80u)
                --len;
            value.resize(len);
        }
        auto start = value.find_first_not_of(' ');
        if (start == std::string::npos) return;
        value = value.substr(start, value.find_last_not_of(' ') - start + 1);
        std::string targetId = renameTarget.empty() ? current : renameTarget;
        renameTarget.clear();
        std::string file = data + "/" + targetId + ".title";
        if (!Storage::writeTextAtomic(file, value)) {
            ui.panel = Controls::Panel::None;
            ui.hint = "Could not save title.";
        } else if (ui.panel == Controls::Panel::Menu) {
            listNotes();
        }
        rebuildFull();
    }

    void init(int w, int h, const std::string& dir) {
        data = dir;
        surface.resize(w, h);
        ui.layout.resize(w, h);
        std::error_code ec;
        std::filesystem::create_directories(data, ec);

        int savedWidth = 6;
        if (std::ifstream(data + "/ink-width") >> savedWidth &&
            savedWidth >= Controls::minWidth && savedWidth <= Controls::maxWidth) {
            ui.halfPixels = savedWidth;
        }
        seenPen = std::filesystem::exists(data + "/digitizer", ec);
        // Let fingers draw by default until the reader sees a stylus.
        ui.fingerDraws = !seenPen;
        int fChoice = 0;
        if (std::ifstream(data + "/finger-draws") >> fChoice) {
            fingerPrefSet = true;
            ui.fingerDraws = (fChoice != 0);
        }
        bool bErase = false;
        if (std::ifstream(data + "/brush-eraser") >> bErase) ui.brushErase = bErase;
        std::string side;
        float badgeY = 0;
        if (std::ifstream(data + "/badge-pos") >> side >> badgeY && badgeY >= 0.0f && badgeY <= 1.0f) {
            ui.badgeLeft = (side == "left");
            ui.badgeY = badgeY;
        }

        auto names = Storage::listNotebooks(data);
        std::string last;
        std::getline(std::ifstream(data + "/last-board"), last);
        if (!names.empty()) {
            auto iter = std::find(names.begin(), names.end(), last);
            if (!loadBoard(iter == names.end() ? names.front() : last)) {
                current = unusedName();
                ui.hint = "Could not open the last note. Started a new one.";
            }
        }
        rebuildFull(RefreshKind::Full);
    }

    void resize(int w, int h) override {
        // Old touch coordinates cannot be carried across a rotation.
        if (fingers.peak || historyAction >= 0)
            onPointerCancel(fingers.peak != 0);
        else
            finish();
        clearAnchor();
        surface.resize(w, h);
        ui.layout.resize(w, h);
        rebuildFull(RefreshKind::Full);
    }

    bool idle() const override { return mode == Mode::Idle; }
    bool activeStylus() const override { return penDown; }

    void reconcileDisplay() override {
        // Preserve uncommitted placement and the two-tap shape cursor.
        if (!idle() || placing() || awaitingEnd) return;
        canvas.render(surface, {0, 0, surface.width, surface.height});
        overlay();
    }

    RefreshRequest consumeRefresh() override {
        paintPending(lastInput);
        auto result = pending;
        pending.clear();
        if (result.rect.empty() && !hintRefresh.empty()) {
            result.merge(RefreshKind::Partial, hintRefresh);
            hintRefresh = {};
        }
        if (result.rect.empty()) result = deferredUi.take(mode == Mode::Idle);
        if (result.rect.empty()) result = deferredPanel.take(mode == Mode::Idle);
        return result;
    }

    bool forceSave() {
        saver.flush();
        if (saver.takeFailure()) canvas.dirty_flag = true;
        if (rememberPen && Storage::writeTextAtomic(data + "/digitizer", "1")) rememberPen = false;
        if (canvas.dirty_flag || document.dirty || !saved) {
            queueSave();
            saver.flush();
            if (saver.takeFailure()) {
                saveFailed();
                return false;
            }
        }
        return true;
    }

    void onTick(int64_t now) override {
        if (historyAction >= 0 && now >= historyDue) applyHistoryTap();
        if (now >= nextGrayFrame) flushGrayInk(now);
        paintPending(now);

        // Snap a freehand stroke after a 350 ms pause.
        if (mode == Mode::Ink && !snapped && stroke.points.size() >= 8 && (now - holdStart) >= 350) {
            auto res = ShapeSnapper::trySnap(stroke.points, canvas.camera.zoom);
            if (res.matched) {
                grayInk = {};
                snapped = true;
                stroke.recomputeBounds();
                RectI oldDirty = screenBounds(stroke.bounds).expanded(6).clipped(surface.width, surface.height);
                stroke.points = std::move(res.points);
                stroke.recomputeBounds();
                oldDirty.include(inkBounds(stroke, canvas.camera).clipped(surface.width, surface.height));
                renderCanvas(oldDirty);
                pending.merge(RefreshKind::Partial, oldDirty);
                showBubble(std::string("Snapped to ") + res.label, now, 2000);
            } else {
                holdStart = now + 60000; // Don't snap the same held stroke again.
            }
        }

        // A 300 ms hold picks up the tool button; any other 450 ms hold shows a tooltip.
        if (mode == Mode::TouchButton && touchAction == Controls::CornerToggle && ui.hidden &&
            (now - downTime) >= 300) {
            badgeLeftBeforeDrag = ui.badgeLeft;
            badgeYBeforeDrag = ui.badgeY;
            mode = Mode::BadgeDrag;
            badgeShown = ui.badgeRect().expanded(14);
            ui.badgeDragging = true;
            nextBadgeFrame = 0;
            moveBadge(origin);
            paintBadgeMove(now);
        }
        if (mode == Mode::TouchButton && !tooltipShown && touchAction >= 0 &&
            touchAction != Controls::DismissHint && (now - downTime) >= 450) {
            if (const char* tip = Controls::actionTooltip(touchAction)) {
                tooltipShown = true;
                showBubble(tip, now, 3000);
            }
        }

        if (mode != Mode::Idle && mode != Mode::Ignore)
            return;
        if (saver.takeFailure()) {
            lastInput = now;
            saveFailed();
        }
        if ((canvas.dirty_flag || document.dirty) && now - lastInput >= 2000) {
            lastInput = now;
            queueSave();
        }
        if (badgeShowAt && now >= badgeShowAt) {
            badgeShowAt = 0;
            setBadgeHidden(false);
        }
        if (expire && now >= expire) {
            clearBubble();
        }
    }

    void rebuildFull(RefreshKind kind = RefreshKind::Partial) {
        if (mode == Mode::LassoDrag) {
            lasso.cached = false;
            lasso.painted = lasso.wireBox = {};
            lasso.nextPaint = 0;
            lasso.dirty = true;
        }
        awaitingEnd = false;
        navigationPending = false;
        miniMapVisible = false;
        deferredUi = {};
        deferredPanel = {};
        grayInk = {};
        hintRefresh = {};
        RectI full{0, 0, surface.width, surface.height};
        canvas.render(surface, full, activeStroke(),
                      placing() ? int(draft.index) : -1);
        if (placing()) {
            background = surface;
            draft.lastPainted = {};
            paintDraft(false);
        }
        overlay();
        pending.merge(kind, full);
    }

    void onKey(int key, int64_t now) override {
        if (mode != Mode::Idle) return;
        applyHistoryTap();
        lastInput = now;
        if (placing() || ui.panel == Controls::Panel::Pick) {
            if (key == 27) execute(Controls::Cancel);
            return;
        }
        if (key == 24) execute(art::Undo);
        if (key == 25) execute(art::Redo);
        if (key == 23) toggleTools();
        if (key == 27 && awaitingEnd) { clearAnchor(); return; }
        if (key == 27) execute(ui.panel == Controls::Panel::None ? int(Controls::Leave) : -1);
    }

    // ############################################
    // ##  Pen first, fingers second             ##
    // ############################################
    void onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) override {
        if (cancelUntilClear) {
            cancelUntilClear = std::any_of(frame.begin(), frame.end(), validContact);
            return;
        }
        const auto contacts = partitionPointerFrame(frame, seenPen);
        const int touches = int(contacts.touchCount);
        const auto* pen = contacts.stylus;
        const auto* first = contacts.firstFinger;
        const auto* second = contacts.secondFinger;

        if (historyAction >= 0 && (pen || first || now >= historyDue)) {
            if (now < historyDue) historyAction = -1;
            else applyHistoryTap();
        }
        if (pen) {
            lastInput = now;
            if (!penDown) {
                if (mode != Mode::Idle || fingers.peak) {
                    // A pen arriving during a tentative pan takes priority.
                    if ((mode == Mode::Pinch || mode == Mode::Pan) && now - downTime >= 180)
                        finish();
                    else
                        onPointerCancel();
                    fingers = {};
                }
                clearMiniMap();
                penDown = true;
                if (!seenPen && StylusClassifier::explicitStylus(*pen)) {
                    rememberPen = seenPen = true;
                    if (!fingerPrefSet) ui.fingerDraws = false;
                }
            }
            contact(*pen, true);
            return;
        }

        if (penDown) {
            lastInput = now;
            penDown = false;
            rejectUntil = now + 220;
            waitForClear = (first != nullptr);
            if (mode == Mode::TouchButton)
                releaseButton(now);
            else
                finish(true);
            return;
        }

        // A palm that was down at pen lift has to come all the way off.
        if (!first) waitForClear = false;
        if (waitForClear) return;

        if (!first) {
            bool tapCandidate = fingers.tap(now);
            int tapFingers = fingers.peak;
            fingers = {};
            if (mode == Mode::TouchButton) {
                releaseButton(now);
                return;
            }
            if (mode == Mode::TouchHold && tapCandidate && tapFingers >= 2) {
                mode = Mode::Idle;
                setBadgeHidden(false);
                // The hand can lift just before the digitizer reports pen-down.
                historyAction = tapFingers == 3 ? int(art::Redo) : int(art::Undo);
                historyDue = now + 75;
                if (host_ && !host_->periodicTicks) applyHistoryTap();
                return;
            }
            if (mode == Mode::TouchHold && tapCandidate && tapFingers == 1 &&
                (ui.panel != Controls::Panel::None || !ui.hidden)) {
                mode = Mode::Idle;
                execute(ui.panel != Controls::Panel::None ? -1 : int(Controls::Hide));
                return;
            }
            finish(true);
            return;
        }

        if (mode == Mode::Ignore || mode == Mode::Button || mode == Mode::SystemEdge) return;

        // The reader owns top and bottom edge swipes; their first contact is never a tap or ink.
        if (mode == Mode::Idle && fingers.peak == 0) {
            const int edge = ui.layout.px(32);
            if (first->y < edge || first->y >= surface.height - edge) {
                mode = Mode::SystemEdge;
                return;
            }
        }

        // Ignore new touches during the 220 ms cooldown after pen lift.
        if (now < rejectUntil) {
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase) cancelPreview();
            else finish();
            fingers = {};
            mode = Mode::Ignore;
            return;
        }

        if (!fingers.update(frame, touches, now, surface.width, surface.height) ||
            (mode == Mode::Pinch && touches > 2)) {
            if (mode == Mode::Pinch || mode == Mode::Pan) finish();
            else onPointerCancel();
            mode = Mode::Ignore;
            return;
        }

        if (touches >= 2) {
            if (mode == Mode::Sliding || mode == Mode::BadgeDrag ||
                (ui.panel != Controls::Panel::None && !selecting())) {
                finish();
                fingers = {};
                mode = Mode::Ignore;
                return;
            }
            if (mode == Mode::LassoDraw || mode == Mode::LassoDrag) {
                RectI dirty = preview;
                dirty.include(lasso.swept);
                lassoWorld.clear();
                preview = {};
                lasso = {};
                mode = Mode::TouchHold;
                if (!dirty.empty()) {
                    canvas.render(surface, dirty);
                    overlay();
                    pending.merge(RefreshKind::Fast, dirty);
                }
            }
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                cancelPreview();
            if (mode != Mode::Pinch) {
                const auto motion = fingers.motion(first->slot, second->slot, now);
                if (motion == FingerGesture::Motion::Waiting) {
                    if (mode != Mode::Pan) mode = Mode::TouchHold;
                    return;
                }
                Vec2 s0 = fingers.start(first->slot);
                Vec2 s1 = fingers.start(second->slot);
                lastInput = now;
                navigate((s0 + s1) * 0.5f, (s0 - s1).length(), Mode::Pinch);
                zoomUnlocked = motion == FingerGesture::Motion::Pinch;
            }
            float span = std::hypot(first->x - second->x, first->y - second->y);
            lastInput = now;
            navigate({(first->x + second->x) * 0.5f, (first->y + second->y) * 0.5f}, span, Mode::Pinch);
            return;
        }

        // Don't start a new gesture with the last finger still down.
        if (fingers.peak > 1 || mode == Mode::Pinch || mode == Mode::TouchHold) return;

        lastInput = now;
        contact(*first, false);
    }

    void onPointerCancel(bool awaitClear = false) override {
        historyAction = -1;
        // Cancellation means the input stream was interrupted by the system
        // (for example, an edge gesture or control panel).  It is not a
        // pointer-up: committing the current mode here can create a partial
        // stroke or apply an unfinished lasso transform.
        if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase) {
            cancelPreview();
        } else if (mode == Mode::Pan || mode == Mode::Pinch) {
            canvas.camera = gestureCamera;
            canvas.dirty_flag = gestureDirty;
            anchor = gestureAnchor;
            awaitingEnd = gestureAwaitingEnd;
            navigationPending = false;
            nextPan = 0;
            renderedCamera = canvas.camera;
            renderedFast = false;
            pending.clear();
            deferredUi = {};
            deferredPanel = {};
            ui.badgeHidden = navigationBadgeHiddenBefore;
            mode = Mode::Idle;
            clearMiniMap();
            rebuildFull();
        } else if (mode == Mode::LassoDraw || mode == Mode::LassoDrag ||
                   mode == Mode::DragItem || mode == Mode::ResizeItem) {
            const bool cancelItem = mode == Mode::DragItem || mode == Mode::ResizeItem;
            clearMiniMap();
            lassoWorld.clear();
            lasso = {};
            preview = {};
            draft.endInteraction();
            if (cancelItem) {
                if (interactionDraftValid) draft.item = interactionDraft;
                draft.dirty = false;
                draft.lastPainted = {};
                interactionDraftValid = false;
            }
            mode = Mode::Idle;
            rebuildFull();
        } else {
            mode = Mode::Idle;
            clearMiniMap();
            if (ui.badgeDragging) {
                ui.badgeDragging = false;
                ui.badgeLeft = badgeLeftBeforeDrag;
                ui.badgeY = badgeYBeforeDrag;
                badgeMovePending = false;
                badgeTrail = {};
                rebuildFull();
            }
        }
        navigationPending = false;
        nextPan = 0;
        badgeMovePending = false;
        eraserRingRect = {};
        eraseCenters.clear();
        fingers = {};
        penDown = waitForClear = false;
        cancelUntilClear = awaitClear;
    }

    void suspend(bool contactMayContinue = false) override {
        onPointerCancel(contactMayContinue);
        clearAnchor();
        forceSave();
    }

private:
    PlatformHost* host_ = nullptr;

    bool askText(PromptId pid, const char* dialogTitle, const std::string& initial, int maxLen) {
        if (host_ && host_->requestTextInput) {
            host_->requestTextInput({int(pid), dialogTitle, initial, maxLen});
            return true;
        }
        return false;
    }

    void flushNow() {
        if (host_ && host_->presentImmediate) host_->presentImmediate();
    }

    void exitApp() {
        if (host_ && host_->requestExit) host_->requestExit();
    }
    enum class Mode { Idle, DragItem, ResizeItem, Sliding, Button, TouchButton, BadgeDrag, TouchHold, Ignore, SystemEdge, Ink, Shape, Erase, Pan, Pinch, LassoDraw, LassoDrag };
    Mode mode = Mode::Idle;

    std::string data, current = "notebook_1", renameTarget;
    NotebookDocument document;
    bool navigationPending = false, saved = false, penDown = false, seenPen = false;
    bool fingerPrefSet = false, waitForClear = false, rememberPen = false;
    bool cancelUntilClear = false;
    bool moved = false, awaitingEnd = false, shapePending = false, tooltipShown = false;
    bool snapped = false;
    bool zoomUnlocked = false, miniMapVisible = false;
    int touchAction = -1;
    FingerGesture fingers;
    int historyAction = -1;
    int64_t historyDue = 0;

    void applyHistoryTap() {
        if (historyAction < 0) return;
        int action = historyAction;
        historyAction = -1;
        execute(action);
    }

    RectF navContentBounds;

    int64_t lastInput = 0, rejectUntil = 0, expire = 0, downTime = 0, holdStart = 0;
    int64_t nextPan = 0, nextErase = 0, nextPreview = 0, badgeShowAt = 0, nextBadgeFrame = 0;
    bool badgeMovePending = false;
    RectI badgeShown; // Badge area on screen during a drag, shadow included.
    RectI badgeTrail; // Everything the drag painted, for the grayscale repaint on drop.
    static constexpr int64_t kBadgeDelayMs = 900;

    Stroke stroke;
    Canvas::Erasure erasure;
    Surface8 background;
    AsyncSaver saver;
    RefreshRequest pending;
    RectI hintRefresh, grayInk;
    int64_t nextGrayFrame = 0;

    // Submit the first dot immediately. Coalesce motion within a display
    // frame, always presenting the final pixels on lift.
    void flushGrayInk(int64_t now) {
        if (grayInk.empty()) return;
        pending.merge(RefreshKind::Handwrite, grayInk);
        pending.handwrite = HandwriteMode::Ink;
        grayInk = {};
        nextGrayFrame = now + 8;
    }

    // Keep the first dot separate. A floating panel and side column can be
    // far apart, so clearing either should leave the canvas between them alone.
    struct DeferredRepaint {
        RectI rect;
        bool shown = false;

        void include(RectI r) {
            if (r.empty()) return;
            rect.include(r);
            shown = false;
        }

        RefreshRequest take(bool idle) {
            if (rect.empty()) return {};
            if (idle) {
                RefreshRequest result{RefreshKind::Partial, rect};
                rect = {};
                return result;
            }
            if (shown) return {};
            shown = true;
            return {RefreshKind::Handwrite, rect, HandwriteMode::Restore};
        }
    };
    DeferredRepaint deferredUi, deferredPanel;
    DraftController draft;
    Camera renderedCamera;
    bool renderedFast = false, fixedPaperPreview = false;
    Surface8 mapUnderlay;

    void paintNavigationMap() {
        const auto r = ui.miniMapRect().clipped(surface.width, surface.height);
        if (r.empty()) return;
        mapUnderlay.resize(r.width(), r.height());
        for (int y = 0; y < r.height(); ++y)
            std::memcpy(mapUnderlay.pixels.data() + y*r.width(),
                        surface.pixels.data() + (y+r.y0)*surface.width + r.x0, r.width());
        ui.drawMiniMap(surface, navContentBounds, canvas.camera);
        miniMapVisible = true;
    }

    void restoreNavigationMap() {
        if (!miniMapVisible) return;
        miniMapVisible = false;
        const auto r = ui.miniMapRect().clipped(surface.width, surface.height);
        for (int y = 0; y < r.height(); ++y)
            std::memcpy(surface.pixels.data() + (y+r.y0)*surface.width + r.x0,
                        mapUnderlay.pixels.data() + y*r.width(), r.width());
    }

    Vec2 origin, last, anchor, gestureStart, startPoint, holdAnchor;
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

    std::string unusedName() const {
        std::error_code ec;
        for (int i = 1;; ++i) {
            auto name = "notebook_" + std::to_string(i);
            if (name != current && !std::filesystem::exists(data + "/" + name + ".inkc", ec) &&
                !std::filesystem::exists(data + "/" + name + ".indb", ec))
                return name;
        }
    }

    // While editing, the workspace owns the active canvas. Return it to its
    // page for document operations, then take the selected page back.
    template<class Operation>
    auto withDocument(Operation operation) {
        document.activePage()->canvas = std::move(canvas);
        auto result = operation(document);
        canvas = std::move(document.activePage()->canvas);
        return result;
    }

    void queueSave() {
        AsyncSaver::TextFiles texts{{data + "/last-board", current}};
        if (rememberPen) {
            texts.push_back({data + "/digitizer", "1"});
            rememberPen = false;
        }
        saver.enqueue(documentPath(), withDocument(Storage::snapshotDocument), thumbPath(), std::move(texts));
        saved = true;
        canvas.dirty_flag = document.dirty = false;
    }

    void saveFailed() {
        canvas.dirty_flag = true;
        ui.panel = Controls::Panel::None;
        ui.hidden = false;
        ui.hint = "Save failed. Check the reader's free space and try again.";
        expire = 0;
        rebuildFull();
    }

    void activateBoard(std::string name, NotebookDocument next, bool persisted) {
        current = std::move(name);
        document = std::move(next);
        canvas = std::move(document.activePage()->canvas);
        saved = persisted;
        ui.tool = art::Pen;
        ui.confirmClear = false;
        ui.confirmDeleteId.clear();
        if (saved) Storage::writeTextAtomic(data + "/last-board", current);
    }

    bool loadBoard(const std::string& name) {
        NotebookDocument next;
        if (!Storage::openBoard(data + "/" + name, next)) return false;
        activateBoard(name, std::move(next), true);
        return true;
    }

    const Stroke* activeStroke() const {
        return mode == Mode::Ink || mode == Mode::Shape ? &stroke : nullptr;
    }

    RefreshKind renderCanvas(const RectI& clip) {
        return canvas.render(surface, clip, activeStroke());
    }

    void overlay() {
        if (ui.panel == Controls::Panel::Document) {
            ui.pageNumber = document.active + 1;
            ui.pageCount = document.pageCount();
            ui.layerCount = canvas.layers.size();
            if (const auto* layer = canvas.findLayer(canvas.activeLayerId)) {
                ui.layerNumber = size_t(layer - canvas.layers.data()) + 1;
                ui.layerVisible = layer->visible;
                ui.layerLocked = layer->locked;
            }
        }
        ui.canUndo = canvas.canUndo();
        ui.canRedo = canvas.canRedo();
        ui.showWhisper = !activeStroke() && canvas.strokeCount() == 0 && canvas.items.empty();
        if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection() && !lasso.cached)
            DraftController::drawHandles(surface, selectionBox(canvas.selectionBounds()), surface.height, false);
        ui.draw(surface, canvas.camera.zoom, canvas.bg_template, current);
    }

    void clearMiniMap() {
        if (!miniMapVisible) return;
        restoreNavigationMap();
        pending.merge(RefreshKind::Fast, ui.miniMapRect().clipped(surface.width, surface.height));
    }

    void setBadgeHidden(bool hide, bool deferRefresh = false) {
        if (!hide) badgeShowAt = 0;
        if (!ui.hidden || ui.badgeHidden == hide) return;
        RectI br = ui.badgeRect().expanded(14).clipped(surface.width, surface.height);
        ui.badgeHidden = hide;
        renderCanvas(br);
        if (!hide) overlay();
        // Use Handwrite (DU) for the 1-bit badge to stay out of A2.
        if (deferRefresh) deferredUi.include(br);
        else pending.merge(RefreshKind::Handwrite, br);
    }

    void dismissToolsForDrawing() {
        const auto dock = ui.dockRect();
        const auto panel = ui.panelRect(ui.panel);
        ui.panel = Controls::Panel::None;
        ui.hidden = true;
        ui.badgeHidden = true;
        renderCanvas(dock);
        deferredUi.include(dock);
        if (!panel.empty()) {
            renderCanvas(panel);
            deferredPanel.include(panel);
        }
        // Rebuild hit targets and native labels for the remaining overlay.
        overlay();
    }

    // The dragged button is black and white, so it moves with Handwrite (DU) updates,
    // the panel's quickest path and the one ink uses. Every sample moves the target;
    // the screen gets at most one frame per kBadgeFrameMs. The drop repaints the whole
    // trail in grayscale.
    static constexpr int64_t kBadgeFrameMs = 40;

    void moveBadge(Vec2 pos) {
        ui.badgeDragPos = pos;
        badgeMovePending = true;
    }

    void paintBadgeMove(int64_t now) {
        if (mode != Mode::BadgeDrag || !badgeMovePending || now < nextBadgeFrame) return;
        badgeMovePending = false;
        nextBadgeFrame = now + kBadgeFrameMs;
        RectI dirty = badgeShown;
        badgeShown = ui.badgeRect().expanded(14);
        dirty.include(badgeShown);
        dirty = dirty.clipped(surface.width, surface.height);
        badgeTrail.include(dirty);
        canvas.render(surface, dirty);
        overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    void dropBadge() {
        badgeMovePending = false;
        RectI dirty = badgeTrail;
        dirty.include(badgeShown);
        badgeTrail = {};
        ui.dropBadge();
        dirty.include(ui.badgeRect().expanded(14));
        dirty = dirty.clipped(surface.width, surface.height);
        canvas.render(surface, dirty);
        overlay();
        pending.merge(RefreshKind::Partial, dirty);
        char pos[32];
        std::snprintf(pos, sizeof(pos), "%s %.4f", ui.badgeLeft ? "left" : "right", double(ui.badgeY));
        Storage::writeTextAtomic(data + "/badge-pos", pos);
    }

    void showBubble(std::string msg, int64_t now, int64_t durationMs = 2600) {
        ui.hint = std::move(msg);
        expire = (durationMs > 0) ? (now + durationMs) : 0;
        refreshHintBand();
    }

    void clearBubble() {
        expire = 0;
        if (ui.hint.empty()) return;
        ui.hint.clear();
        refreshHintBand();
    }

    RectI whisperBand() const {
        return {0, std::max(0, surface.height - ui.hintBandHeight()), surface.width, surface.height};
    }

    void refreshHintBand() {
        RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
        renderCanvas(topBand);
        // Clear the bubble from the buffer used to restore shape previews.
        if ((mode == Mode::Shape || awaitingEnd) && background.width == surface.width && background.height == surface.height)
            canvas.render(background, topBand);
        overlay();
        hintRefresh.include(topBand);
    }

    void releaseButton(int64_t now) {
        mode = Mode::Idle;
        if (tooltipShown) {
            tooltipShown = false;
            expire = now + 2200; // Give the tooltip time to be read after lift.
            return;
        }
        if (now - downTime < 650) execute(touchAction);
    }

    void adjustWidth(float x) {
        int value = ui.widthAt(x);
        if (value == ui.halfPixels) return;
        ui.halfPixels = value;
        ui.drawWidthPreview(surface);
        pending.merge(RefreshKind::Fast, ui.widthArea());
    }

    void toggleTools() {
        execute(ui.hidden ? int(Controls::CornerToggle) : int(Controls::Hide));
    }

    void clearAnchor() {
        if (!awaitingEnd) return;
        restorePreview();
        pending.merge(RefreshKind::Fast, preview);
        preview = {};
        awaitingEnd = false;
    }

    std::string title(const std::string& id) const {
        std::string text;
        std::ifstream in(data + "/" + id + ".title", std::ios::binary);
        if (in) {
            text.resize(256);
            in.read(text.data(), static_cast<std::streamsize>(text.size()));
            text.resize(static_cast<size_t>(in.gcount()));
        }
        if (!text.empty()) return text;
        return id.starts_with("notebook_") ? "Note " + id.substr(9) : id;
    }

    std::string noteMeta(const std::string& id) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto sz = fs::file_size(data + "/" + id + ".indb", ec);
        if (ec) sz = fs::file_size(data + "/" + id + ".inkc", ec);
        std::string sizeStr;
        if (!ec) {
            if (sz < 1024) sizeStr = std::to_string(sz) + " B";
            else if (sz < 1024 * 1024) sizeStr = std::to_string((sz + 512) / 1024) + " KB";
            else {
                char buf[24];
                std::snprintf(buf, sizeof(buf), "%.1f MB", double(sz) / (1024.0 * 1024.0));
                sizeStr = buf;
            }
        }
        if (id == current) return sizeStr.empty() ? "Open" : ("Open, " + sizeStr);
        return sizeStr;
    }

    void listNotes() {
        ui.notes.clear();
        ui.page = 0;
        for (auto& id : Storage::listNotebooks(data)) {
            if (id == current) ui.page = int(ui.notes.size()) / Controls::notesPageSize;
            ui.notes.push_back({id, title(id), noteMeta(id), {}});
        }
        loadVisibleThumbnails();
    }

    void loadVisibleThumbnails() {
        size_t first = size_t(ui.page) * Controls::notesPageSize;
        for (size_t i = 0; i < ui.notes.size(); ++i) {
            auto& row = ui.notes[i];
            if (i < first || i >= first + Controls::notesPageSize) row.thumb.reset();
            else if (!row.thumb) row.thumb = Storage::loadThumbnail(data + "/" + row.id + ".thumb");
        }
    }

    bool switchBoard(const std::string& name, bool create) {
        if (!forceSave()) return false;
        if (!create) {
            if (loadBoard(name)) return true;
            ui.hint = "Could not read note.";
            return false;
        }
        NotebookDocument next;
        next.activePage()->canvas.bg_template = canvas.bg_template;
        if (!Storage::saveDocument(data + "/" + name + ".indb", next)) {
            ui.hint = "Could not create note.";
            return false;
        }
        activateBoard(name, std::move(next), true);
        ui.hint = "Created " + title(current);
        expire = lastInput + 1600;
        return true;
    }

    void openNextValidOrFallback() {
        for (const auto& name : Storage::listNotebooks(data))
            if (loadBoard(name)) return;
        activateBoard(unusedName(), {}, false);
        forceSave();
    }

    void listImages() {
        namespace fs = std::filesystem;
        ui.files.clear();
        ui.page = 0;
        fs::path home(data);
        std::error_code ec;
        fs::create_directories(home / "Images", ec);
        std::vector<fs::path> folders{home / "Images", home};
        if (home.filename() == "InkCanvas")
            for (auto name : {"Downloads", "My pictures", "Photo"})
                folders.push_back(home.parent_path() / name);
        for (auto& dir : folders) {
            size_t start = ui.files.size();
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                if (ui.files.size() >= 1000) break;
                auto p = it->path();
                if (classifyImport(p.native()) == ImportKind::Unknown) continue;
                std::error_code err;
                if (it->is_regular_file(err))
                    ui.files.push_back({dir.filename().string() + " / " + p.filename().string(), p.string()});
            }
            std::sort(ui.files.begin() + start, ui.files.end(),
                      [](const auto& a, const auto& b) { return a.name < b.name; });
        }
        ui.panel = Controls::Panel::Images;
    }

    void startDraft(BoardItem item, size_t index) {
        int canvasH = surface.height;
        draft.begin(std::move(item), index, canvas.items.size(), surface.width, canvasH, canvas.camera);
        ui.existing = draft.existing;
        ui.textItem = !draft.item.text.empty();
        ui.panel = Controls::Panel::Place;
        ui.hidden = false;
        ui.hint.clear();
    }

    void paintDraft(bool wireframeMode = false) {
        bool useWire = wireframeMode && draft.item.text.empty();
        RectI changed = draft.paint(surface, background, canvas.camera, surface.height, useWire, lastInput);
        if (changed.empty()) return;
        if (ui.overChrome(changed)) overlay();
        pending.merge(useWire ? RefreshKind::Handwrite
                              : (wireframeMode ? RefreshKind::Fast : RefreshKind::Partial),
                      changed);
    }

    RectI selectionBox(const RectF& bounds) const {
        auto a = canvas.camera.worldToScreen(bounds.x0, bounds.y0);
        auto b = canvas.camera.worldToScreen(bounds.x1, bounds.y1);
        return {int(std::floor(a.x)), int(std::floor(a.y)), int(std::ceil(b.x)), int(std::ceil(b.y))};
    }

    bool startLassoTransform(Vec2 pos) {
        RectF bounds = canvas.selectionBounds();
        RectI box = selectionBox(bounds);
        RectI center{box.x0 + box.width() / 4, box.y0 + box.height() / 4,
                     box.x1 - box.width() / 4, box.y1 - box.height() / 4};
        auto corner = center.contains(int(pos.x), int(pos.y)) ? DraftController::Corner::None :
                      DraftController::hitCorner(pos, box);
        if (corner == DraftController::Corner::None && !box.expanded(20).contains(int(pos.x), int(pos.y)))
            return false;
        lasso = {};
        lasso.bounds = bounds;
        if (corner != DraftController::Corner::None) {
            lasso.anchor = DraftController::oppositeCorner(corner, bounds);
            lasso.diagonal = Vec2{int(corner) & 1 ? bounds.x1 : bounds.x0,
                                  int(corner) & 2 ? bounds.y1 : bounds.y0} - lasso.anchor;
        }
        origin = last = pos;
        mode = Mode::LassoDrag;
        return true;
    }

    void paintLasso(int64_t now) {
        if (mode != Mode::LassoDrag || !lasso.dirty || now < lasso.nextPaint) return;
        RectI changed;
        if (!lasso.cached) {
            // Erase the source selection once. Then only restore and draw the outline.
            changed = selectionBox(lasso.bounds).expanded(DraftController::kWireRefreshPad)
                          .clipped(surface.width, surface.height);
            canvas.render(surface, changed, nullptr, -1, false, true);
            lasso.cached = true;
            overlay();
            background = surface;
        }
        auto box = selectionBox(lasso.transformed());
        auto dirty = box.expanded(DraftController::kWireRefreshPad).clipped(surface.width, surface.height);
        DraftController::drawHandles(surface, lasso.wireBox, surface.height, true, &background);
        lasso.wireBox = box;
        DraftController::drawHandles(surface, box, surface.height, true);
        changed.include(lasso.painted);
        changed.include(dirty);
        lasso.swept.include(changed);
        lasso.painted = dirty;
        lasso.dirty = false;
        lasso.nextPaint = now + 24;
        pending.merge(RefreshKind::Handwrite, changed);
    }

    void itemAction(int action) {
        using C = Controls;
        if (action == C::EditText) {
            askText(PromptCanvasLabel, "Edit text", draft.item.text, 120);
            return;
        }
        if (action == C::Accept || (action == C::Remove && ui.existing)) {
            if (!canvas.changeItem(draft.index, action == C::Accept ? &draft.item : nullptr)) {
                ui.hint = "This note is full. Try a smaller image or a new note.";
                rebuildFull();
                return;
            }
        } else if (action != C::Cancel) {
            return;
        }
        draft.reset();
        ui.panel = C::Panel::None;
        ui.hint.clear();
        ui.tool = art::Pen;
        rebuildFull();
    }

    // ############################################
    // ##  Toolbar taps and note actions         ##
    // ############################################
    void editDocument(int action, RectI dirty) {
        using C = Controls;
        ui.panel = C::Panel::Document;
        bool repaintPage = false;
        const auto* layer = canvas.findLayer(canvas.activeLayerId);
        if (!layer) return;
        switch (action) {
            case C::DocumentPagePrev:
            case C::DocumentPageNext: {
                bool next = action == C::DocumentPageNext;
                if (next ? document.active + 1 >= document.pageCount() : !document.active) {
                    ui.hint = next ? "At the last page" : "At the first page";
                    break;
                }
                size_t target = next ? document.active + 1 : document.active - 1;
                repaintPage = withDocument([&](auto& doc) { return doc.switchTo(target); });
                break;
            }
            case C::DocumentAddPage:
                repaintPage = withDocument([](auto& doc) { return doc.addPage() != nullptr; });
                if (!repaintPage) ui.hint = "Notebook has reached the page limit.";
                break;
            case C::DocumentLayerPrev:
            case C::DocumentLayerNext: {
                size_t i = size_t(layer - canvas.layers.data());
                bool next = action == C::DocumentLayerNext;
                if (next ? i + 1 >= canvas.layers.size() : !i)
                    ui.hint = next ? "At the last layer" : "At the first layer";
                else canvas.setActiveLayer(canvas.layers[next ? i+1 : i-1].id);
                break;
            }
            case C::DocumentAddLayer:
                if (!canvas.addLayer()) ui.hint = "Page has reached the layer limit.";
                break;
            case C::DocumentToggleLayerVisible:
                repaintPage = canvas.setLayerVisible(layer->id, !layer->visible);
                break;
            case C::DocumentToggleLayerLocked:
                canvas.setLayerLocked(layer->id, !layer->locked);
                break;
        }
        if (!ui.hint.empty()) expire = lastInput + 1800;
        if (repaintPage) {
            rebuildFull();
            return;
        }
        dirty.include(ui.chromeRect(ui.panel));
        renderCanvas(dirty);
        overlay();
        pending.merge(RefreshKind::Partial, dirty);
    }

    void execute(int action) {
        if (action == Controls::DismissHint) {
            clearBubble();
            return;
        }
        if (placing() || ui.panel == Controls::Panel::Pick) {
            itemAction(action);
            return;
        }
        if (awaitingEnd) {
            clearAnchor();
            if (action == art::Undo || action == ui.tool) return;
        }
        using Panel = Controls::Panel;
        bool hadHint = !ui.hint.empty();
        Panel old = ui.panel;
        RectI oldChrome = ui.chromeRect(old);
        ui.panel = Panel::None;
        ui.hint.clear();
        expire = 0;

        if (hadHint) {
            RectI band{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
            renderCanvas(band);
            hintRefresh.include(band);
        }
        if (old == Panel::Lasso) {
            if (action != Controls::LassoDup && action != Controls::LassoDelete) {
                // Clear the selection box before switching tools.
                canvas.clearSelection();
                rebuildFull();
                if (action == Controls::LassoDone || action == Controls::Cancel || action < 0) return;
            }
            if (action == Controls::LassoDup) {
                bool duplicated = canvas.duplicateSelection({36.0f / canvas.camera.zoom, 36.0f / canvas.camera.zoom});
                ui.panel = Controls::Panel::Lasso;
                ui.hint = duplicated ? "Selection duplicated" : "Too many items or image pixels to duplicate.";
                expire = lastInput + 1800;
                rebuildFull();
                return;
            }
            if (action == Controls::LassoDelete) {
                canvas.deleteSelection();
                ui.panel = Controls::Panel::None;
                ui.hint = "Selection deleted";
                expire = lastInput + 1800;
                rebuildFull();
                return;
            }
        }

        if (ui.hidden && (action == Controls::CornerToggle || action == art::Menu)) {
            ui.hidden = false;
            ui.badgeHidden = false;
            RectI dirty = oldChrome;
            dirty.include(ui.chromeRect(ui.panel));
            canvas.render(surface, dirty);
            overlay();
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }

        if (action >= Controls::File && action < Controls::File + Controls::pageSize) {
            size_t idx = size_t(ui.page * Controls::pageSize + action - Controls::File);
            if (idx < ui.files.size()) {
                if (host_ && host_->presentImmediate) {
                    ui.hint = "Opening file...";
                    rebuildFull(RefreshKind::Fast);
                    flushNow();
                }
                const auto kind = classifyImport(ui.files[idx].path);
                if (kind == ImportKind::Image) {
                    auto img = importImage(ui.files[idx].path);
                    if (img) startDraft({{}, 1.0f, {}, img}, canvas.items.size());
                    else ui.hint = "Could not open the image. Try a smaller PNG, JPG or BMP.";
                } else if (kind == ImportKind::Page) {
                    Canvas imported;
                    if (Storage::loadNotebook(ui.files[idx].path, imported)) {
                        std::string name = ui.files[idx].name;
                        if (name.rfind(" / ") != std::string::npos)
                            name = name.substr(name.rfind(" / ") + 3);
                        bool added = withDocument([&](auto& doc) {
                            return doc.addPage(std::move(imported), name) != nullptr;
                        });
                        ui.hint = added ? "Imported " + name + " as a page." : "Could not add a page.";
                    } else {
                        ui.hint = "Could not read the .inkc note.";
                    }
                } else if (kind == ImportKind::Notebook) {
                    NotebookDocument imported;
                    if (Storage::loadDocument(ui.files[idx].path, imported)) {
                        if (!forceSave()) return;
                        activateBoard(unusedName(), std::move(imported), false);
                        if (!forceSave()) return;
                        ui.hint = "Imported as a new notebook.";
                    } else {
                        ui.hint = "Could not read the .indb document.";
                    }
                } else if (kind == ImportKind::PdfReference) {
                    if (withDocument([&](auto& doc) {
                            return doc.addPDFAnnotation(ui.files[idx].path, 0, doc.active + 1);
                        })) {
                        ui.hint = "PDF attached for annotation; layout is not imported.";
                        canvas.dirty_flag = true;
                    } else {
                        ui.hint = "Could not attach PDF annotation.";
                    }
                } else {
                    ui.hint = "Unsupported import format.";
                }
            }
            rebuildFull();
            return;
        }

        if (action >= Controls::DeleteRow) {
            int idx = action - Controls::DeleteRow;
            if (idx >= 0 && idx < int(ui.notes.size()) && ui.notes.size() > 1) {
                std::string targetId = ui.notes[idx].id;
                if (ui.confirmDeleteId != targetId) {
                    ui.confirmDeleteId = targetId;
                    ui.panel = Panel::Menu;
                    overlay();
                    pending.merge(RefreshKind::Fast, ui.chromeRect(Panel::Menu));
                    if (hadHint) refreshHintBand();
                    return;
                }
                ui.confirmClear = false;
                ui.confirmDeleteId.clear();
                bool deletingCurrent = (targetId == current);
                saver.flush(); // Drain queued saves before deleting the file.
                if (!Storage::deleteNotebook(data, targetId))
                    ui.hint = "Could not delete note.";
                else if (deletingCurrent)
                    openNextValidOrFallback();
                listNotes();
                ui.panel = Panel::Menu;
            }
            rebuildFull();
            return;
        }
        // Tapping elsewhere cancels a pending confirmation.
        if (action != Controls::ClearCanvas) ui.confirmClear = false;
        ui.confirmDeleteId.clear();

        if (action >= Controls::RenameRow) {
            int idx = action - Controls::RenameRow;
            if (idx >= 0 && idx < int(ui.notes.size())) {
                renameTarget = ui.notes[idx].id;
                ui.panel = Panel::Menu;
                if (!askText(PromptNoteTitle, "Rename note", title(renameTarget), 48)) {
                    ui.panel = Panel::None;
                    ui.hint = "Keyboard unavailable.";
                }
                RectI dirty = oldChrome;
                dirty.include(ui.chromeRect(ui.panel));
                canvas.render(surface, dirty);
                overlay();
                pending.merge(RefreshKind::Fast, dirty);
            }
            return;
        }

        if (action >= Controls::Note) {
            int idx = action - Controls::Note;
            if (idx >= 0 && idx < int(ui.notes.size()) && ui.notes[idx].id != current &&
                switchBoard(ui.notes[idx].id, false)) {
                ui.hint = "Opened " + title(current);
                expire = lastInput + 2200;
            }
            rebuildFull();
            return;
        }

        if (action >= Controls::Paper && action < Controls::Paper + 5) {
            canvas.bg_template = TemplateType(action - Controls::Paper);
            canvas.dirty_flag = true;
            if (const char* pName = Controls::actionTooltip(action)) {
                ui.hint = pName;
                expire = lastInput + 2200;
            }
            rebuildFull();
            return;
        }

        // Keep the brush panel open so the new stroke preview is visible.
        if (action >= Controls::BrushFineliner && action <= Controls::Shade5) {
            if (action == Controls::BrushFineliner)   ui.activeBrush = ToolType::Fineliner;
            if (action == Controls::BrushFountain)    ui.activeBrush = ToolType::Fountain;
            if (action == Controls::BrushPencil)      ui.activeBrush = ToolType::Pencil;
            if (action == Controls::BrushMarker)      ui.activeBrush = ToolType::Marker;
            if (action == Controls::BrushHighlighter) ui.activeBrush = ToolType::Highlighter;
            if (action >= Controls::Shade0 && action <= Controls::Shade5)
                ui.inkShade = Controls::kShades[action - Controls::Shade0];
            ui.tool = art::Pen;
            ui.panel = Panel::Brushes;
            if (action >= Controls::BrushFineliner && action <= Controls::BrushHighlighter) {
                if (const char* bName = Controls::actionTooltip(action))
                    showBubble(bName, lastInput, 2200);
            }
            overlay();
            pending.merge(RefreshKind::Fast, ui.chromeRect(Panel::Brushes));
            return;
        }

        if (action >= Controls::ShapeLine && action <= Controls::ShapeAxes) {
            ui.activeShape = static_cast<ShapeKind>(action - Controls::ShapeLine);
            ui.tool = art::Line;
            if (const char* sName = Controls::actionTooltip(action)) {
                ui.hint = std::string(sName) + ": drag or tap two points";
                expire = lastInput + 2400;
            }
            canvas.render(surface, oldChrome);
            if (!ui.hint.empty()) {
                RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
                renderCanvas(topBand);
                hintRefresh.include(topBand);
            }
            overlay();
            pending.merge(RefreshKind::Fast, oldChrome);
            return;
        }

        switch (action) {
            case art::Pen:
                if (ui.tool == art::Pen && old != Panel::Brushes) ui.panel = Panel::Brushes;
                ui.tool = art::Pen;
                break;
            case art::Erase:
                if (ui.tool == art::Erase && old != Panel::Eraser) ui.panel = Panel::Eraser;
                ui.tool = art::Erase;
                break;
            case art::Circle:
                if (old != Panel::Shapes) ui.panel = Panel::Shapes;
                break;
            case art::Plus:
                if (old != Panel::Insert && old != Panel::Images) ui.panel = Panel::Insert;
                break;
            case art::Zoom:
                if (old != Panel::Scale) ui.panel = Panel::Scale;
                break;
            case art::Move:
                ui.tool = (ui.tool == art::Move) ? art::Pen : art::Move;
                break;
            case art::Gear:
                if (old != Panel::Settings) ui.panel = Panel::Settings;
                break;
            case Controls::DocumentOpen:
                ui.panel = Panel::Document;
                break;
            case Controls::DocumentPagePrev:
            case Controls::DocumentPageNext:
            case Controls::DocumentAddPage:
            case Controls::DocumentLayerPrev:
            case Controls::DocumentLayerNext:
            case Controls::DocumentAddLayer:
            case Controls::DocumentToggleLayerVisible:
            case Controls::DocumentToggleLayerLocked:
                editDocument(action, oldChrome);
                return;
            case art::Menu:
                if (old != Panel::Menu && forceSave()) {
                    listNotes();
                    ui.panel = Panel::Menu;
                }
                break;
            case Controls::WholeErase:
            case Controls::BrushErase:
                ui.brushErase = (action == Controls::BrushErase);
                Storage::writeTextAtomic(data + "/brush-eraser", ui.brushErase ? "1" : "0");
                ui.tool = art::Erase;
                ui.hint = ui.brushErase ? "Brush eraser" : "Stroke eraser";
                expire = lastInput + 2200;
                break;
            case Controls::FingerDrawsToggle:
                fingerPrefSet = true;
                ui.fingerDraws = !ui.fingerDraws;
                Storage::writeTextAtomic(data + "/finger-draws", ui.fingerDraws ? "1" : "0");
                ui.panel = Panel::Settings;
                ui.hint = ui.fingerDraws ? "Finger drawing on" : "Finger drawing off";
                expire = lastInput + 2400;
                break;
            case Controls::AddText:
                if (!askText(PromptCanvasLabel, "Add text", "", 120))
                    ui.hint = "Keyboard unavailable.";
                break;
            case Controls::AddImage:
                listImages();
                break;
            case Controls::ImagePrev:
            case Controls::ImageNext:
                ui.page += (action == Controls::ImagePrev) ? -1 : 1;
                ui.panel = Panel::Images;
                break;
            case Controls::SelectItem:
                ui.panel = Panel::Pick;
                ui.hint = "Tap to edit, or loop around ink, text or images.";
                expire = lastInput + 2600;
                break;
            case Controls::ClearCanvas:
                if (canvas.strokeCount() == 0 && canvas.items.empty()) {
                    ui.panel = Panel::Eraser;
                    ui.hint = "Canvas is already empty";
                    expire = lastInput + 1600;
                    break;
                }
                if (!ui.confirmClear) {
                    ui.confirmClear = true;
                    ui.panel = Panel::Eraser;
                    overlay();
                    pending.merge(RefreshKind::Fast, ui.chromeRect(Panel::Eraser));
                    if (hadHint) refreshHintBand();
                    return;
                }
                ui.confirmClear = false;
                canvas.clearAll(true);
                ui.panel = Panel::None;
                ui.hint = "Canvas cleared. Tap with two fingers to undo.";
                expire = lastInput + 2600;
                rebuildFull();
                return;
            case art::Undo:
            case art::Redo: {
                bool redo = (action == art::Redo);
                auto bounds = canvas.historyBounds(redo);
                bool changed = redo ? canvas.redo() : canvas.undo();
                if (changed && bounds.empty()) {
                    rebuildFull();
                    return;
                }
                if (old != Panel::None || hadHint) {
                    if (changed) {
                        ui.hint = redo ? "Redone" : "Undone";
                        expire = lastInput + 1400;
                    }
                    break;
                }
                if (changed) {
                    auto dirty = screenBounds(bounds);
                    canvas.render(surface, dirty);
                    if (!ui.hidden) {
                        RectI dockStrip = ui.dockRect();
                        canvas.render(surface, dockStrip);
                        overlay();
                        dirty.include(dockStrip);
                    }
                    pending.merge(RefreshKind::Fast, dirty);
                    showBubble(redo ? "Redone" : "Undone", lastInput, 1400);
                }
                return;
            }
            case art::Fit: {
                canvas.fitContent(surface.width, surface.height, 70);
                canvas.dirty_flag = true;
                break;
            }
            case Controls::Smaller:
            case Controls::Actual:
            case Controls::Larger:
                canvas.camera.zoomAt(surface.width * 0.5f, surface.height * 0.5f,
                                     action == Controls::Actual  ? (1.0f / canvas.camera.zoom)
                                     : action == Controls::Smaller ? 0.8f : 1.25f);
                canvas.camera.constrainToWorld(surface.width, surface.height);
                canvas.dirty_flag = true;
                if (action != Controls::Actual) ui.panel = Panel::Scale;
                break;
            case Controls::Refresh:
                rebuildFull(RefreshKind::Full);
                return;
            case Controls::Guide:
                ui.hint = "Pan or pinch with two fingers. Tap with two to undo, three to redo. Corner opens tools.";
                expire = lastInput + 4000;
                break;
            case Controls::Hide:
                ui.hidden = true;
                ui.badgeHidden = false;
                break;
            case Controls::Previous:
            case Controls::Next:
                ui.page += (action == Controls::Previous) ? -1 : 1;
                loadVisibleThumbnails();
                ui.panel = Panel::Menu;
                break;
            case Controls::New:
                switchBoard(unusedName(), true);
                break;
            case Controls::Export: {
                if (host_ && host_->presentImmediate) {
                    ui.hint = "Exporting...";
                    rebuildFull(RefreshKind::Fast);
                    flushNow();
                }
                canvas.render(surface, {0, 0, surface.width, surface.height});
                auto base = data + "/" + current;
                bool ok = (document.pages.size() > 1
                              ? withDocument([&](const auto& doc) {
                                    return Storage::exportDocumentPDF(base + ".pdf", doc);
                                })
                              : Storage::exportPDF(base + ".pdf", canvas)) &&
                          Storage::exportSVG(base + ".svg", canvas) &&
                          Storage::exportPNG(base + ".png", surface);
                ui.hint = ok ? "Saved PDF, SVG and PNG" : "Could not export the note.";
                expire = lastInput + 2800;
                break;
            }
            case Controls::Leave:
                if (old != Panel::ConfirmExit) {
                    ui.panel = Panel::ConfirmExit;
                    break;
                }
                if (forceSave()) exitApp();
                return;
            default:
                break;
        }

        // Redraw just the dock and panel, leaving distant strokes alone.
        if (!hadHint && ui.hint.empty() &&
            action != Controls::New && action != art::Fit &&
            action != Controls::Smaller && action != Controls::Actual && action != Controls::Larger) {
            RectI dirty = oldChrome;
            dirty.include(ui.chromeRect(ui.panel));
            canvas.render(surface, dirty);
            overlay();
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }
        rebuildFull();
    }

    void contact(const PointerSample& p, bool pen) {
        Vec2 pos{p.x, p.y};
        if (mode == Mode::DragItem) {
            draft.updateMove(pos, surface.width, surface.height, canvas.camera);
            return;
        }
        if (mode == Mode::ResizeItem) {
            draft.updateResize(pos, surface.width, surface.height, canvas.camera);
            return;
        }
        if (mode == Mode::LassoDraw) {
            if ((pos - last).lengthSq() < 16.0f) return;
            Vec2 wp = canvas.camera.screenToWorld(pos.x, pos.y);
            lassoWorld.push_back(wp);
            RectI dirty = surface.drawCapsule(last.x, last.y, 1.5f, pos.x, pos.y, 1.5f, 80).expanded(2).clipped(surface.width, surface.height);
            preview.include(dirty);
            pending.merge(RefreshKind::Handwrite, dirty);
            last = pos;
            return;
        }
        if (mode == Mode::LassoDrag) {
            if ((pos - last).lengthSq() < (lasso.cached || lasso.dirty ? 1.0f : 4.0f)) return;
            last = pos;
            Vec2 delta = (pos - origin) / canvas.camera.zoom;
            if (float lenSq = lasso.diagonal.lengthSq(); lenSq > 0) {
                float span = std::max(lasso.bounds.width(), lasso.bounds.height()) * canvas.camera.zoom;
                float minScale = std::min(1.0f, DraftController::kMinScreenDim / span);
                float maxScale = std::max(1.0f, 3.0f * std::max(surface.width, surface.height) / span);
                auto d = lasso.diagonal;
                lasso.scale = std::clamp(1.0f + (delta.x * d.x + delta.y * d.y) / lenSq, minScale, maxScale);
            } else {
                lasso.delta = delta;
            }
            lasso.dirty = true;
            return;
        }
        if (mode == Mode::Button || mode == Mode::Ignore) return;
        if (mode == Mode::Sliding) { adjustWidth(pos.x); return; }
        if (mode == Mode::TouchButton) {
            if ((pos - origin).lengthSq() > 625) mode = Mode::Ignore;
            return;
        }
        if (mode == Mode::BadgeDrag) {
            moveBadge(pos);
            return;
        }

        if (mode == Mode::Idle) {
            downTime = lastInput;
            int action = ui.hit(pos);
            // The badge reappears shortly after a stroke; keep its target live meanwhile.
            if (action < 0 && badgeShowAt && ui.hidden && ui.badgeHidden && ui.panel == Controls::Panel::None &&
                ui.badgeRect().expanded(12).contains(int(pos.x), int(pos.y)))
                action = Controls::CornerToggle;

            const bool onDock = ui.dockRect().contains(int(pos.x), int(pos.y));
            if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection() && !onDock) {
                if (startLassoTransform(pos)) return;
                if (!pen) {
                    mode = Mode::TouchHold;
                    return;
                }
                canvas.clearSelection();
                ui.panel = Controls::Panel::None;
                rebuildFull();
                mode = Mode::Ignore;
                return;
            }

            if ((placing() || ui.panel == Controls::Panel::Pick) && !onDock) {
                if (!placing()) {
                    origin = last = pos;
                    lassoWorld.clear();
                    lassoWorld.push_back(canvas.camera.screenToWorld(pos.x, pos.y));
                    preview = {};
                    mode = Mode::LassoDraw;
                    return;
                }
                if (!ui.hint.empty()) {
                    ui.hint.clear();
                    rebuildFull(RefreshKind::Fast);
                }
                if (draft.startInteraction(pos, canvas.camera, pen)) {
                    interactionDraft = draft.item;
                    interactionDraftValid = true;
                    if (draft.activeCorner != DraftController::Corner::None) {
                        mode = Mode::ResizeItem;
                        draft.updateResize(pos, surface.width, surface.height, canvas.camera);
                    } else {
                        mode = Mode::DragItem;
                        draft.updateMove(pos, surface.width, surface.height, canvas.camera);
                    }
                } else {
                    mode = Mode::Ignore;
                }
                return;
            }

            bool onPanel = ui.panelRect(ui.panel).contains(int(pos.x), int(pos.y));
            bool modalPanel = (ui.panel == Controls::Panel::ConfirmExit ||
                               ui.panel == Controls::Panel::Menu ||
                               ui.panel == Controls::Panel::Images);
            if (action >= 0 || onDock || onPanel || modalPanel) {
                if (action == Controls::Slider) {
                    mode = Mode::Sliding;
                    adjustWidth(pos.x);
                } else {
                    origin = pos;
                    mode = Mode::TouchButton;
                    touchAction = action;
                    tooltipShown = false;
                }
                return;
            }

            // A finger that doesn't draw holds until lift: a quick tap dismisses the open
            // panel or toolbar, a second finger pans, and anything else is a resting palm.
            if (!pen && !ui.fingerDraws && ui.tool != art::Move) {
                mode = Mode::TouchHold;
                return;
            }

            if (ui.panel != Controls::Panel::None || !ui.hidden)
                dismissToolsForDrawing();

            badgeShowAt = 0;
            setBadgeHidden(true, true);

            if (ui.tool != art::Move && ui.tool != art::Erase && !StylusClassifier::isEraserOverride(p) &&
                (!canvas.layerVisible(canvas.activeLayerId) || canvas.layerLocked(canvas.activeLayerId))) {
                mode = Mode::Ignore;
                showBubble(canvas.layerLocked(canvas.activeLayerId) ? "Layer locked" : "Layer hidden", lastInput);
                return;
            }
            // A second tap sets the shape's endpoint.
            if (awaitingEnd && !StylusClassifier::isEraserOverride(p)) {
                clearAnchor();
                origin = startPoint;
                last = pos;
                mode = Mode::Shape;
                shapePending = true;
                nextPreview = lastInput + 32;
                return;
            }
            clearAnchor();
            origin = last = pos;

            if (ui.tool == art::Move) {
                navigate(pos, 1.0f, Mode::Pan);
                return;
            }

            if (ui.tool == art::Erase || StylusClassifier::isEraserOverride(p)) {
                mode = Mode::Erase;
                nextErase = 0;
                eraserRingRect = {};
            } else {
                if (ui.showWhisper) {
                    ui.showWhisper = false;
                    renderCanvas(whisperBand());
                }
                stroke = Stroke{};
                stroke.layer_id = canvas.activeLayerId;
                stroke.tool = (ui.tool == art::Line) ? ToolType::Fineliner : ui.activeBrush;
                stroke.base_width = ui.inkWidth();
                stroke.gray = (stroke.tool == ToolType::Highlighter) ? 195 : ui.inkShade;
                stroke.points.reserve(256);
                if (ui.tool == art::Line) {
                    mode = Mode::Shape;
                    background = surface;
                    preview = {};
                    shapePending = false;
                    nextPreview = 0;
                    return;
                }
                mode = Mode::Ink;
                holdAnchor = pos;
                holdStart = lastInput;
                snapped = false;
            }
        }

        if (mode == Mode::Pan) { navigate(pos, 1.0f, Mode::Pan); return; }
        if (mode == Mode::Erase) { erase(pos); return; }

        if (mode == Mode::Ink && snapped) return; // Keep the snapped shape fixed until lift.
        // Ignore subpixel pen jitter while retaining one-pixel reversals.
        float threshold = mode == Mode::Shape ? 1.5f : 1.0f;
        if ((mode == Mode::Shape || !stroke.points.empty()) && (pos - last).lengthSq() < threshold)
            return;
        if (mode == Mode::Ink && (pos - holdAnchor).lengthSq() > 100.0f) {
            holdAnchor = pos;
            holdStart = lastInput;
        }
        if (mode == Mode::Shape) shapePending = true;
        else ink(pos, p.pressure, p.tilt_x, p.tilt_y,
                 p.hardware_time_us > 0 ? p.hardware_time_us : pointerMonotonicUs(p, 0));
        last = pos;
    }

    void ink(Vec2 pos, int pressure, int tiltX = 0, int tiltY = 0, int64_t timestampUs = 0) {
        auto& cam = canvas.camera;
        auto wp = cam.screenToWorld(pos.x, pos.y);
        StrokePoint pt{wp.x, wp.y, uint16_t(std::clamp(pressure, 0, 4095)), 0,
                       int16_t(std::clamp(tiltX, -9000, 9000)),
                       int16_t(std::clamp(tiltY, -9000, 9000)),
                       std::max<int64_t>(0, timestampUs)};
        if (!Storage::saneCoord(wp.x) || !Storage::saneCoord(wp.y)) return;
        auto update = canvas.appendInk(surface, stroke, pt, ui.hidden && ui.badgeHidden && ui.hint.empty());
        if (ui.overChrome(update.rect)) overlay();
        if (update.kind == RefreshKind::Partial) {
            grayInk.include(update.rect);
            if (stroke.points.size() == 1 || lastInput >= nextGrayFrame) flushGrayInk(lastInput);
        } else {
            flushGrayInk(lastInput);
            pending.merge(update.kind, update.rect);
            pending.handwrite = HandwriteMode::Ink;
        }
    }

    void restorePreview() {
        if (!preview.empty())
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height, surface.width, 8, preview);
    }

    void paintPending(int64_t now) {
        if (placing() && draft.dirty && now >= draft.nextPaintMs)
            paintDraft(draft.interacting);
        paintLasso(now);
        previewShape(now);
        if (mode == Mode::Erase && !eraseCenters.empty() && now >= nextErase)
            paintErasure();
        previewNavigation(now);
        paintBadgeMove(now);
    }

    void previewShape(int64_t now) {
        if (mode != Mode::Shape || !shapePending || now < nextPreview) return;
        if (preview.empty() && (last - origin).lengthSq() < 9.0f) return;
        shape(last, true);
        shapePending = false;
        int area = preview.width() * preview.height();
        nextPreview = now + (area > 500000 ? 60 : area > 100000 ? 45 : 32);
    }

    void drawCursor(Vec2 pos) {
        restorePreview();
        RectI dirty = preview;
        int x = int(std::lround(pos.x)), y = int(std::lround(pos.y));
        preview = RectI{x - 15, y - 15, x + 16, y + 16}.clipped(surface.width, surface.height);
        surface.fillRect(x - 12, y - 1, x + 13, y + 2, 0);
        surface.fillRect(x - 1, y - 12, x + 2, y + 13, 0);
        dirty.include(preview);
        if (ui.overChrome(dirty)) overlay();
        pending.merge(RefreshKind::Fast, dirty);
    }

    void shape(Vec2 pos, bool livePreview = false) {
        ShapeBuilder::build(ui.activeShape, origin, pos, canvas.camera, livePreview, stroke.points);
        const RectI previous = preview;
        RectI dirty = previous;
        preview = inkBounds(stroke, canvas.camera).clipped(surface.width, surface.height);
        dirty.include(preview);
        // The snapshot already contains the page below a top-layer preview.
        // On release always composite the exact shape in layer order.
        RefreshKind kind;
        if (livePreview && ui.hidden && ui.hint.empty() && !canvas.layers.empty() &&
            stroke.layer_id == canvas.layers.back().id && background.width == surface.width &&
            background.height == surface.height) {
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height,
                                         surface.width, 8, previous);
            rasterizeStrokeBounded(surface, stroke, canvas.camera, &preview);
            kind = inkRefresh(stroke);
        } else {
            kind = canvas.render(surface, dirty, &stroke);
        }
        if (ui.overChrome(dirty)) overlay();
        pending.merge(livePreview ? kind : RefreshKind::Partial, dirty);
    }

    RectI screenBounds(const RectF& bounds) const { return screenBounds(bounds, canvas.camera); }

    RectI screenBounds(const RectF& bounds, const Camera& view) const {
        if (bounds.empty()) return {};
        auto a = view.worldToScreen(bounds.x0, bounds.y0);
        auto b = view.worldToScreen(bounds.x1, bounds.y1);
        return RectI{int(a.x) - 4, int(a.y) - 4, int(b.x) + 5, int(b.y) + 5}
            .clipped(surface.width, surface.height);
    }

    void erase(Vec2 pos) {
        auto& cam = canvas.camera;
        int steps = std::max(1, int(std::ceil((pos - last).length() / (ui.brushErase ? 6.0f : 12.0f))));
        for (int i = 1; i <= steps; ++i) {
            Vec2 p = last + (pos - last) * (float(i) / float(steps));
            auto world = cam.screenToWorld(p.x, p.y);
            if (eraseCenters.empty() || (world - eraseCenters.back()).lengthSq() > 0)
                eraseCenters.push_back(world);
        }
        last = pos;
    }

    void paintErasure() {
        if (eraseCenters.empty() && eraserRingRect.empty()) return;
        nextErase = lastInput + 12;
        RectI dirty = eraserRingRect;
        if (!eraseCenters.empty()) {
            dirty.include(screenBounds(canvas.eraseBatch(erasure, eraseCenters, 16.0f / canvas.camera.zoom, ui.brushErase)));
            eraseCenters.clear();
        }
        auto kind = dirty.empty() ? RefreshKind::Handwrite : renderCanvas(dirty);

        if (mode == Mode::Erase) {
            int cx = int(std::lround(last.x)), cy = int(std::lround(last.y));
            const int r = 16;
            eraserRingRect = RectI{cx - r - 2, cy - r - 2, cx + r + 3, cy + r + 3}.clipped(surface.width, surface.height);
            constexpr int kN = 16;
            for (int i = 0; i < kN; ++i) {
                float a0 = i * 6.2831853f / kN, a1 = (i + 1) * 6.2831853f / kN;
                surface.drawLineBresenham(cx + int(std::round(std::cos(a0) * r)), cy + int(std::round(std::sin(a0) * r)),
                                          cx + int(std::round(std::cos(a1) * r)), cy + int(std::round(std::sin(a1) * r)), 60);
            }
            dirty.include(eraserRingRect);
        } else {
            eraserRingRect = {};
        }
        if (dirty.empty()) return;
        if (ui.overChrome(dirty)) overlay();
        pending.merge(kind, dirty);
    }

    // ############################################
    // ##  Pan, pinch, repaint                   ##
    // ############################################
    void previewNavigation(int64_t now) {
        if (!navigationPending || now < nextPan) return;
        if (host_ && host_->navigationReady && !host_->navigationReady()) return;
        presentNavigation(now);
    }

    void presentNavigation(int64_t now) {
        auto& cam = canvas.camera;
        int w = surface.width, h = surface.height;
        // The platform separately checks for queued input after a slow update.
        nextPan = now + 20;
        int dx = int(std::lround((renderedCamera.x - cam.x) * cam.zoom));
        int dy = int(std::lround((renderedCamera.y - cam.y) * cam.zoom));
        // Moving the grid changes every screen row even for a single mark.
        // On sparse pages keep the paper fixed until the final grayscale pass.
        if (fixedPaperPreview && (navContentBounds.empty() ||
                (navContentBounds.width() * cam.zoom < w * 0.65f &&
                 navContentBounds.height() * cam.zoom < h * 0.65f))) {
            restoreNavigationMap();
            navigationPending = false;
            RectI dirty = screenBounds(navContentBounds, renderedCamera);
            dirty.include(screenBounds(navContentBounds, cam));
            // The map paints its own background. Don't redraw the gap between
            // it and the marks on every pan frame.
            canvas.renderAt(surface, dirty, cam, nullptr, -1, false, false, &gestureCamera);
            dirty.include(ui.miniMapRect().clipped(w, h));
            paintNavigationMap();
            renderedCamera = cam;
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }
        fixedPaperPreview = false;
        if ((ui.panel != Controls::Panel::None && !selecting()) || !ui.hint.empty() || renderedCamera.zoom != cam.zoom ||
            std::abs(dx) >= w / 2 || std::abs(dy) >= h / 2) {
            navigationPending = false;
            // Skip curves and the dot grid during pinch. Draw both again on lift.
            canvas.render(surface, {0, 0, w, h}, nullptr, -1, true);
            paintNavigationMap();
            if (!ui.hidden) overlay();
            pending.merge(RefreshKind::Fast, {0, 0, w, h});
            renderedCamera = cam;
            renderedFast = true;
            return;
        }
        navigationPending = false;
        if (!dx && !dy) return;
        const Camera target = cam;
        cam = renderedCamera;
        restoreNavigationMap();
        // Remove the badge and toolbar before shifting pixels so they stay in place.
        if (ui.hidden && !ui.badgeHidden) {
            ui.badgeHidden = true;
            RectI br = ui.badgeRect().expanded(14).clipped(w, h);
            if (!br.empty()) canvas.render(surface, br, nullptr, -1, renderedFast);
        }
        if (!ui.hidden) canvas.render(surface, ui.dockRect(), nullptr, -1, renderedFast);
        if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection())
            canvas.render(surface, selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad),
                          nullptr, -1, renderedFast);
        auto* pixels = surface.pixels.data();
        int left = std::max(0, dx), top = std::max(0, dy);
        // A single overlapping copy also wraps pixels into the exposed
        // columns between rows. The strip redraw below replaces those pixels.
        auto* dst = pixels + top * w + left;
        auto* src = pixels + (top - dy) * w + (left - dx);
        std::memmove(dst, src, size_t(h - std::abs(dy)) * w - std::abs(dx));
        // Exposed strips must use the same pixel-aligned camera as the shifted pixels.
        cam.x -= dx / cam.zoom;
        cam.y -= dy / cam.zoom;
        if (dx) canvas.render(surface, dx > 0 ? RectI{0, 0, dx, h} : RectI{w + dx, 0, w, h},
                              nullptr, -1, renderedFast);
        if (dy) {
            int right = w + std::min(dx, 0);
            canvas.render(surface, dy > 0 ? RectI{left, 0, right, dy} : RectI{left, h + dy, right, h},
                          nullptr, -1, renderedFast);
        }
        renderedCamera = cam;
        cam = target;
        paintNavigationMap();
        if (!ui.hidden) overlay();
        pending.merge(RefreshKind::Fast, {0, 0, w, h});
    }

    void navigate(Vec2 center, float distance, Mode type) {
        auto& cam = canvas.camera;
        if (mode != type) {
            const bool continuingNavigation =
                (mode == Mode::Pan || mode == Mode::Pinch) &&
                (type == Mode::Pan || type == Mode::Pinch);
            mode = type;
            if (!continuingNavigation) {
                gestureCamera = cam;
                gestureDirty = canvas.dirty_flag;
                gestureAnchor = anchor;
                gestureAwaitingEnd = awaitingEnd;
                navigationBadgeHiddenBefore = ui.badgeHidden;
            }
            setBadgeHidden(true);
            navContentBounds = canvas.contentBounds();
            if (!continuingNavigation) {
                fixedPaperPreview = ui.hidden && ui.hint.empty() &&
                    (navContentBounds.empty() || (navContentBounds.width() * cam.zoom < surface.width / 2 &&
                                                  navContentBounds.height() * cam.zoom < surface.height / 2));
            }
            zoomUnlocked = false;
            // Preserve the actual preview camera and pending work on pan → pinch.
            if (!continuingNavigation) {
                renderedCamera = cam;
                renderedFast = false;
                nextPan = 0;
                moved = false;
            }
            gestureStart = center;
            downTime = lastInput;
            initialSpan = std::max(1.0f, distance);
            initialZoom = cam.zoom;
            anchor = cam.screenToWorld(center.x, center.y);
            return;
        }
        float change = std::abs(distance - initialSpan);
        if (!moved && !zoomUnlocked && (center - gestureStart).lengthSq() < 81.0f && change < 26.0f) return;
        // A 42 px dead zone keeps ordinary two-finger pans on the memmove path.
        if (!zoomUnlocked && change >= 42.0f) zoomUnlocked = true;
        if (!zoomUnlocked) distance = initialSpan;
        Camera next;
        next.zoom = std::clamp(initialZoom * distance / initialSpan, Camera::kMinZoom, Camera::kMaxZoom);
        next.x = anchor.x - center.x / next.zoom;
        next.y = anchor.y - center.y / next.zoom;
        next.constrainToWorld(surface.width, surface.height);
        if (next.x == cam.x && next.y == cam.y && next.zoom == cam.zoom) return;
        moved = true;
        clearAnchor();
        cam = next;
        canvas.dirty_flag = true;
        navigationPending = true;
    }

    void cancelPreview() {
        grayInk = {};
        clearMiniMap();
        RectI dirty;
        if (mode == Mode::Ink) {
            stroke.recomputeBounds();
            dirty = screenBounds(stroke.bounds);
        } else if (mode == Mode::Shape) {
            dirty = preview;
        } else {
            dirty = {0, 0, surface.width, surface.height};
        }
        eraseCenters.clear();
        shapePending = false;
        canvas.cancelErasure(erasure);
        mode = Mode::Idle;
        stroke = {};
        if (!dirty.empty()) {
            canvas.render(surface, dirty);
            if (!ui.hidden || !ui.hint.empty()) overlay();
            pending.merge(RefreshKind::Partial, dirty);
        }
        setBadgeHidden(false);
    }

    void finish(bool released = false) {
        Mode done = mode;
        if (done == Mode::Ink) flushGrayInk(lastInput);
        mode = Mode::Idle;
        clearMiniMap();
        if (done == Mode::DragItem || done == Mode::ResizeItem) {
            draft.endInteraction();
            paintDraft(false);
            return;
        }
        if (done == Mode::Sliding) {
            Storage::writeTextAtomic(data + "/ink-width", std::to_string(ui.halfPixels));
            return;
        }
        if (done == Mode::BadgeDrag) {
            dropBadge();
            return;
        }
        if (done == Mode::Idle || done == Mode::SystemEdge) return;
        if (done == Mode::TouchButton || done == Mode::TouchHold || done == Mode::Button || done == Mode::Ignore) {
            setBadgeHidden(false);
            return;
        }
        if ((done == Mode::Pinch || done == Mode::Pan) && !moved) {
            setBadgeHidden(false);
            return;
        }
        if (done == Mode::Shape && !shapePending && stroke.points.empty() && preview.empty()) {
            startPoint = origin;
            awaitingEnd = true;
            drawCursor(origin);
            return;
        }
        if (done == Mode::Shape && (shapePending || !stroke.points.empty())) {
            shape(last, false);
            shapePending = false;
        }
        if (done == Mode::LassoDraw) {
            if (released && lassoWorld.size() == 1) {
                for (size_t i = canvas.items.size(); i-- > 0;) {
                    const auto& item = canvas.items[i];
                    if (!canvas.layerVisible(item.layer_id) || canvas.layerLocked(item.layer_id)) continue;
                    if (!item.screen(canvas.camera).expanded(16).contains(int(origin.x), int(origin.y))) continue;
                    lassoWorld.clear();
                    startDraft(item, i);
                    rebuildFull();
                    return;
                }
            }
            RectI oldBox = canvas.hasSelection()
                ? selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad) : RectI{};
            size_t count = canvas.selectByLasso(lassoWorld);
            lassoWorld.clear();
            if (count > 0) {
                ui.panel = Controls::Panel::Lasso;
                ui.hint = "Drag to move. Drag a corner to resize.";
                expire = lastInput + 2200;
            } else {
                ui.panel = Controls::Panel::None;
                ui.hint = "Nothing selected.";
                expire = lastInput + 1600;
            }
            // Clear only the dashed loop, the hint band and the panel strip; a full-screen
            // re-render here cost ~70 ms with dense notes.
            const int w = surface.width, h = surface.height;
            RectI chrome = ui.dockRect(Controls::Panel::Pick);
            chrome.include(ui.chromeRect(ui.panel));
            RectI parts[] = {preview.expanded(4).clipped(w, h), oldBox.clipped(w, h),
                             RectI{0, 0, w, std::min(h, ui.hintBandHeight())}, chrome};
            preview = {};
            for (const RectI& r : parts) {
                if (r.empty()) continue;
                canvas.render(surface, r);
                pending.merge(RefreshKind::Partial, r);
            }
            overlay();
            if (count > 0) pending.merge(RefreshKind::Partial,
                selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad).clipped(w, h));
            return;
        }
        if (done == Mode::LassoDrag) {
            if (!lasso.cached && !lasso.dirty) return;
            auto bounds = lasso.transformed();
            bool valid = Storage::saneCoord(bounds.x0) && Storage::saneCoord(bounds.y0) &&
                         Storage::saneCoord(bounds.x1) && Storage::saneCoord(bounds.y1);
            RectI dirty = selectionBox(lasso.bounds).expanded(DraftController::kWireRefreshPad);
            dirty.include(lasso.painted);
            RectI settle = lasso.swept;
            valid = valid && canvas.transformSelection(lasso.anchor, lasso.delta, lasso.scale);
            lasso = {};
            dirty.include(selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad));
            dirty = dirty.clipped(surface.width, surface.height);
            canvas.render(surface, dirty);
            overlay();
            settle.include(dirty);
            pending.merge(RefreshKind::Partial, settle);
            if (!valid) showBubble("Selection is outside the note's limits.", lastInput);
            return;
        }
        if (done == Mode::Erase) {
            paintErasure();
            canvas.finishErasure(erasure);
        }
        if (done == Mode::Ink || done == Mode::Shape) {
            if (!stroke.points.empty()) {
                if (!canvas.strokeCount() && canvas.items.empty())
                    deferredUi.include(whisperBand());
                canvas.addStroke(std::move(stroke));
            }
            snapped = false;
            if (done == Mode::Shape) ui.tool = art::Pen;
        }

        bool settle = (done == Mode::Pan || done == Mode::Pinch);
        if (settle) {
            ui.badgeHidden = false;
            rebuildFull();
            return;
        }
        if (done == Mode::Shape && !ui.hidden) {
            overlay();
            pending.merge(RefreshKind::Fast, ui.dockRect());
        }
        // Showing the badge between strokes would add an A2 refresh to every pen lift.
        if (ui.hidden && ui.badgeHidden) badgeShowAt = lastInput + kBadgeDelayMs;
    }
};

using InkCanvasApp = NotesWorkspace;

} // namespace inkcanvas
