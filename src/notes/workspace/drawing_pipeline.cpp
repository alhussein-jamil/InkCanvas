#include "../notes_workspace.hpp"

namespace inkcanvas {

// Submit the first dot immediately. Coalesce motion within a display
// frame, always presenting the final pixels on lift.
void NotesWorkspace::flushGrayInk(int64_t now) {
    if (grayInk.empty()) return;
    pending.merge(RefreshKind::Handwrite, grayInk);
    pending.handwrite = HandwriteMode::Ink;
    grayInk = {};
    nextGrayFrame = now + 8;
}

void NotesWorkspace::paintNavigationMap() {
    const auto r = ui.miniMapRect().clipped(surface.width, surface.height);
    if (r.empty()) return;
    mapUnderlay.resize(r.width(), r.height());
    for (int y = 0; y < r.height(); ++y)
        std::memcpy(mapUnderlay.pixels.data() + y*r.width(),
                    surface.pixels.data() + (y+r.y0)*surface.width + r.x0, r.width());
    ui.drawMiniMap(surface, navContentBounds, canvas.camera);
    miniMapVisible = true;
}

void NotesWorkspace::restoreNavigationMap() {
    if (!miniMapVisible) return;
    miniMapVisible = false;
    const auto r = ui.miniMapRect().clipped(surface.width, surface.height);
    for (int y = 0; y < r.height(); ++y)
        std::memcpy(surface.pixels.data() + (y+r.y0)*surface.width + r.x0,
                    mapUnderlay.pixels.data() + y*r.width(), r.width());
}

void NotesWorkspace::overlay() {
    ui.pageNumber = document.active + 1;
    ui.pageCount = document.pageCount();
    if (ui.panel == Controls::Panel::Document) {
        ui.pageTitle = document.activePage()->name;
        ui.canRestorePage = document.canRestorePage();
        ui.layerCount = canvas.layers.size();
        if (const auto* layer = canvas.findLayer(canvas.activeLayerId)) {
            ui.layerNumber = size_t(layer - canvas.layers.data()) + 1;
        }
        // Keep the active item in view and fill both ends of a three-item strip.
        auto firstVisible = [](size_t current, size_t count) -> size_t {
            return current < 2 || count <= 3 ? 0 : std::min(current - 2, count - 3);
        };
        ui.layerStart = firstVisible(ui.layerNumber, ui.layerCount);
        ui.gridStart = firstVisible(ui.pageNumber, ui.pageCount);
        ui.layerRows.clear();
        if (ui.showLayers) {
            for (size_t i = ui.layerStart; i < std::min(ui.layerStart + 3, canvas.layers.size()); ++i) {
                const auto& layer = canvas.layers[i];
                ui.layerRows.push_back({layer.name, layer.visible, layer.locked});
            }
        } else {
            // Reuse overlapping thumbnails, including a preview rendered before unpack.
            auto previous = std::move(ui.tiles);
            ui.tiles.clear();
            ui.tiles.reserve(3);
            const size_t end = std::min(document.pageCount(), ui.gridStart + 3);
            for (size_t i = ui.gridStart; i < end; ++i) {
                const auto& page = document.pages[i];
                const auto& source = i == document.active ? canvas : page.canvas;
                auto& tile = ui.tiles.emplace_back();
                tile.name = page.name;
                tile.pageId = page.id;
                tile.revision = source.revision;
                auto found = std::find_if(previous.begin(), previous.end(), [&](const auto& old) {
                    return old.pageId == tile.pageId && old.revision == tile.revision;
                });
                if (found != previous.end()) tile.image = std::move(found->image);
                else {
                    tile.image.resize(Storage::kThumbW, Storage::kThumbH);
                    renderPagePreview(i, tile.image);
                }
            }
        }
    }
    ui.canUndo = canvas.canUndo();
    ui.canRedo = canvas.canRedo();
    if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection() && !lasso.cached)
        DraftController::drawHandles(surface, selectionBox(canvas.selectionBounds()), surface.height, false);
    ui.draw(surface, canvas.camera.zoom, canvas.bg_template, current);
}

void NotesWorkspace::clearMiniMap() {
    if (!miniMapVisible) return;
    restoreNavigationMap();
    pending.merge(RefreshKind::Fast, ui.miniMapRect().clipped(surface.width, surface.height));
}

void NotesWorkspace::startDraft(BoardItem item, size_t index) {
    int canvasH = surface.height;
    draft.begin(std::move(item), index, canvas.items.size(), surface.width, canvasH, canvas.camera);
    ui.existing = draft.existing;
    ui.textItem = !draft.item.text.empty();
    ui.panel = Controls::Panel::Place;
    ui.hidden = false;
    ui.hint.clear();
}

void NotesWorkspace::paintDraft(bool wireframeMode) {
    bool useWire = wireframeMode && draft.item.text.empty();
    RectI changed = draft.paint(surface, background, canvas.camera, surface.height, useWire, lastInput);
    if (changed.empty()) return;
    if (ui.overChrome(changed)) overlay();
    pending.merge(useWire ? RefreshKind::Handwrite
                          : (wireframeMode ? RefreshKind::Fast : RefreshKind::Partial),
                  changed);
}

RectI NotesWorkspace::selectionBox(const RectF& bounds) const {
    auto a = canvas.camera.worldToScreen(bounds.x0, bounds.y0);
    auto b = canvas.camera.worldToScreen(bounds.x1, bounds.y1);
    return {int(std::floor(a.x)), int(std::floor(a.y)), int(std::ceil(b.x)), int(std::ceil(b.y))};
}

bool NotesWorkspace::startLassoTransform(Vec2 pos) {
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

void NotesWorkspace::paintLasso(int64_t now) {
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

PenLead NotesWorkspace::predictLead() const {
    const auto n = stroke.points.size();
    if (!penDown || !ui.predictPen || n < 3 || stroke.gray || stroke.tool != ToolType::Fineliner)
        return {};
    const auto& a = stroke.points[n - 3];
    const auto& b = stroke.points[n - 2];
    const auto& c = stroke.points.back();
    auto dt = c.timestamp_us - b.timestamp_us;
    if (dt < 1000 || dt > 20000 || b.timestamp_us <= a.timestamp_us ||
        b.timestamp_us - a.timestamp_us > 20000) return {};
    auto& cam = canvas.camera;
    Vec2 p = cam.worldToScreen(c.x, c.y);
    Vec2 v = p - cam.worldToScreen(b.x, b.y);
    Vec2 prev = cam.worldToScreen(b.x, b.y) - cam.worldToScreen(a.x, a.y);
    float speed = v.length();
    if (speed < 2 || speed > 72 || v.x * prev.x + v.y * prev.y <= .94f * speed * prev.length())
        return {};
    float r = strokePointRadius(stroke, c, cam.zoom);
    if (r > 8) return {};
    return {p, p + v * std::min({1.f, 5000.f / dt, 8.f / speed}), r};
}

void NotesWorkspace::ink(Vec2 pos, int pressure, int tiltX, int tiltY, int64_t timestampUs) {
    auto& cam = canvas.camera;
    auto wp = cam.screenToWorld(pos.x, pos.y);
    StrokePoint pt{wp.x, wp.y, uint16_t(std::clamp(pressure, 0, 4095)), 0,
                   int16_t(std::clamp(tiltX, -9000, 9000)),
                   int16_t(std::clamp(tiltY, -9000, 9000)),
                   std::max<int64_t>(0, timestampUs)};
    if (!Storage::saneCoord(wp.x) || !Storage::saneCoord(wp.y)) return;
    if (penDown && pt.pressure && (ui.pressureCurve || ui.useTilt)) {
        float force = pt.pressure / 4095.f;
        if (ui.pressureCurve == 1) force = std::sqrt(force);
        if (ui.pressureCurve == 2) force *= force;
        if (ui.useTilt && stroke.tool == ToolType::Pencil)
            force += std::min(.35f, Vec2{float(pt.tilt_x), float(pt.tilt_y)}.length() / 18000.f);
        pt.pressure = uint16_t(std::clamp(std::lround(4095 * force), 1L, 4095L));
    }
    auto update = canvas.appendInk(surface, stroke, pt, ui.hidden && ui.badgeHidden && ui.hint.empty());
    if (ui.overChrome(update.rect)) overlay();
    if (update.kind == RefreshKind::Partial) {
        grayInk.include(update.rect);
        if (stroke.points.size() == 1 || lastInput >= nextGrayFrame) flushGrayInk(lastInput);
    } else {
        flushGrayInk(lastInput);
        pending.merge(update.kind, update.rect);
        pending.handwrite = HandwriteMode::Ink;
        pending.lead = predictLead();
    }
}

void NotesWorkspace::paintPending(int64_t now) {
    if (placing() && draft.dirty && now >= draft.nextPaintMs)
        paintDraft(draft.interacting);
    paintLasso(now);
    previewShape(now);
    if (mode == Mode::Erase && !eraseCenters.empty() && now >= nextErase)
        paintErasure();
    previewNavigation(now);
    paintBadgeMove(now);
}

void NotesWorkspace::previewShape(int64_t now) {
    if (mode != Mode::Shape || !shapePending || now < nextPreview) return;
    if (preview.empty() && (last - origin).lengthSq() < 9.0f) return;
    shape(last, true);
    shapePending = false;
    int area = preview.width() * preview.height();
    nextPreview = now + (area > 500000 ? 60 : area > 100000 ? 45 : 32);
}

void NotesWorkspace::drawCursor(Vec2 pos) {
    RectI dirty = preview;
    int x = int(std::lround(pos.x)), y = int(std::lround(pos.y));
    preview = RectI{x - 15, y - 15, x + 16, y + 16}.clipped(surface.width, surface.height);
    surface.fillRect(x - 12, y - 1, x + 13, y + 2, 0);
    surface.fillRect(x - 1, y - 12, x + 2, y + 13, 0);
    dirty.include(preview);
    if (ui.overChrome(dirty)) overlay();
    pending.merge(RefreshKind::Fast, dirty);
}

void NotesWorkspace::shape(Vec2 pos, bool livePreview) {
    ShapeBuilder::build(ui.activeShape, origin, pos, canvas.camera, livePreview, stroke.points);
    const RectI previous = preview;
    RectI dirty = previous;
    preview = inkBounds(stroke, canvas.camera).clipped(surface.width, surface.height);
    dirty.include(preview);
    RefreshKind kind;
    directShape = directShape && ui.hidden && ui.hint.empty() && !ui.overChrome(dirty);
    if (directShape) {
        shapeUnderlay.restore(surface);
        if (livePreview) shapeUnderlay.capture(surface, stroke, canvas.camera);
        rasterizeStrokeBounded(surface, stroke, canvas.camera, &preview);
        kind = inkRefresh(stroke);
    } else {
        shapeUnderlay.clear();
        kind = canvas.render(surface, dirty, &stroke);
    }
    if (ui.overChrome(dirty)) overlay();
    pending.merge(livePreview ? kind : RefreshKind::Partial, dirty);
}

RectI NotesWorkspace::screenBounds(const RectF& bounds, const Camera& view) const {
    if (bounds.empty()) return {};
    auto a = view.worldToScreen(bounds.x0, bounds.y0);
    auto b = view.worldToScreen(bounds.x1, bounds.y1);
    return RectI{int(a.x) - 4, int(a.y) - 4, int(b.x) + 5, int(b.y) + 5}
        .clipped(surface.width, surface.height);
}

void NotesWorkspace::erase(Vec2 pos) {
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

void NotesWorkspace::paintErasure() {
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
        constexpr int r = 16;
        static constexpr int kRingPts[16][2] = {
            {16, 0},   {15, 6},   {11, 11},  {6, 15},
            {0, 16},   {-6, 15},  {-11, 11}, {-15, 6},
            {-16, 0},  {-15, -6}, {-11, -11},{-6, -15},
            {0, -16},  {6, -15},  {11, -11}, {15, -6},
        };
        eraserRingRect = RectI{cx - r - 2, cy - r - 2, cx + r + 3, cy + r + 3}.clipped(surface.width, surface.height);
        for (int i = 0; i < 16; ++i) {
            const int j = (i + 1) & 15;
            surface.drawLineBresenham(cx + kRingPts[i][0], cy + kRingPts[i][1],
                                      cx + kRingPts[j][0], cy + kRingPts[j][1], 60);
        }
        dirty.include(eraserRingRect);
    } else {
        eraserRingRect = {};
    }
    if (dirty.empty()) return;
    if (ui.overChrome(dirty)) overlay();
    pending.merge(kind, dirty);
}

// Camera navigation and preview updates.
void NotesWorkspace::previewNavigation(int64_t now) {
    if (!navigationPending || now < nextPan) return;
    if (host_ && host_->navigationReady && !host_->navigationReady()) return;
    presentNavigation(now);
}

void NotesWorkspace::presentNavigation(int64_t now) {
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
        panTiles.reset(cam);
        pending.merge(RefreshKind::Fast, dirty);
        return;
    }
    fixedPaperPreview = false;
    if (renderedFast || (ui.panel != Controls::Panel::None && !selecting()) || !ui.hint.empty() || renderedCamera.zoom != cam.zoom ||
        std::abs(dx) >= w / 2 || std::abs(dy) >= h / 2) {
        navigationPending = false;
        // Skip curves and the dot grid during pinch. Draw both again on lift.
        restoreNavigationMap();
        RectI dirty = navigationPreview.draw(canvas, surface, navContentBounds, ui.hidden && ui.hint.empty());
        dirty.include(ui.miniMapRect().clipped(w, h));
        paintNavigationMap();
        if (!ui.hidden) {
            dirty.include(ui.dockRect().clipped(w, h));
            overlay();
        }
        pending.merge(RefreshKind::Fast, dirty);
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
        if (!br.empty()) canvas.render(surface, br);
    }
    if (!ui.hidden) canvas.render(surface, ui.dockRect());
    if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection())
        canvas.render(surface, selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad));
    surface.pixels.shift(ptrdiff_t(dy) * w + dx);
    int left = std::max(0, dx);
    // Exposed strips must use the same pixel-aligned camera as the shifted pixels.
    cam = panTiles.shift(dx, dy);
    if (dx) panTiles.draw(canvas, surface, dx > 0 ? RectI{0, 0, dx, h} : RectI{w + dx, 0, w, h});
    if (dy) {
        int right = w + std::min(dx, 0);
        panTiles.draw(canvas, surface, dy > 0 ? RectI{left, 0, right, dy} : RectI{left, h + dy, right, h});
    }
    renderedCamera = cam;
    cam = target;
    paintNavigationMap();
    if (!ui.hidden) overlay();
    pending.merge(RefreshKind::Fast, {0, 0, w, h});
}

void NotesWorkspace::navigate(Vec2 center, float distance, Mode type) {
    auto& cam = canvas.camera;
    if (mode != type) {
        const bool continuingNavigation =
            (mode == Mode::Pan || mode == Mode::Pinch) &&
            (type == Mode::Pan || type == Mode::Pinch);
        mode = type;
        if (!continuingNavigation) {
            panTiles.reset(cam);
            navigationPreview.invalidate();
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
        pinching = false;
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
    float change = ui.zoomLocked ? 0.f : std::abs(distance - initialSpan);
    if (!moved && !pinching && (center - gestureStart).lengthSq() < 81.0f && change < 26.0f) return;
    // A 42 px dead zone keeps ordinary two-finger pans on the memmove path.
    if (!pinching && change >= 42.0f) pinching = true;
    Camera next;
    next.zoom = pinching ? std::clamp(initialZoom * distance / initialSpan,
                                     Camera::kMinZoom, Camera::kMaxZoom) : initialZoom;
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

void NotesWorkspace::cancelPreview() {
    grayInk = {};
    clearMiniMap();
    RectI dirty;
    if (mode == Mode::Ink) {
        stroke.recomputeBounds();
        dirty = screenBounds(stroke.bounds);
    } else if (mode == Mode::Shape) {
        dirty = preview;
        shapeUnderlay.clear();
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
    setBadgeHidden(false, true);
}

} // namespace inkcanvas
