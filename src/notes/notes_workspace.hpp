#pragma once

#include "../app/workspace.hpp"
#include "../input/pointer.hpp"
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

    const char* id() const override { return "notes"; }

    void setNativeTextAvailable(bool available) override {
        ui.nativeText = available;
    }

    const Surface8& framebuffer() const override { return surface; }
    const std::vector<NativeLabel>& nativeLabels() const override { return ui.nativeLabels; }
    int uiPx(int units) const override { return ui.layout.px(units); }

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
        // Math shortcuts for PocketBook on-screen keyboard
        for (auto [input, symbol] : std::initializer_list<std::pair<std::string_view, std::string_view>>{
                 {"^2", "²"}, {"^3", "³"}, {"+/-", "±"}, {"<=", "≤"}, {">=", "≥"}, {"!=", "≠"},
                 {"->", "→"}, {"\\pi", "π"}, {"\\sqrt", "√"}, {"\\theta", "θ"}, {"\\sum", "∑"}}) {
            for (size_t pos = 0; (pos = value.find(input, pos)) != std::string::npos; pos += symbol.size())
                value.replace(pos, input.size(), symbol);
        }
        auto img = labelBitmap(value);
        if (!img) {
            ui.hint = "Unsupported symbol or text too long.";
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
            // Trim on a UTF-8 codepoint boundary so multi-byte characters are never split.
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
        // Default: finger draws when no stylus detected yet; once stylus seen, 1-finger pans cleanly!
        ui.fingerDraws = !seenPen;
        int fChoice = 0;
        if (std::ifstream(data + "/finger-draws") >> fChoice) {
            fingerPrefSet = true;
            ui.fingerDraws = (fChoice != 0);
        }
        bool bErase = false;
        if (std::ifstream(data + "/brush-eraser") >> bErase) ui.brushErase = bErase;

        auto names = Storage::listNotebooks(data);
        std::string last;
        std::getline(std::ifstream(data + "/last-board"), last);
        if (!names.empty()) {
            auto iter = std::find(names.begin(), names.end(), last);
            current = (iter == names.end()) ? names.front() : last;
            saved = Storage::loadNotebook(path(), canvas);
            if (!saved) {
                canvas = Canvas{};
                current = unusedName();
                ui.hint = "Could not read board. Opened a new board.";
            }
        }
        rebuildFull(RefreshKind::Full);
        syncSystemEdgePolicy(0, true);
    }

    void resize(int w, int h) override {
        finish();
        clearAnchor();
        surface.resize(w, h);
        ui.layout.resize(w, h);
        rebuildFull(RefreshKind::Full);
        syncSystemEdgePolicy(0, true);
    }

    bool idle() const override { return mode == Mode::Idle; }
    bool activeStylus() const override { return penDown; }

    RefreshRequest consumeRefresh() override {
        if (placing() && draft.dirty && lastInput >= draft.nextPaintMs)
            paintDraft(draft.interacting);
        previewShape(lastInput);
        if (mode == Mode::Erase && lastInput >= nextErase)
            paintErasure();
        if (navigationPending && lastInput >= nextPan)
            presentNavigation();
        auto result = pending;
        pending.clear();
        // Deferred UI refreshes (badge/dock hide) wait until the stroke finishes (Idle)
        // so stationary pen-down samples never fire an A2 update mid-stroke.
        if (!lowPending.rect.empty() && result.rect.empty() && mode == Mode::Idle) {
            result.merge(lowPending.kind, lowPending.rect);
            lowPending.clear();
        }
        return result;
    }

    bool forceSave() {
        saver.flush();
        if (saver.takeFailure()) canvas.dirty_flag = true;
        if (rememberPen) {
            Storage::writeTextAtomic(data + "/digitizer", "1");
            rememberPen = false;
        }
        if (canvas.dirty_flag || !saved) {
            if (!Storage::saveNotebook(path(), canvas)) {
                ui.panel = Controls::Panel::None;
                ui.hidden = false;
                ui.hint = "Save failed. Check free space and try again.";
                expire = 0;
                rebuildFull();
                return false;
            }
            Storage::saveFittedThumbnail(thumbPath(), canvas);
            saved = true;
            canvas.dirty_flag = false;
            Storage::writeTextAtomic(data + "/last-board", current);
        }
        return true;
    }

    void onTick(int64_t now) override {
        if (placing() && draft.dirty && now >= draft.nextPaintMs)
            paintDraft(draft.interacting);
        previewShape(now);
        if (mode == Mode::Erase && now >= nextErase)
            paintErasure();
        if (navigationPending && now >= nextPan)
            presentNavigation();

        // Hold-to-Snap freehand shapes: pause stylus >= 350ms at end of a stroke
        if (mode == Mode::Ink && !snapped && stroke.points.size() >= 8 && (now - holdStart) >= 350) {
            auto res = ShapeSnapper::trySnap(stroke.points, canvas.camera.zoom);
            if (res.matched) {
                snapped = true;
                stroke.recomputeBounds();
                RectI oldDirty = screenBounds(stroke.bounds).expanded(6).clipped(surface.width, surface.height);
                canvas.render(surface, oldDirty);
                stroke.points = std::move(res.points);
                RectI newDirty = rasterizeStroke(surface, stroke, canvas.camera).expanded(4).clipped(surface.width, surface.height);
                oldDirty.include(newDirty);
                pending.merge(RefreshKind::Partial, oldDirty);
                showBubble(std::string("Snapped to ") + res.label, now, 2000);
            } else {
                holdStart = now + 60000; // Don't re-run on same stationary stroke
            }
        }

        // Press-and-hold on any UI icon (>= 450ms) shows its tooltip description without triggering click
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
            canvas.dirty_flag = true;
            lastInput = now;
            ui.panel = Controls::Panel::None;
            ui.hidden = false;
            ui.hint = "Save failed. Check free space and try again.";
            expire = 0;
            rebuildFull();
        }
        if (canvas.dirty_flag && now - lastInput >= 2000) {
            lastInput = now;
            AsyncSaver::TextFiles texts{{data + "/last-board", current}};
            if (rememberPen) {
                texts.push_back({data + "/digitizer", "1"});
                rememberPen = false;
            }
            saver.enqueue(path(), Storage::snapshot(canvas), thumbPath(), std::move(texts));
            saved = true;
            canvas.dirty_flag = false;
        }
        if (badgeShowAt && now >= badgeShowAt) {
            badgeShowAt = 0;
            setBadgeHidden(false);
        }
        if (expire && now >= expire) {
            clearBubble();
        }
        syncSystemEdgePolicy(now);
    }

    void rebuildFull(RefreshKind kind = RefreshKind::Partial) override {
        awaitingEnd = false;
        navigationPending = false;
        miniMapVisible = false;
        lowPending.clear();
        RectI full{0, 0, surface.width, surface.height};
        canvas.render(surface, full, (mode == Mode::Ink || mode == Mode::Shape) ? &stroke : nullptr,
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

    // === Unified, Zero-Confusion Gesture & Palm Rejection Engine ===
    void onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) override {
        int touches = 0;
        const PointerSample* pen = nullptr;
        const PointerSample* first = nullptr;
        const PointerSample* second = nullptr;

        for (const auto& p : frame) {
            if (!p.active) continue;
            if (p.dev == InputDevKind::Digitizer) {
                pen = &p;
                break;
            }
            if (StylusClassifier::explicitStylus(p) || (!seenPen && StylusClassifier::isHardwareStylus(p))) {
                if (!pen || StylusClassifier::explicitStylus(p)) pen = &p;
                continue;
            }
            ++touches;
            if (!first) first = &p;
            else if (!second) second = &p;
        }

        // 1. Hardware Stylus ALWAYS owns the interaction immediately
        if (pen) {
            lastInput = now;
            if (!penDown) {
                clearMiniMap();
                if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                    cancelPreview();
                else if (mode == Mode::Pinch && !moved)
                    mode = Mode::Idle;
                else if (mode != Mode::Idle)
                    finish();
                penDown = true;
                if (!seenPen && StylusClassifier::explicitStylus(*pen)) {
                    rememberPen = seenPen = true;
                    if (!fingerPrefSet) ui.fingerDraws = false;
                }
                // Palm/badge cleanup must not widen the first ink update; show it after lift.
                lowPending.merge(pending.kind, pending.rect);
                pending.clear();
            }
            contact(*pen, true);
            syncSystemEdgePolicy(now);
            return;
        }

        // Stylus just lifted -> enforce 220ms capacitive debounce + wait for resting palm to lift
        if (penDown) {
            lastInput = now;
            penDown = false;
            rejectUntil = now + 220;
            waitForClear = (first != nullptr);
            if (mode == Mode::TouchButton)
                releaseButton(now);
            else
                finish();
            syncSystemEdgePolicy(now);
            return;
        }

        // Wait until lingering palm fully lifts before accepting new finger gestures
        if (!first) waitForClear = false;
        if (waitForClear) return;

        // All fingers lifted
        if (!first) {
            bool tapCandidate = !anyFingerMoved && (now - tapStartTime) <= 450;
            int tapFingers = maxTouchCount;
            resetMultiTouch();
            if (mode == Mode::TouchButton) {
                releaseButton(now);
                return;
            }
            if ((mode == Mode::TouchHold || mode == Mode::Pinch) && tapCandidate && tapFingers >= 2 && tapFingers <= 3) {
                mode = Mode::Idle;
                setBadgeHidden(false);
                execute(tapFingers == 3 ? int(art::Redo) : int(art::Undo));
                return;
            }
            finish();
            return;
        }

        if (mode == Mode::Ignore || mode == Mode::Button) return;

        // Reject capacitive touches inside post-stylus debounce window
        if (now < rejectUntil) {
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase) cancelPreview();
            else finish();
            resetMultiTouch();
            mode = Mode::Ignore;
            return;
        }

        // Track per-slot initial positions across entire capacitive gesture (100% reliable 2 & 3-finger taps!)
        if (maxTouchCount == 0) tapStartTime = now;
        maxTouchCount = std::max(maxTouchCount, touches);
        for (const auto& p : frame) {
            if (!p.active || p.dev == InputDevKind::Digitizer) continue;
            int sl = std::clamp(p.slot, 0, 9);
            if (!touchSeen[sl]) {
                touchSeen[sl] = true;
                touchStartPos[sl] = {p.x, p.y};
            } else if ((Vec2{p.x, p.y} - touchStartPos[sl]).lengthSq() > 900.0f) { // 30px per-finger tap tolerance
                anyFingerMoved = true;
            }
        }

        // 2. Multi-finger gestures: 2-finger Pan/Pinch, 2-finger Tap = Undo, 3-finger Tap = Redo
        if (touches >= 2) {
            if (mode == Mode::Sliding || ui.panel != Controls::Panel::None) {
                finish();
                resetMultiTouch();
                mode = Mode::Ignore;
                return;
            }
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                cancelPreview();
            if (touches > 3) {
                finish();
                resetMultiTouch();
                mode = Mode::Ignore;
                return;
            }
            // 3 fingers -> strictly reserved for 3-finger tap Redo (never pan/pinch on 3 fingers!)
            if (touches == 3 || maxTouchCount >= 3) {
                if (mode != Mode::TouchHold) {
                    mode = Mode::TouchHold;
                    navigationPending = false;
                }
                return;
            }
            // 2 fingers -> hold until fingers actually drag (> 30px), so 2-finger taps never jitter or pan!
            if (!anyFingerMoved) {
                if (mode != Mode::TouchHold) mode = Mode::TouchHold;
                return;
            }
            if (mode != Mode::Pinch) {
                Vec2 s0 = touchStartPos[std::clamp(first->slot, 0, 9)];
                Vec2 s1 = touchStartPos[std::clamp(second->slot, 0, 9)];
                navigate((s0 + s1) * 0.5f, std::hypot(s0.x - s1.x, s0.y - s1.y), Mode::Pinch);
            }
            float span = std::hypot(first->x - second->x, first->y - second->y);
            lastInput = now;
            navigate({(first->x + second->x) * 0.5f, (first->y + second->y) * 0.5f}, span, Mode::Pinch);
            return;
        }

        // If dropping from 2/3 fingers to 1 finger mid-gesture, wait for clean lift
        if (mode == Mode::Pinch || mode == Mode::TouchHold) return;

        // 3. Single finger
        lastInput = now;
        contact(*first, false);
        syncSystemEdgePolicy(now);
    }

    void suspend() override {
        finish();
        clearAnchor();
        penDown = waitForClear = false;
        syncSystemEdgePolicy(lastInput, true);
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
    enum class Mode { Idle, DragItem, ResizeItem, Sliding, Button, TouchButton, TouchHold, Ignore, Ink, Shape, Erase, Pan, Pinch, LassoDraw, LassoDrag };
    Mode mode = Mode::Idle;

    std::string data, current = "notebook_1", renameTarget;
    bool navigationPending = false, saved = false, penDown = false, seenPen = false;
    bool fingerPrefSet = false, waitForClear = false, rememberPen = false;
    bool moved = false, awaitingEnd = false, shapePending = false, tooltipShown = false;
    bool snapped = false, systemEdgesBlocked_ = false;
    bool anyFingerMoved = false, zoomUnlocked = false, miniMapVisible = false;
    int touchAction = -1, maxTouchCount = 0;
    Vec2 touchStartPos[10]{};
    bool touchSeen[10]{};
    int64_t tapStartTime = 0;
    RectF navContentBounds;

    void resetMultiTouch() {
        maxTouchCount = 0;
        anyFingerMoved = false;
        tapStartTime = 0;
        for (int i = 0; i < 10; ++i) touchSeen[i] = false;
    }

    // Block PocketBook global top/bottom edge swipes ONLY in persistent finger-drawing or
    // item-placement modes — never toggle InkView gesture IPC on stylus pen-down/lift
    // (stylus events are consumed directly in mainHandler with zero IPC latency).
    void syncSystemEdgePolicy(int64_t /*now*/, bool force = false) {
        bool shouldBlock = ui.fingerDraws || placing();
        if (force || shouldBlock != systemEdgesBlocked_) {
            systemEdgesBlocked_ = shouldBlock;
            if (host_ && host_->setSystemEdgesBlocked) host_->setSystemEdgesBlocked(shouldBlock);
        }
    }

    int64_t lastInput = 0, rejectUntil = 0, expire = 0, downTime = 0, holdStart = 0;
    int64_t nextPan = 0, nextErase = 0, nextPreview = 0, badgeShowAt = 0;
    static constexpr int64_t kBadgeDelayMs = 900;

    Stroke stroke;
    Canvas::Erasure erasure;
    Surface8 background;
    AsyncSaver saver;
    RefreshRequest pending, lowPending;
    DraftController draft;
    Camera renderedCamera;

    Vec2 origin, last, anchor, gestureStart, startPoint, holdAnchor;
    float initialSpan = 1.0f, initialZoom = 1.0f;
    RectI preview, eraserRingRect;
    std::vector<Vec2> eraseCenters;
    std::vector<Vec2> lassoWorld;

    std::string path() const { return data + "/" + current + ".inkc"; }
    std::string thumbPath() const { return data + "/" + current + ".thumb"; }
    bool placing() const { return ui.panel == Controls::Panel::Place && draft.active; }

    std::string unusedName() const {
        std::error_code ec;
        for (int i = 1;; ++i) {
            auto name = "notebook_" + std::to_string(i);
            if (name != current && !std::filesystem::exists(data + "/" + name + ".inkc", ec))
                return name;
        }
    }

    void overlay() {
        ui.canUndo = canvas.canUndo();
        ui.canRedo = canvas.canRedo();
        ui.showWhisper = (canvas.strokeCount() == 0 && canvas.items.empty());
        ui.draw(surface, canvas.camera.zoom, canvas.bg_template, current);
    }

    void clearMiniMap() {
        if (!miniMapVisible) return;
        miniMapVisible = false;
        RectI mm = ui.miniMapRect().clipped(surface.width, surface.height);
        if (!mm.empty()) {
            canvas.render(surface, mm);
            pending.merge(RefreshKind::Fast, mm);
        }
    }

    void setBadgeHidden(bool hide, bool deferRefresh = false) {
        if (!hide) badgeShowAt = 0;
        if (!ui.hidden || ui.badgeHidden == hide) return;
        RectI br = ui.cornerBadgeRect().expanded(14).clipped(surface.width, surface.height);
        ui.badgeHidden = hide;
        canvas.render(surface, br);
        if (!hide) overlay();
        if (!hide) lowPending.clear();
        // Use Handwrite (DU) waveform for the tiny 1-bit badge so EPDC never switches into A2 mode.
        (deferRefresh ? lowPending : pending).merge(RefreshKind::Handwrite, br);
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

    void refreshHintBand() {
        RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
        canvas.render(surface, topBand);
        // Shape previews restore from `background`; keep it free of stale bubbles.
        if ((mode == Mode::Shape || awaitingEnd) && background.width == surface.width && background.height == surface.height)
            canvas.render(background, topBand);
        overlay();
        pending.merge(RefreshKind::Fast, topBand);
    }

    void releaseButton(int64_t now) {
        mode = Mode::Idle;
        if (tooltipShown) {
            tooltipShown = false;
            expire = now + 2200; // Keep tooltip readable briefly after lift; tap 'x' to hide sooner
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
        auto sz = fs::file_size(data + "/" + id + ".inkc", ec);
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
            auto thumb = Storage::loadThumbnail(data + "/" + id + ".thumb");
            ui.notes.push_back({id, title(id), noteMeta(id), std::move(thumb)});
        }
    }

    bool switchBoard(const std::string& name, bool create) {
        if (!forceSave()) return false;
        Canvas next;
        if (create) next.bg_template = canvas.bg_template;
        std::string target = data + "/" + name + ".inkc";
        bool ok = create ? Storage::saveNotebook(target, next) : Storage::loadNotebook(target, next);
        if (!ok) {
            ui.hint = create ? "Could not create note." : "Could not read note.";
            return false;
        }
        canvas = std::move(next);
        current = name;
        saved = true;
        ui.tool = art::Pen;
        ui.confirmClear = false;
        ui.confirmDeleteId.clear();
        Storage::writeTextAtomic(data + "/last-board", current);
        if (create) {
            ui.hint = "Created " + title(current);
            expire = lastInput + 1600;
        }
        return true;
    }

    void openNextValidOrFallback() {
        auto remaining = Storage::listNotebooks(data);
        for (const auto& name : remaining) {
            Canvas candidate;
            if (Storage::loadNotebook(data + "/" + name + ".inkc", candidate)) {
                canvas = std::move(candidate);
                current = name;
                saved = true;
                canvas.dirty_flag = false;
                Storage::writeTextAtomic(data + "/last-board", current);
                return;
            }
        }
        // Never keep a deleted filename as the active save target.
        Canvas fresh;
        current = unusedName();
        if (Storage::saveNotebook(data + "/" + current + ".inkc", fresh)) {
            saved = true;
            Storage::writeTextAtomic(data + "/last-board", current);
        } else {
            saved = false;
            ui.hint = "Could not open another note.";
            expire = lastInput + 2200;
        }
        canvas = std::move(fresh);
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
                auto ext = p.extension().string();
                for (auto& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                if (ext != ".png" && ext != ".bmp" && ext != ".jpg" && ext != ".jpeg") continue;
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
        int canvasH = surface.height - ui.dockHeight();
        draft.begin(std::move(item), index, canvas.items.size(), surface.width, canvasH, canvas.camera);
        ui.existing = draft.existing;
        ui.textItem = !draft.item.text.empty();
        ui.panel = Controls::Panel::Place;
        ui.hidden = false;
        ui.hint.clear();
    }

    void paintDraft(bool wireframeMode = false) {
        int canvasH = surface.height - ui.dockHeight();
        bool useWire = wireframeMode && draft.item.text.empty();
        RectI changed = draft.paint(surface, background, canvas.camera, canvasH, useWire, lastInput);
        if (changed.empty()) return;
        if (changed.y1 >= canvasH) overlay();
        pending.merge(useWire ? RefreshKind::Handwrite
                              : (wireframeMode ? RefreshKind::Fast : RefreshKind::Partial),
                      changed);
    }

    void itemAction(int action) {
        using C = Controls;
        if (action == C::EditText) {
            askText(PromptCanvasLabel, "Canvas text", draft.item.text, 120);
            return;
        }
        if (action == C::Accept || (action == C::Remove && ui.existing)) {
            if (!canvas.changeItem(draft.index, action == C::Accept ? &draft.item : nullptr)) {
                ui.hint = "Note limit reached. Try a smaller picture or a new note.";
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

    void execute(int action) {
        // Dismiss notification / tooltip bubble immediately (works in any panel/mode)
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
        int oldPanelTop = ui.panelTop(old);
        ui.panel = Panel::None;
        ui.hint.clear();
        expire = 0;

        // Lasso selection toolbar actions
        if (old == Panel::Lasso) {
            if (action != Controls::LassoDup && action != Controls::LassoDelete) {
                // Any other action ends the selection so its box never lingers.
                canvas.clearSelection();
                rebuildFull();
                if (action == Controls::LassoDone || action == Controls::Cancel || action < 0) return;
            }
            if (action == Controls::LassoDup) {
                canvas.duplicateSelection({36.0f / canvas.camera.zoom, 36.0f / canvas.camera.zoom});
                ui.panel = Controls::Panel::Lasso;
                ui.hint = "Duplicated selection";
                expire = lastInput + 1800;
                rebuildFull();
                return;
            }
            if (action == Controls::LassoDelete) {
                canvas.deleteSelection();
                ui.panel = Controls::Panel::None;
                ui.hint = "Deleted selection";
                expire = lastInput + 1800;
                rebuildFull();
                return;
            }
        }

        // Open dock from floating corner badge
        if (ui.hidden && (action == Controls::CornerToggle || action == art::Menu)) {
            ui.hidden = false;
            ui.badgeHidden = false;
            RectI dockRect{0, surface.height - ui.dockHeight() - 16, surface.width, surface.height};
            canvas.render(surface, dockRect);
            overlay();
            pending.merge(RefreshKind::Fast, hadHint ? RectI{0, 0, surface.width, surface.height} : dockRect);
            return;
        }

        // Image picker file selection
        if (action >= Controls::File && action < Controls::File + Controls::pageSize) {
            size_t idx = size_t(ui.page * Controls::pageSize + action - Controls::File);
            if (idx < ui.files.size()) {
                if (host_ && host_->presentImmediate) {
                    ui.hint = "Opening image...";
                    rebuildFull(RefreshKind::Fast);
                    flushNow();
                }
                auto img = importImage(ui.files[idx].path);
                if (img) startDraft({{}, 1.0f, {}, img}, canvas.items.size());
                else ui.hint = "Cannot open image. Try a smaller PNG, JPG or BMP.";
            }
            rebuildFull();
            return;
        }

        // Notebook list actions: Delete row, Rename row, Open row
        if (action >= Controls::DeleteRow) {
            int idx = action - Controls::DeleteRow;
            if (idx >= 0 && idx < int(ui.notes.size()) && ui.notes.size() > 1) {
                std::string targetId = ui.notes[idx].id;
                if (ui.confirmDeleteId != targetId) {
                    ui.confirmDeleteId = targetId;
                    ui.panel = Panel::Menu;
                    overlay();
                    pending.merge(RefreshKind::Fast, {0, ui.panelTop(Panel::Menu), surface.width, surface.height});
                    if (hadHint) refreshHintBand();
                    return;
                }
                ui.confirmClear = false;
                ui.confirmDeleteId.clear();
                bool deletingCurrent = (targetId == current);
                saver.flush(); // A queued autosave must not resurrect the deleted note.
                Storage::deleteNotebook(data, targetId);
                if (deletingCurrent) openNextValidOrFallback();
                listNotes();
                ui.panel = Panel::Menu;
            }
            rebuildFull();
            return;
        }
        // Clear 2-tap confirm states if another action was tapped
        if (action != Controls::ClearCanvas) ui.confirmClear = false;
        ui.confirmDeleteId.clear();

        if (action >= Controls::RenameRow) {
            int idx = action - Controls::RenameRow;
            if (idx >= 0 && idx < int(ui.notes.size())) {
                renameTarget = ui.notes[idx].id;
                ui.panel = Panel::Menu;
                if (!askText(PromptNoteTitle, "Note title", title(renameTarget), 48)) {
                    ui.panel = Panel::None;
                    ui.hint = "Keyboard unavailable.";
                }
                int y = std::min(ui.panelTop(old), ui.panelTop(ui.panel));
                canvas.render(surface, {0, y, surface.width, surface.height});
                overlay();
                pending.merge(RefreshKind::Fast, {0, y, surface.width, surface.height});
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

        // Paper template selection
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

        // Brush Studio selections (keep Brush Studio open so user sees live S-curve update!)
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
            pending.merge(RefreshKind::Fast, {0, ui.panelTop(Panel::Brushes), surface.width, surface.height});
            return;
        }

        // Shapes Palette selections (pick shape & close palette immediately to draw!)
        if (action >= Controls::ShapeLine && action <= Controls::ShapeAxes) {
            ui.activeShape = static_cast<ShapeKind>(action - Controls::ShapeLine);
            ui.tool = art::Line;
            if (const char* sName = Controls::actionTooltip(action)) {
                ui.hint = std::string(sName) + " - drag or tap 2 points";
                expire = lastInput + 2400;
            }
            canvas.render(surface, {0, ui.panelTop(old), surface.width, surface.height});
            if (!ui.hint.empty()) {
                RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
                canvas.render(surface, topBand);
                pending.merge(RefreshKind::Fast, topBand);
            }
            overlay();
            pending.merge(RefreshKind::Fast, {0, ui.panelTop(old), surface.width, surface.height});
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
            case art::Circle: // Shapes dock button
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
                syncSystemEdgePolicy(lastInput, true);
                ui.panel = Panel::Settings;
                ui.hint = ui.fingerDraws ? "Finger draw ON" : "Finger draw OFF (1-finger pans)";
                expire = lastInput + 2400;
                break;
            case Controls::AddText:
                if (!askText(PromptCanvasLabel, "Canvas text", "", 120))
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
                ui.hint = "Tap item to edit, or drag loop to lasso";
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
                    pending.merge(RefreshKind::Fast, {0, ui.panelTop(Panel::Eraser), surface.width, surface.height});
                    if (hadHint) refreshHintBand();
                    return;
                }
                ui.confirmClear = false;
                canvas.clearAll(true);
                ui.panel = Panel::None;
                ui.hint = "Canvas cleared (2-finger tap to undo)";
                expire = lastInput + 2600;
                rebuildFull();
                return;
            case art::Undo:
            case art::Redo: {
                bool redo = (action == art::Redo);
                auto bounds = canvas.historyBounds(redo);
                bool changed = redo ? canvas.redo() : canvas.undo();
                if (old != Panel::None || hadHint || (changed && bounds.empty())) {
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
                        RectI dockStrip{0, surface.height - ui.dockHeight(), surface.width, surface.height};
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
                int dock = ui.hidden ? 0 : ui.dockHeight();
                canvas.fitContent(surface.width, surface.height - dock, 70);
                canvas.dirty_flag = true;
                break;
            }
            case Controls::Smaller:
            case Controls::Actual:
            case Controls::Larger:
                canvas.camera.zoomAt(surface.width * 0.5f, surface.height * 0.5f,
                                     action == Controls::Actual  ? (1.0f / canvas.camera.zoom)
                                     : action == Controls::Smaller ? 0.8f : 1.25f);
                canvas.dirty_flag = true;
                if (action != Controls::Actual) ui.panel = Panel::Scale;
                break;
            case Controls::Refresh:
                rebuildFull(RefreshKind::Full);
                return;
            case Controls::Guide:
                ui.hint = "2-finger: pan/pinch/tap=Undo. 3-finger tap=Redo. Corner badge=Menu.";
                expire = lastInput + 4000;
                break;
            case Controls::Hide:
                ui.hidden = true;
                ui.badgeHidden = false;
                break;
            case Controls::Previous:
            case Controls::Next:
                ui.page += (action == Controls::Previous) ? -1 : 1;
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
                bool ok = Storage::exportPDF(base + ".pdf", canvas) &&
                          Storage::exportSVG(base + ".svg", canvas) &&
                          Storage::exportPNG(base + ".png", surface);
                ui.hint = ok ? "Saved PDF, SVG & PNG" : "Export failed.";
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

        // Fast localized panel/dock refresh without replaying distant strokes
        if (!hadHint && ui.hint.empty() &&
            action != Controls::New && action != art::Fit &&
            action != Controls::Smaller && action != Controls::Actual && action != Controls::Larger) {
            int y = std::min(oldPanelTop, ui.panelTop(ui.panel));
            y = std::min(y, surface.height - ui.dockHeight() - 16);
            canvas.render(surface, {0, y, surface.width, surface.height});
            overlay();
            pending.merge(RefreshKind::Fast, {0, y, surface.width, surface.height});
            return;
        }
        rebuildFull();
    }

    void contact(const PointerSample& p, bool pen) {
        Vec2 pos{p.x, p.y};
        if (mode == Mode::DragItem) {
            draft.updateMove(pos, surface.width, surface.height - ui.dockHeight(), canvas.camera);
            return;
        }
        if (mode == Mode::ResizeItem) {
            draft.updateResize(pos, surface.width, surface.height - ui.dockHeight(), canvas.camera);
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
            Vec2 dScreen = pos - last;
            if (dScreen.lengthSq() < 16.0f) return;
            RectI dirty = screenBounds(canvas.selectionBounds()).expanded(8);
            canvas.translateSelection({dScreen.x / canvas.camera.zoom, dScreen.y / canvas.camera.zoom}, false);
            last = pos;
            // Redraw only the old and new selection areas, not the whole screen per move.
            dirty.include(screenBounds(canvas.selectionBounds()).expanded(8));
            dirty = dirty.clipped(surface.width, surface.height);
            canvas.render(surface, dirty);
            overlay();
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }
        if (mode == Mode::Button || mode == Mode::Ignore) return;
        if (mode == Mode::Sliding) { adjustWidth(pos.x); return; }
        if (mode == Mode::TouchButton) {
            if ((pos - origin).lengthSq() > 625) mode = Mode::Ignore;
            return;
        }

        if (mode == Mode::Idle) {
            downTime = lastInput;
            int action = ui.hit(pos);
            // The badge reappears shortly after a stroke; keep its target live meanwhile.
            if (action < 0 && badgeShowAt && ui.hidden && ui.badgeHidden && ui.panel == Controls::Panel::None &&
                ui.cornerBadgeRect().expanded(12).contains(int(pos.x), int(pos.y)))
                action = Controls::CornerToggle;

            // Lasso selection drag inside bounding box
            if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection() && pos.y < surface.height - ui.dockHeight()) {
                RectI sb = screenBounds(canvas.selectionBounds()).expanded(20);
                if (sb.contains(int(pos.x), int(pos.y))) {
                    origin = last = pos;
                    mode = Mode::LassoDrag;
                    return;
                }
                canvas.clearSelection();
                ui.panel = Controls::Panel::None;
                rebuildFull();
                mode = Mode::Ignore;
                return;
            }

            // Object placement / smart select (tap item OR drag lasso loop!)
            if ((placing() || ui.panel == Controls::Panel::Pick) && pos.y < surface.height - ui.dockHeight()) {
                if (!placing()) {
                    for (size_t i = canvas.items.size(); i > 0; --i) {
                        if (canvas.items[i - 1].screen(canvas.camera).expanded(16).contains(int(pos.x), int(pos.y))) {
                            startDraft(canvas.items[i - 1], i - 1);
                            rebuildFull();
                            mode = Mode::Button;
                            return;
                        }
                    }
                    // No item tapped -> start freehand Lasso loop!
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
                    if (draft.activeCorner != DraftController::Corner::None) {
                        mode = Mode::ResizeItem;
                        draft.updateResize(pos, surface.width, surface.height - ui.dockHeight(), canvas.camera);
                    } else {
                        mode = Mode::DragItem;
                        draft.updateMove(pos, surface.width, surface.height - ui.dockHeight(), canvas.camera);
                    }
                } else {
                    mode = Mode::Ignore;
                }
                return;
            }

            // UI button / corner badge / slider hit
            bool onDock = !ui.hidden && p.y >= surface.height - ui.dockHeight();
            bool onPanel = ui.panel != Controls::Panel::None && p.y >= ui.panelTop(ui.panel);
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

            // Touching canvas while a tool popover or dock is open:
            // auto-hide the menu immediately and fall straight through into drawing!
            // Defer the bottom-strip EPD refresh until lift so the first ink dot flushes
            // via a tiny PartialUpdateHandwrite instead of a huge DynamicUpdateA2.
            if (ui.panel != Controls::Panel::None || !ui.hidden) {
                int clearTop = (ui.panel != Controls::Panel::None)
                                   ? ui.panelTop(ui.panel)
                                   : (surface.height - ui.dockHeight() - 16);
                clearTop = std::clamp(clearTop, 0, surface.height);
                ui.panel = Controls::Panel::None;
                ui.hidden = true;
                ui.badgeHidden = true;
                RectI strip{0, clearTop, surface.width, surface.height};
                canvas.render(surface, strip);
                lowPending.merge(RefreshKind::Fast, strip);
            }

            // 1-finger on canvas when Finger draw is OFF -> IGNORE (prevents resting palm from panning!)
            // Use 2-finger drag/pinch to pan & zoom (or explicit Move tool in Zoom menu).
            if (!pen && !ui.fingerDraws && ui.tool != art::Move) {
                mode = Mode::TouchHold;
                return;
            }

            // Canvas contact! Auto-hide corner badge while actively drawing/panning
            badgeShowAt = 0;
            setBadgeHidden(true, true);

            // Two-tap shape endpoint completion
            if (awaitingEnd && !(p.tools & (kToolRubber | kBtnStylus))) {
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

            if (ui.tool == art::Erase || (p.tools & (kToolRubber | kBtnStylus))) {
                mode = Mode::Erase;
                nextErase = 0;
                eraserRingRect = {};
            } else {
                stroke = Stroke{};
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

        if (mode == Mode::Ink && snapped) return; // Keep snapped shape locked until lift
        if ((pos - last).lengthSq() < 1.5f && (mode == Mode::Shape || !stroke.points.empty()))
            return;
        if (mode == Mode::Ink && (pos - holdAnchor).lengthSq() > 100.0f) {
            holdAnchor = pos;
            holdStart = lastInput;
        }
        if (mode == Mode::Shape) shapePending = true;
        else ink(pos, p.pressure);
        last = pos;
    }

    void ink(Vec2 pos, int pressure) {
        auto& cam = canvas.camera;
        auto wp = cam.screenToWorld(pos.x, pos.y);
        StrokePoint pt{wp.x, wp.y, uint16_t(std::clamp(pressure, 0, 4095)), 0};
        const bool first = stroke.points.empty();
        float radius = strokePointRadius(stroke, pt, cam.zoom);
        if (first) radius = std::max(radius, kMinDotRadius);
        float previous = first ? radius : strokePointRadius(stroke, stroke.points.back(), cam.zoom);
        stroke.points.push_back(pt);
        bool mult = (stroke.tool == ToolType::Highlighter);
        bool textured = (stroke.tool == ToolType::Pencil);
        uint8_t shade = mult ? 195 : stroke.gray;
        auto dirty = surface.drawCapsule(last.x, last.y, previous, pos.x, pos.y, radius, shade, mult, nullptr, textured)
                         .expanded(2)
                         .clipped(surface.width, surface.height);
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight()) overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    void restorePreview() {
        if (!preview.empty())
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height, surface.width, 8, preview);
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
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight()) overlay();
        pending.merge(RefreshKind::Fast, dirty);
    }

    void shape(Vec2 pos, bool livePreview = false) {
        restorePreview();
        ShapeBuilder::build(ui.activeShape, origin, pos, canvas.camera, livePreview, stroke.points);
        RectI dirty = preview;
        preview = rasterizeStroke(surface, stroke, canvas.camera)
                      .expanded(2)
                      .clipped(surface.width, surface.height);
        dirty.include(preview);
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight()) overlay();
        pending.merge(livePreview ? RefreshKind::Handwrite : RefreshKind::Partial, dirty);
    }

    RectI screenBounds(const RectF& bounds) const {
        if (bounds.empty()) return {};
        auto a = canvas.camera.worldToScreen(bounds.x0, bounds.y0);
        auto b = canvas.camera.worldToScreen(bounds.x1, bounds.y1);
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
        if (!dirty.empty()) canvas.render(surface, dirty);

        // Draw crisp circular eraser nib cursor while actively erasing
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
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight()) overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    void presentNavigation() {
        auto& cam = canvas.camera;
        int w = surface.width, h = surface.height - (ui.hidden ? 0 : ui.dockHeight());
        // Match E-Ink A2 waveform cadence (~75ms) so EPD never queues stale lag frames!
        nextPan = lastInput + 75;
        int dx = int(std::lround((renderedCamera.x - cam.x) * cam.zoom));
        int dy = int(std::lround((renderedCamera.y - cam.y) * cam.zoom));
        if (ui.panel != Controls::Panel::None || !ui.hint.empty() || renderedCamera.zoom != cam.zoom ||
            std::abs(dx) >= w / 2 || std::abs(dy) >= h / 2) {
            navigationPending = false;
            // Ultra-fast draft render during active pinch-zoom (skips Bezier & dot grid; crisp settle on lift)
            canvas.render(surface, {0, 0, w, h}, nullptr, -1, true);
            ui.drawMiniMap(surface, navContentBounds, cam.visibleWorld(w, h));
            miniMapVisible = true;
            if (!ui.hidden) overlay();
            pending.merge(RefreshKind::Fast, {0, 0, w, h});
            renderedCamera = cam;
            return;
        }
        navigationPending = false;
        if (!dx && !dy) return;
        // Always hide bottom-right badge BEFORE shifting pixels so it NEVER drags across screen!
        if (ui.hidden && !ui.badgeHidden) {
            ui.badgeHidden = true;
            RectI br = ui.cornerBadgeRect().expanded(14).clipped(w, h);
            if (!br.empty()) canvas.render(surface, br);
        }
        // Clear old mini-map before shifting pixels so it never smears
        if (miniMapVisible) {
            RectI mm = ui.miniMapRect().clipped(w, h);
            if (!mm.empty()) canvas.render(surface, mm);
            miniMapVisible = false;
        }
        auto* pixels = surface.pixels.data();
        int left = std::max(0, dx), top = std::max(0, dy);
        for (int i = 0; i < h - std::abs(dy); ++i) {
            int y = (dy > 0) ? (h - 1 - i) : (top + i);
            auto* dst = pixels + y * w + left;
            std::memmove(dst, dst - dy * w - dx, size_t(w - std::abs(dx)));
        }
        if (dx) canvas.render(surface, dx > 0 ? RectI{0, 0, dx, h} : RectI{w + dx, 0, w, h});
        if (dy) {
            int right = w + std::min(dx, 0);
            canvas.render(surface, dy > 0 ? RectI{left, 0, right, dy} : RectI{left, h + dy, right, h});
        }
        renderedCamera.x -= dx / cam.zoom;
        renderedCamera.y -= dy / cam.zoom;
        ui.drawMiniMap(surface, navContentBounds, cam.visibleWorld(w, h));
        miniMapVisible = true;
        pending.merge(RefreshKind::Fast, {0, 0, w, h});
    }

    void navigate(Vec2 center, float distance, Mode type) {
        auto& cam = canvas.camera;
        if (mode != type) {
            mode = type;
            setBadgeHidden(true);
            navContentBounds = canvas.contentBounds(); // Cached once at pan start (O(1) per pan frame!)
            zoomUnlocked = false;
            if (navigationPending) presentNavigation();
            renderedCamera = cam;
            nextPan = 0;
            gestureStart = center;
            moved = false;
            downTime = lastInput;
            initialSpan = std::max(1.0f, distance);
            initialZoom = cam.zoom;
            anchor = cam.screenToWorld(center.x, center.y);
            return;
        }
        float change = std::abs(distance - initialSpan);
        if (!moved && (center - gestureStart).lengthSq() < 81.0f && change < 26.0f) return;
        moved = true;
        clearAnchor();
        // Lock zoom during 2-finger pan until span changes >= 42px (keeps pan in ultra-fast memmove path!)
        if (!zoomUnlocked && change >= 42.0f) zoomUnlocked = true;
        if (!zoomUnlocked) distance = initialSpan;
        cam.zoom = std::clamp(initialZoom * distance / initialSpan, Camera::kMinZoom, Camera::kMaxZoom);
        cam.x = anchor.x - center.x / cam.zoom;
        cam.y = anchor.y - center.y / cam.zoom;
        canvas.dirty_flag = true;
        navigationPending = true;
    }

    void cancelPreview() {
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
            pending.merge(RefreshKind::Fast, dirty);
        }
        setBadgeHidden(false);
    }

    void finish() {
        Mode done = mode;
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
        if (done == Mode::Idle) return;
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
            size_t count = canvas.selectByLasso(lassoWorld);
            lassoWorld.clear();
            if (count > 0) {
                ui.panel = Controls::Panel::Lasso;
                ui.hint = std::to_string(count) + " selected - drag to move";
                expire = lastInput + 2200;
            } else {
                ui.panel = Controls::Panel::None;
                ui.hint = "No strokes inside loop";
                expire = lastInput + 1600;
            }
            rebuildFull();
            return;
        }
        if (done == Mode::LassoDrag) {
            Vec2 total{(last.x - origin.x) / canvas.camera.zoom, (last.y - origin.y) / canvas.camera.zoom};
            // Translate already applied live; record single clean undo entry for total delta
            if (total.lengthSq() > 1.0f) {
                canvas.translateSelection({-total.x, -total.y}, false);
                canvas.translateSelection(total, true);
            }
            rebuildFull();
            return;
        }
        if (done == Mode::Erase) {
            paintErasure();
            canvas.finishErasure(erasure);
        }
        if (done == Mode::Ink || done == Mode::Shape) {
            if (!stroke.points.empty()) canvas.addStroke(std::move(stroke));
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
            pending.merge(RefreshKind::Fast, {0, surface.height - ui.dockHeight(), surface.width, surface.height});
        }
        // Showing the badge between strokes would add an A2 refresh to every pen lift.
        if (ui.hidden && ui.badgeHidden) badgeShowAt = lastInput + kBadgeDelayMs;
    }
};

using InkCanvasApp = NotesWorkspace;

} // namespace inkcanvas
