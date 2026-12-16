#pragma once

#include "note_types.hpp"
#include "objects.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace inkcanvas {

// Interactive placement, drag-move, and 4-corner proportional resize controller
// for photos and text labels. Uses lightweight 1-bit wireframe previews during
// active drags/resizes to eliminate E-Ink grayscale lag, then settles crisply on lift.
class DraftController {
public:
    enum class Corner : int8_t {
        None = -1,
        TopLeft = 0,
        TopRight = 1,
        BottomLeft = 2,
        BottomRight = 3,
    };

    static constexpr int kHandleHalf = 11;    // Visual 22x22 px corner handle
    static constexpr int kHandleHitPad = 34;  // Generous 68x68 px touch/pen target
    static constexpr int kBorderPad = 6;
    static constexpr int kWireRefreshPad = kHandleHalf + 6;
    static constexpr int kMinScreenDim = 36;

    BoardItem item;
    size_t index = 0;
    bool active = false;
    bool existing = false;
    bool interacting = false; // true while actively dragging or resizing
    bool dirty = false;
    int64_t nextPaintMs = 0;

    Corner activeCorner = Corner::None;
    Vec2 dragOffset{};
    Vec2 anchorWorld{};       // Opposite corner pinned during corner-drag resize
    RectI lastPainted{};      // Last bounding rect painted onto surface

    void reset() {
        item = {};
        index = 0;
        active = false;
        existing = false;
        interacting = false;
        dirty = false;
        nextPaintMs = 0;
        activeCorner = Corner::None;
        lastPainted = {};
    }

    void begin(BoardItem nextItem, size_t idx, size_t existingCount,
               int screenW, int canvasH, const Camera& cam) {
        reset();
        item = std::move(nextItem);
        index = idx;
        existing = idx < existingCount;
        active = true;
        if (!existing && item.bitmap) {
            bool isText = !item.text.empty();
            float fit = std::min(screenW * 0.78f / item.bitmap->width,
                                 canvasH * 0.68f / item.bitmap->height);
            item.scale = std::min(fit, isText ? 1.6f : 1.0f) / cam.zoom;
            centerAt(cam.screenToWorld(screenW * 0.5f, canvasH * 0.5f));
        }
    }

    void centerAt(Vec2 worldCenter) {
        auto b = item.bounds();
        item.origin = worldCenter - Vec2{b.width(), b.height()} * 0.5f;
    }

    // Hit-test the 4 corner handles in screen coordinates (returns nearest corner within hit radius)
    Corner hitCorner(Vec2 pos, const Camera& cam) const {
        if (!active || !item.bitmap) return Corner::None;
        RectI box = item.screen(cam);
        Vec2 corners[4] = {
            {float(box.x0), float(box.y0)},
            {float(box.x1), float(box.y0)},
            {float(box.x0), float(box.y1)},
            {float(box.x1), float(box.y1)},
        };
        float bestD2 = float(kHandleHitPad * kHandleHitPad);
        Corner best = Corner::None;
        for (int i = 0; i < 4; ++i) {
            float d2 = (pos - corners[i]).lengthSq();
            if (d2 <= bestD2) {
                bestD2 = d2;
                best = static_cast<Corner>(i);
            }
        }
        return best;
    }

    // Start dragging body or resizing via a corner handle.
    // When `allowTapMove` is true (stylus), tapping outside centers the object there;
    // when false (finger), stray outside taps are ignored so palms never teleport items.
    bool startInteraction(Vec2 pos, const Camera& cam, bool allowTapMove = false) {
        if (!active || !item.bitmap) return false;
        Corner c = hitCorner(pos, cam);
        if (c != Corner::None) {
            activeCorner = c;
            interacting = true;
            RectF wb = item.bounds();
            switch (c) {
                case Corner::TopLeft:     anchorWorld = {wb.x1, wb.y1}; break;
                case Corner::TopRight:    anchorWorld = {wb.x0, wb.y1}; break;
                case Corner::BottomLeft:  anchorWorld = {wb.x1, wb.y0}; break;
                case Corner::BottomRight: anchorWorld = {wb.x0, wb.y0}; break;
                default: break;
            }
            return true;
        }
        RectI box = item.screen(cam);
        if (box.expanded(18).contains(int(pos.x), int(pos.y))) {
            activeCorner = Corner::None;
            interacting = true;
            dragOffset = pos - Vec2{float(box.x0), float(box.y0)};
            return true;
        }
        if (allowTapMove) {
            activeCorner = Corner::None;
            interacting = true;
            dragOffset = Vec2{box.width() * 0.5f, box.height() * 0.5f};
            return true;
        }
        return false;
    }

    void updateMove(Vec2 pos, int screenW, int canvasH, const Camera& cam) {
        if (!active || !item.bitmap) return;
        RectI box = item.screen(cam);
        Vec2 p = pos - dragOffset;
        // Keep at least 64 px of the item reachable inside the viewport
        constexpr float kKeep = 64.0f;
        float minX = std::min(0.0f, kKeep - float(box.width()));
        float maxX = std::max(float(screenW - box.width()), float(screenW) - kKeep);
        float minY = std::min(0.0f, kKeep - float(box.height()));
        float maxY = std::max(float(canvasH - box.height()), float(canvasH) - kKeep);
        p.x = std::clamp(p.x, minX, maxX);
        p.y = std::clamp(p.y, minY, maxY);
        item.origin = cam.screenToWorld(p.x, p.y);
        dirty = true;
    }

    void updateResize(Vec2 pos, int screenW, int canvasH, const Camera& cam) {
        if (!active || !item.bitmap || activeCorner == Corner::None) return;
        Vec2 wp = cam.screenToWorld(pos.x, pos.y);
        float bw = float(item.bitmap->width);
        float bh = float(item.bitmap->height);
        if (bw <= 0 || bh <= 0) return;

        float dx = 0.0f, dy = 0.0f;
        switch (activeCorner) {
            case Corner::TopLeft:     dx = anchorWorld.x - wp.x; dy = anchorWorld.y - wp.y; break;
            case Corner::TopRight:    dx = wp.x - anchorWorld.x; dy = anchorWorld.y - wp.y; break;
            case Corner::BottomLeft:  dx = anchorWorld.x - wp.x; dy = wp.y - anchorWorld.y; break;
            case Corner::BottomRight: dx = wp.x - anchorWorld.x; dy = wp.y - anchorWorld.y; break;
            default: return;
        }

        // Project onto aspect-ratio diagonal for smooth proportional scaling
        float maxDim = std::max(bw, bh);
        float minScale = float(kMinScreenDim) / (maxDim * cam.zoom);
        float maxWorldSpan = 3.0f * float(std::max(screenW, canvasH)) / cam.zoom;
        float maxScale = std::min(512.0f, maxWorldSpan / maxDim);

        float scaleX = dx / bw;
        float scaleY = dy / bh;
        float chosen = std::clamp(std::max(scaleX, scaleY), minScale, maxScale);
        if (!std::isfinite(chosen) || chosen <= 0.0f) return;
        item.scale = chosen;

        float newW = bw * chosen;
        float newH = bh * chosen;
        switch (activeCorner) {
            case Corner::TopLeft:     item.origin = {anchorWorld.x - newW, anchorWorld.y - newH}; break;
            case Corner::TopRight:    item.origin = {anchorWorld.x, anchorWorld.y - newH}; break;
            case Corner::BottomLeft:  item.origin = {anchorWorld.x - newW, anchorWorld.y}; break;
            case Corner::BottomRight: item.origin = anchorWorld; break;
            default: break;
        }
        dirty = true;
    }

    void endInteraction() {
        interacting = false;
        activeCorner = Corner::None;
    }

    // Draw selection frame + 4 crisp corner handles onto `surface`
    static void drawHandles(Surface8& surface, const RectI& box, int maxY, bool wireframeOnly) {
        RectI border = box.expanded(kBorderPad);
        int clipH = std::min(surface.height, maxY);
        auto drawClippedBox = [&](int x0, int y0, int x1, int y1, int thick, uint8_t color) {
            RectI r = RectI{x0, y0, x1, y1}.clipped(surface.width, clipH);
            if (!r.empty()) surface.strokeRect(r.x0, r.y0, r.x1, r.y1, thick, color);
        };

        // White halo + crisp black frame so outline pops over both dark photos & white paper
        drawClippedBox(border.x0 - 1, border.y0 - 1, border.x1 + 1, border.y1 + 1, 5, 255);
        drawClippedBox(border.x0, border.y0, border.x1, border.y1, wireframeOnly ? 3 : 2, 0);

        if (wireframeOnly) {
            // Subtle center crosshair for accurate alignment during fast wireframe drag
            int cx = (box.x0 + box.x1) / 2;
            int cy = (box.y0 + box.y1) / 2;
            if (cy >= 12 && cy < clipH - 12 && cx >= 12 && cx < surface.width - 12) {
                surface.fillRect(cx - 10, cy - 1, cx + 11, cy + 2, 0);
                surface.fillRect(cx - 1, cy - 10, cx + 2, cy + 11, 0);
            }
        }

        // 4 corner resize handles (white core + bold black outline)
        int cx[4] = {box.x0, box.x1, box.x0, box.x1};
        int cy[4] = {box.y0, box.y0, box.y1, box.y1};
        for (int i = 0; i < 4; ++i) {
            RectI h = RectI{cx[i] - kHandleHalf, cy[i] - kHandleHalf,
                            cx[i] + kHandleHalf + 1, cy[i] + kHandleHalf + 1}
                          .clipped(surface.width, clipH);
            if (h.empty()) continue;
            surface.fillRect(h.x0, h.y0, h.x1, h.y1, 255);
            surface.strokeRect(h.x0, h.y0, h.x1, h.y1, 3, 0);
        }
    }

    // Paint either fast 1-bit wireframe (while actively dragging/resizing large images)
    // or crisp full-resolution bitmap + handles (on lift / static / small labels).
    // Returns dirty screen rect to refresh.
    RectI paint(Surface8& surface, const Surface8& background, const Camera& cam,
                int canvasH, bool wireframeMode, int64_t nowMs) {
        if (!active || !item.bitmap) return {};
        RectI box = item.screen(cam);
        RectI clip{0, 0, surface.width, canvasH};
        RectI curDirty = box.expanded(kWireRefreshPad).clipped(surface.width, canvasH);

        // Restore previous draft area from clean background snapshot
        if (!lastPainted.empty()) {
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height,
                                         surface.width, 8, lastPainted);
        }

        if (!wireframeMode) {
            item.draw(surface, cam, clip);
        }
        drawHandles(surface, box, canvasH, wireframeMode);

        RectI changed = curDirty;
        changed.include(lastPainted);
        lastPainted = curDirty;
        nextPaintMs = nowMs + (wireframeMode ? 24 : 40);
        dirty = false;
        return changed;
    }
};

} // namespace inkcanvas
