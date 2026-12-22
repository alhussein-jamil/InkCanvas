#pragma once

#include "canvas.hpp"
#include "../gfx/row_sampler.hpp"
#include <array>
#include <cstring>

namespace inkcanvas {

// Pan only requests the uncovered strips. Anchor tiles to the first
// camera so fractional zoom cannot accumulate rounding error across seams.
class PanTiles {
    static constexpr int side = 128;
    struct Tile {
        Surface8 image;
        int x = 0, y = 0;
        bool valid = false;
    };
    std::array<Tile, 64> slots; // At most 1 MiB of grayscale pixels.
    Camera origin;
    int offsetX = 0, offsetY = 0;

    static int base(int p) { return p - ((p % side + side) % side); }

public:
    void reset(Camera cam) {
        origin = cam;
        offsetX = offsetY = 0;
        for (auto& tile : slots) tile.valid = false;
    }

    Camera shift(int dx, int dy) {
        offsetX -= dx;
        offsetY -= dy;
        return {origin.x + offsetX / origin.zoom, origin.y + offsetY / origin.zoom, origin.zoom};
    }

    void draw(const Canvas& canvas, Surface8& dst, RectI strip) {
        strip = strip.clipped(dst.width, dst.height);
        if (strip.empty()) return;
        auto a = canvas.camera.screenToWorld(strip.x0 - 4, strip.y0 - 4);
        auto b = canvas.camera.screenToWorld(strip.x1 + 4, strip.y1 + 4);
        if (!canvas.contentBounds().intersects({a.x, a.y, b.x, b.y})) {
            dst.drawTemplate(canvas.bg_template, canvas.camera, strip);
            return;
        }
        if (canvas.strokeCount() < 400 || std::min(strip.width(), strip.height()) < 12 ||
            strip.width() * strip.height() > 256 * 1024) {
            canvas.render(dst, strip);
            return;
        }
        for (int y = base(offsetY + strip.y0); y < offsetY + strip.y1; y += side) {
            for (int x = base(offsetX + strip.x0); x < offsetX + strip.x1; x += side) {
                auto& tile = slots[(unsigned(x / side) * 31 + unsigned(y / side)) % slots.size()];
                if (!tile.valid || tile.x != x || tile.y != y) {
                    tile.image.resize(side, side);
                    Camera view{origin.x + x / origin.zoom, origin.y + y / origin.zoom, origin.zoom};
                    canvas.renderAt(tile.image, {0, 0, side, side}, view);
                    tile.x = x;
                    tile.y = y;
                    tile.valid = true;
                }
                int left = x - offsetX, top = y - offsetY;
                int start = std::max(strip.x0, left);
                int count = std::min(strip.x1, left + side) - start;
                for (int row = std::max(top, strip.y0); row < std::min(top + side, strip.y1); ++row)
                    std::memcpy(dst.pixels.data() + size_t(row) * dst.width + start,
                                tile.image.pixels.data() + (row - top) * side + (start - left), count);
            }
        }
    }
};

// One gesture owns one clean draft. Never resample a previous preview or
// include the toolbar, minimap or paper in the cache.
class NavigationPreview {
    Surface8 draft;
    Camera source;
    bool valid = false;
    bool hasPainted = false;
    RowSampler columns;
    RectI painted;
    RectI draftDirty;

    static RectI projected(RectF bounds, Camera cam, int width, int height) {
        if (bounds.empty()) return {0, 0, width, height};
        auto a = cam.worldToScreen(bounds.x0, bounds.y0);
        auto b = cam.worldToScreen(bounds.x1, bounds.y1);
        return RectI{int(a.x) - 8, int(a.y) - 8, int(b.x) + 9, int(b.y) + 9}.clipped(width, height);
    }

    static void clearOutside(Surface8& dst, RectI old, RectI next) {
        if (old.empty()) return;
        if (next.empty()) {
            dst.fillRect(old.x0, old.y0, old.x1, old.y1, 255);
            return;
        }
        dst.fillRect(old.x0, old.y0, old.x1, std::min(old.y1, next.y0), 255);
        dst.fillRect(old.x0, std::max(old.y0, next.y1), old.x1, old.y1, 255);
        int y0 = std::max(old.y0, next.y0), y1 = std::min(old.y1, next.y1);
        dst.fillRect(old.x0, y0, std::min(old.x1, next.x0), y1, 255);
        dst.fillRect(std::max(old.x0, next.x1), y0, old.x1, y1, 255);
    }

public:
    void invalidate() { valid = false; hasPainted = false; painted = {}; }

    RectI draw(const Canvas& canvas, Surface8& dst, const RectF& bounds, bool clean) {
        const auto& cam = canvas.camera;
        const int w = dst.width, h = dst.height;
        const RectI full{0, 0, w, h};
        const RectI old = (hasPainted && clean) ? painted : full;
        if (size_t(w) * h > 4 * 1024 * 1024 || (canvas.strokeCount() < 64 && canvas.items.empty())) {
            valid = false;
            RectI view = projected(bounds, cam, w, h);
            RectI dirty = old;
            dirty.include(view);
            dirty = dirty.clipped(w, h);
            clearOutside(dst, old, view);
            if (!view.empty()) canvas.renderAt(dst, view, cam, nullptr, -1, true);
            painted = clean ? view : full;
            hasPainted = clean;
            return dirty;
        }
        RectI view = projected(bounds, cam, w, h);
        RectI dirty = old;
        dirty.include(view);
        dirty = dirty.clipped(w, h);
        clearOutside(dst, old, view);
        painted = clean ? view : full;
        hasPainted = clean;
        if (view.empty()) return dirty;
        // Render slightly farther out so every source pixel survives the
        // enlargement. Rebuild before any viewport edge leaves the draft.
        auto start = source.worldToScreen(cam.x, cam.y);
        float step = source.zoom / cam.zoom;
        if (!valid || draft.width != w || draft.height != h ||
            step < .65f || step > 1 || start.x < 0 || start.y < 0 ||
            start.x + w * step > w || start.y + h * step > h) {
            if (draft.width != w || draft.height != h) {
                draft.resize(w, h);
                draft.clear(255);
                draftDirty = {};
            } else if (!draftDirty.empty()) {
                draft.fillRect(draftDirty.x0, draftDirty.y0, draftDirty.x1, draftDirty.y1, 255);
                draftDirty = {};
            }
            // Leave room in the direction of travel so a continuous
            // pinch does not keep crossing the same scale boundary.
            const float scale = valid && step < .65f ? .93f : .66f;
            source.zoom = scale * cam.zoom;
            start = {.5f * (1 - scale) * w, .5f * (1 - scale) * h};
            source.x = cam.x - start.x / source.zoom;
            source.y = cam.y - start.y / source.zoom;
            step = source.zoom / cam.zoom;
            // Include the complete sampling footprint at the view boundary.
            auto ink = projected(bounds, source, w, h);
            RectI renderRect = ink.expanded(8).clipped(w, h);
            if (!renderRect.empty()) {
                canvas.renderAt(draft, renderRect, source, nullptr, -1, true);
                draftDirty = renderRect;
            }
            valid = true;
        }

        const auto [left, top, right, bottom] = view;
        columns.prepare(right - left, w, [&](int x) {
            return std::min(w - 1, int(start.x + (left + x + .5f) * step));
        });
        int previous = -1;
        for (int y = top; y < bottom; ++y) {
            auto* row = dst.pixels.data() + size_t(y) * w;
            int sy = std::min(h - 1, int(start.y + (y + .5f) * step));
            if (previous == sy) {
                std::memcpy(row + left, row - w + left, right - left);
                continue;
            }
            previous = sy;
            const auto* src = draft.pixels.data() + size_t(sy) * w;
            columns.draw(row + left, src);
        }
        return dirty;
    }
};

} // namespace inkcanvas
