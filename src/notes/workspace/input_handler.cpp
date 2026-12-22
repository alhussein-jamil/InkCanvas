#include "../notes_workspace.hpp"

namespace inkcanvas {

void NotesWorkspace::endStylusLift(int64_t now, bool touchStillDown) {
    lastInput = now;
    penDown = false;
    penMissingSince = 0;
    rejectUntil = now + 220;
    waitForClear = touchStillDown;
    if (mode == Mode::TouchButton)
        releaseButton(now);
    else {
        finish(true);
        saveAtStrokeBoundary(now);
    }
}

// Pointer input: stylus takes priority over capacitive touch.
void NotesWorkspace::onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) {
    const auto contacts = partitionPointerFrame(frame, seenPen);
    int touches = int(contacts.touchCount);
    const PointerSample* pen = contacts.stylus;
    const PointerSample* first = contacts.firstFinger;
    const PointerSample* second = contacts.secondFinger;

    // Cancel stale contacts per device so a resting palm never blocks a new stylus stroke.
    if (cancelStylusUntilUp) {
        if (!pen) cancelStylusUntilUp = false;
        else pen = nullptr;
    }
    if (cancelTouchUntilClear) {
        if (!first) cancelTouchUntilClear = false;
        else {
            first = nullptr;
            second = nullptr;
            touches = 0;
        }
    }

    if (atHome()) {
        lastInput = now;
        auto trackHomePress = [&](Vec2 pos, bool multiTouch) {
            int hit = ui.hit(pos);
            if (multiTouch || hit < 0 || (homePress_ >= 0 && hit != homePress_) || homePress_ == -2) {
                homePress_ = -2;
            } else if (homePress_ == -1) {
                homePress_ = hit;
                homePressStart_ = now;
                homePressTriggered_ = false;
            }
        };
        auto releaseHomePress = [&]() {
            int action = std::exchange(homePress_, -1);
            bool triggered = std::exchange(homePressTriggered_, false);
            if (!triggered && action >= 0) execute(action);
        };
        if (pen) {
            if (!homePressPen_) {
                homePressPen_ = true;
                homePress_ = -1;
                homePressTriggered_ = false;
            }
            trackHomePress({pen->x, pen->y}, false);
            return;
        }
        if (homePressPen_) {
            homePressPen_ = false;
            waitForClear = (first != nullptr);
            releaseHomePress();
            return;
        }
        if (!first) waitForClear = false;
        if (waitForClear) return;
        if (!first) releaseHomePress();
        else trackHomePress({first->x, first->y}, touches > 1);
        return;
    }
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
            penMissingSince = 0;
            if (!seenPen && StylusClassifier::explicitStylus(*pen)) {
                rememberPen = seenPen = true;
                if (!fingerPrefSet) ui.fingerDraws = false;
            }
        } else if (penMissingSince > 0) {
            const bool gapExpired = (now - penMissingSince) >= kStylusDropGraceMs;
            penMissingSince = 0;
            // An expired gap or jump > kStylusJumpSplitPx means the pen lifted and landed
            // elsewhere while a palm remained down; commit the previous stroke first.
            if (isActiveStrokeMode() &&
                (gapExpired || (Vec2{pen->x, pen->y} - last).lengthSq() >
                                   kStylusJumpSplitPx * kStylusJumpSplitPx)) {
                finish(true);
                saveAtStrokeBoundary(now);
            }
        }
        contact(*pen, true);
        return;
    }

    if (penDown) {
        if (!first || !isActiveStrokeMode()) {
            endStylusLift(now, first != nullptr);
            return;
        }
        // Absorb a single brief capacitive-only frame during an active stroke while a palm rests.
        if (penMissingSince == 0) {
            penMissingSince = now;
            return;
        }
        if (now - penMissingSince >= kStylusDropGraceMs) {
            endStylusLift(now, true);
            return;
        }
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
        saveAtStrokeBoundary(now);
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
        if (isActiveStrokeMode()) cancelPreview();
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
        const bool modalPanel =
            ui.panel == Controls::Panel::ConfirmExit ||
            ui.panel == Controls::Panel::Menu ||
            ui.panel == Controls::Panel::Document;
        if (mode == Mode::Sliding || mode == Mode::BadgeDrag || modalPanel) {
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
        if (isActiveStrokeMode())
            cancelPreview();
        if (mode != Mode::Pinch) {
            const auto motion = fingers.motion(first->slot, second->slot, now, ui.zoomLocked);
            if (motion == FingerGesture::Motion::Waiting) {
                if (mode != Mode::Pan) mode = Mode::TouchHold;
                return;
            }
            if (ui.panel != Controls::Panel::None && !selecting())
                dismissToolsForDrawing();
            Vec2 s0 = fingers.start(first->slot);
            Vec2 s1 = fingers.start(second->slot);
            lastInput = now;
            navigate((s0 + s1) * 0.5f, (s0 - s1).length(), Mode::Pinch);
            pinching = !ui.zoomLocked && motion == FingerGesture::Motion::Pinch;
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

void NotesWorkspace::onPointerCancel(bool awaitClear) {
    homePress_ = -1;
    homePressPen_ = false;
    homePressTriggered_ = false;
    historyAction = -1;
    // Cancellation means the input stream was interrupted by the system
    // (for example, an edge gesture or control panel).  It is not a
    // pointer-up: committing the current mode here can create a partial
    // stroke or apply an unfinished lasso transform.
    if (isActiveStrokeMode()) {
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
    const bool hadStylus = penDown;
    penDown = waitForClear = false;
    penMissingSince = 0;
    cancelStylusUntilUp = awaitClear && hadStylus;
    cancelTouchUntilClear = awaitClear;
}

void NotesWorkspace::setBadgeHidden(bool hide, bool deferRefresh) {
    if (!hide) badgeShowAt = 0;
    if (!ui.hidden || ui.badgeHidden == hide) return;
    RectI br = ui.badgeRect().expanded(14).clipped(surface.width, surface.height);
    ui.badgeHidden = hide;
    renderCanvas(br);
    if (!hide) overlay();
    // Keep badge hide/show in Handwrite (DU) to avoid injecting a GC16 PartialUpdate
    // 900 ms after pen lift that collides with the next word's PartialUpdateHandwrite.
    // Idle InkPreview settles the badge area in grayscale once writing pauses.
    if (deferRefresh) deferredUi.include(br);
    else pending.merge(RefreshKind::Handwrite, br);
}

void NotesWorkspace::dismissToolsForDrawing() {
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

void NotesWorkspace::moveBadge(Vec2 pos) {
    ui.badgeDragPos = pos;
    badgeMovePending = true;
}

void NotesWorkspace::paintBadgeMove(int64_t now) {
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

void NotesWorkspace::dropBadge() {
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

void NotesWorkspace::showBubble(std::string msg, int64_t now, int64_t durationMs) {
    ui.hint = std::move(msg);
    expire = (durationMs > 0) ? (now + durationMs) : 0;
    refreshHintBand();
}

void NotesWorkspace::clearBubble() {
    expire = 0;
    if (ui.hint.empty()) return;
    ui.hint.clear();
    refreshHintBand();
}

void NotesWorkspace::refreshHintBand() {
    RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
    renderCanvas(topBand);
    if (mode == Mode::Shape) directShape = false;
    overlay();
    hintRefresh.include(topBand);
}

void NotesWorkspace::contact(const PointerSample& p, bool pen) {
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
                           ui.panel == Controls::Panel::Menu);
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
            stroke = Stroke{};
            stroke.layer_id = canvas.activeLayerId;
            stroke.tool = (ui.tool == art::Line) ? ToolType::Fineliner : ui.activeBrush;
            stroke.base_width = ui.inkWidth();
            stroke.gray = (stroke.tool == ToolType::Highlighter) ? 195 : ui.inkShade;
            stroke.points.reserve(256);
            if (ui.tool == art::Line) {
                mode = Mode::Shape;
                shapeUnderlay.clear();
                directShape = ui.hidden && ui.hint.empty() && !canvas.layers.empty() &&
                              stroke.layer_id == canvas.layers.back().id;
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
    if (mode == Mode::Ink && (pos - holdAnchor).lengthSq() > 64.0f) {
        holdAnchor = pos;
        holdStart = lastInput;
    }
    if (mode == Mode::Shape) shapePending = true;
    else ink(pos, p.pressure, p.tilt_x, p.tilt_y,
             p.hardware_time_us > 0 ? p.hardware_time_us : pointerMonotonicUs(p, 0));
    last = pos;
}

void NotesWorkspace::finish(bool released) {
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
        // The cached preview already erased the source. Restore only the
        // wire handles before painting the destination, even for long moves.
        RectI dirty;
        if (lasso.cached)
            DraftController::drawHandles(surface, lasso.wireBox, surface.height, true, &background);
        else dirty = selectionBox(lasso.bounds).expanded(DraftController::kWireRefreshPad);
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
            if (!canvas.commitInk(std::move(stroke))) {
                rebuildFull();
                showBubble("Page full. Add a new page to keep writing.", lastInput);
            }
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

} // namespace inkcanvas
