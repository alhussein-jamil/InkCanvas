#pragma once

#include "note_types.hpp"
#include "objects.hpp"
#include "rasterizer.hpp"
#include "spatial_index.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace inkcanvas {

struct HistoryAction {
    enum class Kind : uint8_t {
        AddStrokes,
        RemoveStrokes,
        TransformStrokes,
        Items,
        DocumentMetadata,
    };
    std::optional<std::vector<BoardItem>> items;
    RectF repaintBounds;
    Kind kind = Kind::AddStrokes;
    std::vector<Stroke> strokes;
    std::vector<Stroke> fragments; // replacement pieces after a brush erasure
    size_t inkBytes = 0;
    std::vector<LayerInfo> layers;
    uint32_t activeLayer = 1;
    std::vector<std::pair<uint32_t, uint32_t>> strokeLayers;
    std::vector<uint32_t> itemLayers;
};

class Canvas {
public:
    Camera camera;
    TemplateType bg_template = TemplateType::DotGrid;
    std::vector<Bookmark> bookmarks;
    std::vector<LayerInfo> layers{{}};
    uint32_t activeLayerId = 1;

    static constexpr uint32_t maxStrokePoints = 1000000, maxStrokes = 2000000;
    static constexpr size_t maxItems = 64, maxPixels = 12 * 1024 * 1024;
    std::vector<BoardItem> items;

    // At the end of the list, append. A null replacement removes the item.
    bool changeItem(size_t index, const BoardItem* replacement) {
        if (index > items.size() || (index == items.size() && (!replacement || index >= maxItems)))
            return false;
        uint32_t target = index < items.size() ? items[index].layer_id : activeLayerId;
        if (!layerVisible(target) || layerLocked(target)) return false;
        if (replacement && !replacement->bitmap) return false;
        size_t pixels = replacement ? replacement->bitmap->pixels.size() : 0;
        for (size_t i = 0; i < items.size(); ++i)
            if (i != index) pixels += items[i].bitmap->pixels.size();
        if (pixels > maxPixels) return false;
        HistoryAction act;
        act.kind = HistoryAction::Kind::Items;
        act.items = items;
        if (index < items.size()) act.repaintBounds = items[index].bounds();
        if (replacement) {
            BoardItem placed = *replacement;
            placed.layer_id = (index < items.size()) ? items[index].layer_id : activeLayerId;
            act.repaintBounds.include(placed.bounds());
            if (index < items.size()) items[index] = placed;
            else if (!placed.text.empty()) items.push_back(placed);
            else {
                // Keep labels above images, even when the image was added later.
                auto firstLabel = std::find_if(items.begin(), items.end(),
                    [](const BoardItem& item) { return !item.text.empty(); });
                items.insert(firstLabel, placed);
            }
        } else items.erase(items.begin() + index);
        selected_items_.reset();
        pushUndo(std::move(act));
        markChanged();
        return true;
    }

    bool dirty_flag = false; // unsaved changes
    uint64_t revision = 0;
    void markChanged() {
        dirty_flag = true;
        ++revision;
    }

    size_t strokeCount() const { return stroke_order_.size(); }
    bool canUndo() const { return !undo_stack_.empty(); }
    bool canRedo() const { return !redo_stack_.empty(); }
    bool hasSelection() const { return !selected_ids_.empty() || selected_items_.any(); }
    const std::vector<uint32_t>& strokeOrder() const { return stroke_order_; }

    const LayerInfo* findLayer(uint32_t id) const {
        for (const auto& layer : layers)
            if (layer.id == id) return &layer;
        return nullptr;
    }

    bool layerVisible(uint32_t id) const {
        const LayerInfo* layer = findLayer(id);
        return !layer || layer->visible;
    }

    bool layerLocked(uint32_t id) const {
        const LayerInfo* layer = findLayer(id);
        return !layer || layer->locked;
    }

    uint32_t addLayer(const std::string& name = "") {
        if (layers.size() >= 64) return 0;
        uint32_t id = 1;
        while (findLayer(id)) ++id;
        LayerInfo layer;
        layer.id = id;
        layer.name = name.empty() ? "Layer " + std::to_string(layers.size() + 1) : name;
        HistoryAction act;
        act.kind = HistoryAction::Kind::DocumentMetadata;
        act.layers = layers;
        act.activeLayer = activeLayerId;
        pushUndo(std::move(act));
        layers.push_back(std::move(layer));
        activeLayerId = id;
        markChanged();
        return id;
    }

    bool renameLayer(uint32_t id, const std::string& name) {
        if (name.empty() || name.size() > 64) return false;
        for (auto& layer : layers) {
            if (layer.id != id) continue;
            if (layer.name == name) return true;
            HistoryAction act;
            act.kind = HistoryAction::Kind::DocumentMetadata;
            act.layers = layers;
            act.activeLayer = activeLayerId;
            pushUndo(std::move(act));
            layer.name = name;
            markChanged();
            return true;
        }
        return false;
    }

    bool setActiveLayer(uint32_t id) {
        if (!findLayer(id) || activeLayerId == id) return activeLayerId == id;
        activeLayerId = id;
        markChanged();
        return true;
    }

    bool setLayerVisible(uint32_t id, bool visible) {
        for (auto& layer : layers) {
            if (layer.id != id) continue;
            if (layer.visible == visible) return true;
            HistoryAction act;
            act.kind = HistoryAction::Kind::DocumentMetadata;
            act.layers = layers;
            act.activeLayer = activeLayerId;
            pushUndo(std::move(act));
            layer.visible = visible;
            strokeBoundsDirty_ = true;
            if (!visible) clearSelection();
            markChanged();
            return true;
        }
        return false;
    }

    bool setLayerLocked(uint32_t id, bool locked) {
        for (auto& layer : layers) {
            if (layer.id != id) continue;
            if (layer.locked == locked) return true;
            HistoryAction act;
            act.kind = HistoryAction::Kind::DocumentMetadata;
            act.layers = layers;
            act.activeLayer = activeLayerId;
            pushUndo(std::move(act));
            layer.locked = locked;
            if (locked) clearSelection();
            markChanged();
            return true;
        }
        return false;
    }

    bool removeLayer(uint32_t id) {
        if (layers.size() <= 1) return false;
        auto it = std::find_if(layers.begin(), layers.end(), [id](const LayerInfo& layer) {
            return layer.id == id;
        });
        if (it == layers.end()) return false;
        uint32_t fallback = it == layers.begin() ? layers[1].id : layers[0].id;
        HistoryAction act;
        act.kind = HistoryAction::Kind::DocumentMetadata;
        act.layers = layers;
        act.activeLayer = activeLayerId;
        act.itemLayers.reserve(items.size());
        for (const auto& item : items) act.itemLayers.push_back(item.layer_id);
        act.strokeLayers.reserve(stroke_order_.size());
        for (uint32_t strokeId : stroke_order_) {
            auto stroke = strokes_.find(strokeId);
            if (stroke != strokes_.end()) act.strokeLayers.emplace_back(strokeId, stroke->second.layer_id);
        }
        pushUndo(std::move(act));
        for (auto& kv : strokes_) if (kv.second.layer_id == id) kv.second.layer_id = fallback;
        for (auto& item : items) if (item.layer_id == id) item.layer_id = fallback;
        strokeBoundsDirty_ = true;
        layers.erase(it);
        if (activeLayerId == id) activeLayerId = fallback;
        markChanged();
        return true;
    }

    const Stroke* findStroke(uint32_t id) const {
        auto it = strokes_.find(id);
        return (it != strokes_.end()) ? &it->second : nullptr;
    }

    bool layerHasContent(uint32_t id) const {
        for (const auto& item : items) if (item.layer_id == id) return true;
        for (uint32_t strokeId : stroke_order_) {
            auto it = strokes_.find(strokeId);
            if (it != strokes_.end() && it->second.layer_id == id) return true;
        }
        return false;
    }

    bool clearLayer(uint32_t id) {
        const auto* layer = findLayer(id);
        if (!layer || !layer->visible || layer->locked) return false;
        HistoryAction act;
        act.kind = HistoryAction::Kind::RemoveStrokes;
        for (const auto& item : items) {
            if (item.layer_id != id) continue;
            if (!act.items) act.items = items;
            act.repaintBounds.include(item.bounds());
        }
        if (act.items) std::erase_if(items, [id](const auto& item) { return item.layer_id == id; });
        // Removal swaps the final ID into the vacant slot. Walk backwards
        // so every stroke is visited once, including on densely inked pages.
        for (size_t i = stroke_order_.size(); i > 0; --i) {
            auto strokeId = stroke_order_[i-1];
            auto& ink = strokes_.at(strokeId);
            if (ink.layer_id != id) continue;
            act.strokes.push_back(std::move(ink));
            removeStrokeInternal(strokeId);
        }
        if (act.strokes.empty() && !act.items) return false;
        pushUndo(std::move(act));
        clearSelection();
        markChanged();
        return true;
    }

    void resetEmpty() {
        items.clear();
        strokes_.clear();
        stroke_order_.clear();
        stroke_pos_.clear();
        index_.clear();
        strokeBounds_ = {};
        strokeBoundsDirty_ = false;
        undo_stack_.clear();
        redo_stack_.clear();
        clearSelection();
        bookmarks.clear();
        layers = {{}};
        activeLayerId = 1;
        camera = Camera{};
        next_id_ = 1;
        dirty_flag = false;
    }

    // Keep a continuous pen contact one undo action across wire-format boundaries.
    bool commitInk(Stroke ink, size_t limit = maxStrokePoints) {
        if (ink.points.empty() || limit < 2 || limit > maxStrokePoints) return false;
        const size_t parts = ink.points.size() == 1 ? 1 : 1 + (ink.points.size() - 2) / (limit - 1);
        ink.id = ink.order = 0;
        if (strokeCount() + parts > maxStrokes || parts > UINT32_MAX - next_id_) return false;
        if (parts == 1) return addStroke(std::move(ink)) != 0;
        HistoryAction act;
        act.kind = HistoryAction::Kind::AddStrokes;
        auto points = std::move(ink.points);
        ink.samples = {};
        ink.order = next_id_;
        for (size_t first = 0; first + 1 < points.size(); first += limit - 1) {
            Stroke piece = ink;
            auto last = std::min(points.size(), first + limit);
            piece.points.assign(points.begin() + first, points.begin() + last);
            trackAddition(act, addStroke(std::move(piece), false));
        }
        pushUndo(std::move(act));
        return true;
    }

    uint32_t addStroke(Stroke s, bool record_undo = true) {
        if (s.points.empty() || s.id == UINT32_MAX || (!s.id && next_id_ == UINT32_MAX)) return 0;
        if (s.id == 0) {
            s.id = next_id_++;
        } else {
            next_id_ = std::max(next_id_, s.id + 1);
        }
        if (!s.order) s.order = s.id;
        s.recomputeBounds();
        uint32_t id = s.id;
        index_.insert(id, s.bounds);
        if (layerVisible(s.layer_id)) strokeBounds_.include(s.bounds);
        strokes_[id] = std::move(s);
        stroke_pos_[id] = stroke_order_.size();
        stroke_order_.push_back(id);
        if (record_undo) {
            HistoryAction act;
            act.kind = HistoryAction::Kind::AddStrokes;
            trackAddition(act, id);
            pushUndo(std::move(act));
        }
        markChanged();
        return id;
    }

    // Undo keeps the original and final pieces, not each cut along the drag.
    struct Erasure {
        std::vector<Stroke> originals;
        std::unordered_set<uint32_t> pieces;
        bool started = false;
        bool dirty_before = false;
    };

    // One spatial query and at most one split per stroke per input batch.
    RectF eraseBatch(Erasure& drag, const std::vector<Vec2>& centers, float radius, bool brush) {
        if (!drag.started) {
            drag.started = true;
            drag.dirty_before = dirty_flag;
        }
        RectF area, affected;
        for (auto p : centers) area.include(p.x, p.y, radius + kMinDotRadius / camera.zoom);
        index_.query(area, erase_ids_scratch_);
        for (auto id : erase_ids_scratch_) {
            auto sit = strokes_.find(id);
            if (sit == strokes_.end()) continue;
            auto& source = sit->second;
            if (!layerVisible(source.layer_id) || layerLocked(source.layer_id)) continue;
            if (!source.bounds.intersects(area)) continue;
            if (!eraseStroke(source, area, centers, radius, brush, drag)) continue;
            Stroke s = std::move(source);
            removeStrokeInternal(id);
            markChanged();
            if (brush) {
                affected.include(area.x0, area.y0, s.base_width * 4.5f + 2 / camera.zoom);
                affected.include(area.x1, area.y1, s.base_width * 4.5f + 2 / camera.zoom);
            } else {
                affected.include(s.bounds);
            }
            if (!drag.pieces.erase(id))
                drag.originals.push_back(std::move(s));
        }
        return affected;
    }

    void cancelErasure(Erasure& drag) {
        if (!drag.started) return;
        for (auto id : drag.pieces) removeStrokeInternal(id);
        for (auto& s : drag.originals) addStroke(std::move(s), false);
        dirty_flag = drag.dirty_before;
        drag = {};
    }

    void finishErasure(Erasure& drag) {
        if (!drag.started) return;
        std::vector<Stroke> pieces;
        pieces.reserve(drag.pieces.size());
        for (auto id : drag.pieces) {
            auto it = strokes_.find(id);
            if (it != strokes_.end()) pieces.push_back(it->second);
        }
        recordErasure(std::move(drag.originals), std::move(pieces));
        drag = {};
    }

    void recordErasure(std::vector<Stroke> removed, std::vector<Stroke> pieces = {}) {
        if (removed.empty()) return;
        HistoryAction action;
        action.kind = HistoryAction::Kind::RemoveStrokes;
        action.strokes = std::move(removed);
        action.fragments = std::move(pieces);
        pushUndo(std::move(action));
    }

    size_t selectByLasso(const std::vector<Vec2>& poly_world) {
        clearSelection();
        if (poly_world.size() < 3) return 0;
        RectF bb;
        for (const auto& p : poly_world) bb.include(p.x, p.y);

        index_.query(bb, erase_ids_scratch_);
        for (uint32_t id : erase_ids_scratch_) {
            auto it = strokes_.find(id);
            if (it == strokes_.end() || !it->second.bounds.intersects(bb)) continue;
            if (!layerVisible(it->second.layer_id) || layerLocked(it->second.layer_id)) continue;
            const auto& pts = it->second.points;
            if (pts.empty()) continue;
            size_t inside = 0, outside = 0;
            const size_t step = std::max<size_t>(1, pts.size() / 16);
            const size_t count = (pts.size() - 1) / step + 1;
            const size_t needed = (count + 1) / 2;
            for (size_t i = 0; i < pts.size(); i += step) {
                if (pointInPolygon({pts[i].x, pts[i].y}, poly_world)) ++inside;
                else ++outside;
                if (inside >= needed || outside > count - needed) break;
            }
            if (inside >= needed) {
                selected_ids_.insert(id);
            }
        }
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& item = items[i];
            const auto bounds = item.bounds();
            if (!bounds.intersects(bb) || !layerVisible(item.layer_id) || layerLocked(item.layer_id)) continue;
            // Sample across the item so a small loop over a photo doesn't select the whole photo.
            int inside = 0;
            for (float x : {0.25f, 0.5f, 0.75f})
                for (float y : {0.25f, 0.5f, 0.75f})
                    inside += pointInPolygon({bounds.x0 + x * bounds.width(), bounds.y0 + y * bounds.height()},
                                             poly_world);
            if (inside >= 5) selected_items_.set(i);
        }
        return selected_ids_.size() + selected_items_.count();
    }

    void clearSelection() {
        selected_ids_.clear();
        selected_items_.reset();
    }

    RectF selectionBounds() const {
        RectF bb;
        for (uint32_t id : selected_ids_) {
            auto it = strokes_.find(id);
            if (it != strokes_.end()) bb.include(it->second.bounds);
        }
        for (size_t i = 0; i < items.size(); ++i)
            if (selected_items_.test(i)) bb.include(items[i].bounds());
        return bb;
    }

    bool transformSelection(Vec2 anchor, Vec2 delta, float scale, bool clockwise = false, float width = 0) {
        if ((clockwise || width) && selected_items_.any()) return false;
        if (!hasSelection() || (!clockwise && !width && scale == 1.0f && delta.lengthSq() == 0.0f)) return true;
        for (size_t i = 0; i < items.size(); ++i) {
            if (!selected_items_.test(i)) continue;
            const float next = items[i].scale * scale;
            if (!(next > 0.0f && next <= BoardItem::kMaxScale)) return false;
        }
        HistoryAction act;
        act.kind = HistoryAction::Kind::TransformStrokes;
        const auto transform = [&](Vec2 pos) {
            if (clockwise) {
                Vec2 offset = pos - anchor;
                return anchor + Vec2{-offset.y, offset.x} * scale + delta;
            }
            return scale == 1.0f ? pos + delta : anchor + (pos - anchor) * scale + delta;
        };
        if (selected_items_.any()) {
            act.items = items;
            for (size_t i = 0; i < items.size(); ++i) {
                if (!selected_items_.test(i)) continue;
                auto& item = items[i];
                act.repaintBounds.include(item.bounds());
                item.origin = transform(item.origin);
                item.scale *= scale;
                act.repaintBounds.include(item.bounds());
            }
        }
        act.strokes.reserve(selected_ids_.size());
        for (uint32_t id : selected_ids_) {
            Stroke& s = strokes_.at(id);
            act.repaintBounds.include(s.bounds);
            act.strokes.push_back(s);
            for (auto& p : s.points) {
                const auto pos = transform({p.x, p.y});
                p.x = pos.x;
                p.y = pos.y;
            }
            if (width > 0) s.base_width = std::clamp(width, Stroke::minWidth, Stroke::maxWidth);
            else if (scale != 1.0f)
                s.base_width = std::clamp(s.base_width * scale, Stroke::minWidth, Stroke::maxWidth);
            s.recomputeBounds();
            index_.update(id, s.bounds);
            act.repaintBounds.include(s.bounds);
        }
        pushUndo(std::move(act));
        strokeBoundsDirty_ = true;
        markChanged();
        return true;
    }

    void deleteSelection() {
        if (!hasSelection()) return;
        HistoryAction act;
        act.kind = HistoryAction::Kind::RemoveStrokes;
        if (selected_items_.any()) {
            act.items = items;
            for (size_t i = items.size(); i-- > 0;) {
                if (!selected_items_.test(i)) continue;
                act.repaintBounds.include(items[i].bounds());
                items.erase(items.begin() + i);
            }
        }
        for (uint32_t id : selected_ids_) {
            auto it = strokes_.find(id);
            if (it != strokes_.end()) act.strokes.push_back(it->second);
        }
        for (const auto& s : act.strokes) removeStrokeInternal(s.id);
        clearSelection();
        pushUndo(std::move(act));
        markChanged();
    }

    bool duplicateSelection(Vec2 offset) {
        if (!hasSelection() || selected_ids_.size() + strokeCount() > maxStrokes ||
            selected_ids_.size() > UINT32_MAX - next_id_) return false;
        auto valid = [&](float x, float y) {
            return std::abs(x + offset.x) < Stroke::coordinateLimit &&
                   std::abs(y + offset.y) < Stroke::coordinateLimit;
        };
        for (auto id : selected_ids_)
            for (const auto& point : strokes_.at(id).points)
                if (!valid(point.x, point.y)) return false;
        for (size_t i = 0; i < items.size(); ++i)
            if (selected_items_.test(i) && !valid(items[i].origin.x, items[i].origin.y)) return false;
        HistoryAction act;
        act.kind = HistoryAction::Kind::AddStrokes;
        if (selected_items_.any()) {
            const size_t count = items.size() + selected_items_.count();
            if (count > maxItems) return false;
            size_t pixels = 0;
            for (size_t i = 0; i < items.size(); ++i)
                pixels += items[i].bitmap->pixels.size() * (selected_items_.test(i) ? 2 : 1);
            if (pixels > maxPixels) return false;

            std::vector<BoardItem> copies;
            copies.reserve(count);
            std::bitset<maxItems> newItems;
            for (size_t i = 0; i < items.size(); ++i) {
                copies.push_back(items[i]);
                if (!selected_items_.test(i)) continue;
                newItems.set(copies.size());
                auto& copy = copies.emplace_back(items[i]);
                copy.origin = copy.origin + offset;
                act.repaintBounds.include(copy.bounds());
            }
            act.items = std::move(items);
            items = std::move(copies);
            selected_items_ = newItems;
        }
        std::unordered_set<uint32_t> new_sel;
        std::vector<uint32_t> ordered(selected_ids_.begin(), selected_ids_.end());
        std::sort(ordered.begin(), ordered.end(), [&](uint32_t a, uint32_t b) {
            return std::tie(strokes_.at(a).order, a) < std::tie(strokes_.at(b).order, b);
        });
        for (uint32_t id : ordered) {
            auto it = strokes_.find(id);
            if (it == strokes_.end()) continue;
            Stroke copy = it->second;
            copy.id = copy.order = 0;
            for (auto& p : copy.points) { p.x += offset.x; p.y += offset.y; }
            uint32_t nid = addStroke(std::move(copy), false);
            if (nid) {
                new_sel.insert(nid);
                trackAddition(act, nid);
            }
        }
        selected_ids_ = std::move(new_sel);
        pushUndo(std::move(act));
        markChanged();
        return true;
    }

    RectF historyBounds(bool redo) const {
        const auto& stack = redo ? redo_stack_ : undo_stack_;
        RectF r;
        if (!stack.empty()) {
            r.include(stack.back().repaintBounds);
            if (stack.back().kind != HistoryAction::Kind::TransformStrokes)
                for (const auto& s : stack.back().strokes) r.include(s.bounds);
        }
        return r;
    }

    // Keep the most recent action on the editing page even for a large clear.
    size_t trimHistory(size_t available, bool keepLatest = false) {
        size_t used = 0;
        std::unordered_set<const Surface8*> seen;
        for (auto* stack : {&undo_stack_, &redo_stack_}) {
            for (size_t n = stack->size(); n > 0; --n) {
                const auto& action = (*stack)[n-1];
                size_t bytes = action.inkBytes;
                if (action.items) {
                    for (const auto& item : *action.items)
                        if (item.bitmap && seen.insert(item.bitmap.get()).second)
                            bytes += item.bitmap->pixels.size();
                }
                if (used + bytes > available && !(keepLatest && n == stack->size())) {
                    stack->erase(stack->begin(), stack->begin()+n);
                    break;
                }
                used += bytes;
            }
        }
        return used;
    }

    bool undo() { return replayHistory(false); }
    bool redo() { return replayHistory(true); }

    RectF contentBounds() const {
        if (strokeBoundsDirty_) {
            strokeBounds_ = {};
            for (const auto& kv : strokes_)
                if (layerVisible(kv.second.layer_id)) strokeBounds_.include(kv.second.bounds);
            strokeBoundsDirty_ = false;
        }
        RectF bb = strokeBounds_;
        for (const auto& item : items)
            if (layerVisible(item.layer_id)) bb.include(item.bounds());
        return bb;
    }

    void fitContent(int screen_w, int screen_h, float margin_px = 48.0f) {
        RectF bb = contentBounds();
        if (bb.empty()) {
            camera = Camera{};
            return;
        }
        float avail_w = std::max(64.0f, static_cast<float>(screen_w) - 2.0f * margin_px);
        float avail_h = std::max(64.0f, static_cast<float>(screen_h) - 2.0f * margin_px);
        float zx = avail_w / std::max(32.0f, bb.width());
        float zy = avail_h / std::max(32.0f, bb.height());
        camera.zoom = std::clamp(std::min(zx, zy), Camera::kMinZoom, 2.0f);
        float cx = (bb.x0 + bb.x1) * 0.5f;
        float cy = (bb.y0 + bb.y1) * 0.5f;
        camera.x = cx - static_cast<float>(screen_w) * 0.5f / camera.zoom;
        camera.y = cy - static_cast<float>(screen_h) * 0.5f / camera.zoom;
        camera.constrainToWorld(screen_w, screen_h);
    }

    RefreshRequest appendInk(Surface8& surf, Stroke& s, StrokePoint pt,
                             bool unobstructed = false) const {
        size_t n = s.points.size();
        s.points.push_back(pt);
        bool compacted = s.appendSample(s.samples, uint32_t(n), Stroke::pointBudget);
        RectI clip = inkBounds(s, camera, n && !compacted ? n-1 : 0)
                         .clipped(surf.width, surf.height);
        // A new top-layer mark can go straight onto the existing pixels.
        // Replay the first segment when it must replace a wider or solid tap.
        const size_t tail = s.samples.empty() ? n : s.samples.size()-1;
        const bool replaceTap = tail == 1 && (s.tool == ToolType::Pencil ||
            s.tool == ToolType::Fountain || strokePointRadius(s, s.points.front(), camera.zoom) < kMinDotRadius);
        if (unobstructed && !replaceTap && !compacted && s.polyline &&
            !layers.empty() && layers.back().id == s.layer_id && layers.back().visible &&
            (s.tool != ToolType::Highlighter || !hasInkAboveHighlight(s.layer_id, clip))) {
            if (n && s.points[n-1].x == pt.x && s.points[n-1].y == pt.y)
                return {render(surf, clip, &s), clip};
            if (tail >= 2) {
                const auto& previous = s.points[s.samples.empty() ? tail-2 : s.samples[tail-2]];
                if (previous.x == s.points[n-1].x && previous.y == s.points[n-1].y)
                    return {render(surf, clip, &s), clip};
            }
            rasterizeInk(surf, s, camera, &clip, s.samples, std::max<size_t>(1, tail));
            return {inkRefresh(s), clip};
        }
        return {render(surf, clip, &s), clip};
    }

    RefreshKind render(Surface8& surf, const RectI& clip, const Stroke* active_stroke = nullptr,
                       int skipItem = -1, bool fastDraft = false, bool skipSelection = false) const {
        return renderAt(surf, clip, camera, active_stroke, skipItem, fastDraft, skipSelection);
    }

    RefreshKind renderAt(Surface8& surf, const RectI& clip, const Camera& camera,
                         const Stroke* active_stroke = nullptr, int skipItem = -1,
                         bool fastDraft = false, bool skipSelection = false,
                         const Camera* paperView = nullptr) const {
        // Fitted thumbnails and exports can zoom out farther than the editor.
        if (!(camera.zoom >= 1.0f / Stroke::coordinateLimit && camera.zoom <= Camera::kMaxZoom) ||
            !validInkPoint({camera.x, camera.y})) return RefreshKind::None;
        RectI r = clip.clipped(surf.width, surf.height);
        if (r.empty()) return RefreshKind::None;

        auto visibleItem = [&](size_t i) {
            return int(i) != skipItem && (!skipSelection || !selected_items_.test(i)) &&
                   layerVisible(items[i].layer_id);
        };
        // An opaque image can cover the entire dirty region.
        size_t firstItem = 0;
        bool covered = false;
        for (size_t i = items.size(); i-- > 0;) {
            if (!items[i].text.empty() || !visibleItem(i)) continue;
            auto box = items[i].screen(camera);
            if (box.x0 <= r.x0 && box.y0 <= r.y0 && box.x1 >= r.x1 && box.y1 >= r.y1) {
                firstItem = i;
                covered = true;
                break;
            }
        }
        if (!covered) {
            if (fastDraft) surf.fillRect(r.x0, r.y0, r.x1, r.y1, 255);
            else surf.drawTemplate(bg_template, paperView ? *paperView : camera, r);
        }
        for (size_t i = firstItem; i < items.size(); ++i)
            if (visibleItem(i)) items[i].draw(surf, camera, r);

        const RectF world_clip = worldClip(camera, r);
        index_.query(world_clip, visible_ids_scratch_);

        ink_scratch_.clear();
        for (uint32_t id : visible_ids_scratch_) {
            if (skipSelection && selected_ids_.contains(id)) continue;
            const Stroke* st = findStroke(id);
            if (st && layerVisible(st->layer_id) && st->bounds.intersects(world_clip))
                ink_scratch_.push_back(st);
        }
        if (active_stroke && layerVisible(active_stroke->layer_id))
            ink_scratch_.push_back(active_stroke);

        sortForPainting(ink_scratch_, active_stroke);
        RefreshKind kind = RefreshKind::Handwrite;
        for (const Stroke* st : ink_scratch_) {
            RectI painted = rasterizeStrokeBounded(surf, *st, camera, &r, fastDraft);
            if (!painted.empty() && inkRefresh(*st) == RefreshKind::Partial)
                kind = RefreshKind::Partial;
        }
        return kind;
    }

    std::vector<const Stroke*> visibleInk() const {
        std::vector<const Stroke*> ink;
        ink.reserve(strokes_.size());
        for (const auto& [id, stroke] : strokes_)
            if (!stroke.points.empty() && layerVisible(stroke.layer_id)) ink.push_back(&stroke);
        sortForPainting(ink, nullptr);
        return ink;
    }

private:
    // Live additions only need a handle. On undo the history entry takes
    // ownership of the points, then transfers them back on redo.
    void trackAddition(HistoryAction& act, uint32_t id) {
        const auto& ink = strokes_.at(id);
        auto& handle = act.strokes.emplace_back();
        handle.id = id;
        handle.bounds = ink.bounds;
        act.inkBytes += ink.points.capacity() * sizeof(StrokePoint)
                      + ink.samples.capacity() * sizeof(uint32_t);
    }

    bool replayHistory(bool redo) {
        auto& from = redo ? redo_stack_ : undo_stack_;
        auto& to = redo ? undo_stack_ : redo_stack_;
        if (from.empty()) return false;
        HistoryAction act = std::move(from.back());
        from.pop_back();
        swapHistoryItems(act);
        switch (act.kind) {
        case HistoryAction::Kind::DocumentMetadata:
            layers.swap(act.layers);
            std::swap(activeLayerId, act.activeLayer);
            swapLayerAssignments(act);
            break;
        case HistoryAction::Kind::AddStrokes:
            for (auto& s : act.strokes) {
                if (redo) {
                    const uint32_t id = s.id;
                    restoreStrokeInternal(std::move(s));
                    s = {};
                    s.id = id;
                    s.bounds = strokes_.at(id).bounds;
                } else {
                    auto it = strokes_.find(s.id);
                    if (it == strokes_.end()) continue;
                    s = std::move(it->second);
                    removeStrokeInternal(s.id);
                }
            }
            break;
        case HistoryAction::Kind::RemoveStrokes:
            for (const auto& s : (redo ? act.strokes : act.fragments)) removeStrokeInternal(s.id);
            for (const auto& s : (redo ? act.fragments : act.strokes)) restoreStrokeInternal(s);
            break;
        case HistoryAction::Kind::TransformStrokes:
            swapTransformedStrokes(act.strokes);
            break;
        case HistoryAction::Kind::Items:
            break;
        }
        to.push_back(std::move(act));
        markChanged();
        return true;
    }

    void sortForPainting(std::vector<const Stroke*>& ink, const Stroke* active_stroke) const {
        // Highlighter stays below ordinary ink within each layer.
        if (ink.size() < 2) return;
        // Layer IDs from old documents may be sparse.
        std::array<uint8_t, 65> ranks{};
        if (layers.size() > 1)
            for (size_t i = 0; i < layers.size(); ++i)
                if (layers[i].id < ranks.size()) ranks[layers[i].id] = uint8_t(i);
        auto key = [&](const Stroke* st) {
            size_t layer = 0;
            if (layers.size() > 1) {
                if (st->layer_id < ranks.size()) layer = ranks[st->layer_id];
                else {
                    auto* entry = findLayer(st->layer_id);
                    layer = entry ? size_t(entry - layers.data()) : layers.size();
                }
            }
            return std::tuple(layer, st->tool != ToolType::Highlighter,
                              st == active_stroke ? UINT32_MAX : st->order, st->id);
        };
        auto before = [&](const Stroke* a, const Stroke* b) { return key(a) < key(b); };
        if (!std::is_sorted(ink.begin(), ink.end(), before))
            std::sort(ink.begin(), ink.end(), before);
    }

    static RectF worldClip(const Camera& camera, RectI r) {
        RectF world_clip;
        Vec2 w0 = camera.screenToWorld(static_cast<float>(r.x0), static_cast<float>(r.y0));
        Vec2 w1 = camera.screenToWorld(static_cast<float>(r.x1), static_cast<float>(r.y1));
        world_clip.include(w0.x, w0.y, 16.0f / camera.zoom);
        world_clip.include(w1.x, w1.y, 16.0f / camera.zoom);

        return world_clip;
    }

    // Highlighter takes the minimum shade. It can extend over earlier
    // highlights directly, but ordinary ink must be composited above it.
    bool hasInkAboveHighlight(uint32_t layer, RectI clip) const {
        const auto bounds = worldClip(camera, clip);
        index_.query(bounds, visible_ids_scratch_);
        for (auto id : visible_ids_scratch_) {
            const auto* st = findStroke(id);
            if (st && st->layer_id == layer && st->tool != ToolType::Highlighter &&
                st->bounds.intersects(bounds)) return true;
        }
        return false;
    }

    // Scan each candidate once. Keep untouched runs as source indices
    // until a cut is confirmed, then copy the surviving points in bulk.
    bool eraseStroke(const Stroke& s, RectF area, const std::vector<Vec2>& centers,
                     float radius, bool brush, Erasure& drag) {
        const float zoom = camera.zoom;
        const auto& first = s.points.front();
        if (s.points.size() == 1) {
            float reach = radius + std::max(kMinDotRadius, strokePointRadius(s, first, zoom)) / zoom;
            return std::any_of(centers.begin(), centers.end(), [&](Vec2 p) {
                return (p - Vec2{first.x, first.y}).lengthSq() < reach * reach;
            });
        }
        const float pad = s.base_width * (s.tool == ToolType::Highlighter ? 2.25f : 1.1f);
        area.x0 -= pad;
        area.y0 -= pad;
        area.x1 += pad;
        area.y1 += pad;
        Stroke part;
        size_t run = 0;
        bool hit = false;
        auto emit = [&] {
            if (part.points.empty()) return;
            part.layer_id = s.layer_id;
            part.order = s.order;
            part.polyline = s.polyline;
            part.tool = s.tool;
            part.base_width = s.base_width;
            part.gray = s.gray;
            drag.pieces.insert(addStroke(std::move(part), false));
            part = {};
        };
        auto& cuts = cuts_scratch_;
        for (size_t i = 1; i < s.points.size(); ++i) {
            const auto& a = s.points[i - 1];
            const auto& b = s.points[i];
            if (std::max(a.x,b.x) < area.x0 || std::min(a.x,b.x) > area.x1 ||
                std::max(a.y,b.y) < area.y0 || std::min(a.y,b.y) > area.y1) continue;
            Vec2 v{b.x - a.x, b.y - a.y};
            float ra = radius + strokePointRadius(s, a, zoom) / zoom;
            float rb = radius + strokePointRadius(s, b, zoom) / zoom;
            cuts.clear();
            for (auto p : centers) {
                auto interval = eraseInterval(v, {p.x - a.x, p.y - a.y}, ra, rb);
                if (interval.first >= interval.second) continue;
                if (!brush) return true;
                cuts.push_back(interval);
                if (interval.first == 0 && interval.second == 1) break;
            }
            if (cuts.empty()) continue;
            hit = true;
            if (run < i && (run < i - 1 || !part.points.empty())) {
                auto start = s.points.begin() + run;
                part.points.insert(part.points.end(), start, s.points.begin() + i);
            }
            run = i;
            auto at = [&](float u) {
                double time = std::lerp(double(a.timestamp_us), double(b.timestamp_us), double(u));
                return StrokePoint{a.x + u*v.x, a.y + u*v.y,
                    uint16_t(std::lround(a.pressure + u*(b.pressure - a.pressure))), 0,
                    int16_t(std::lround(a.tilt_x + u*(b.tilt_x-a.tilt_x))),
                    int16_t(std::lround(a.tilt_y + u*(b.tilt_y-a.tilt_y))),
                    time >= double(INT64_MAX) ? INT64_MAX : std::llround(time)};
            };
            std::sort(cuts.begin(), cuts.end());
            float start = 0;
            for (auto [lo, hi] : cuts) {
                if (lo > start) {
                    if (part.points.empty()) part.points.push_back(at(start));
                    part.points.push_back(at(lo));
                }
                emit();
                start = std::max(start, hi);
            }
            if (start < 1) {
                part.points.push_back(at(start));
                part.points.push_back(b);
                run = i + 1;
            }
        }
        if (!hit) return false;
        if (run < s.points.size() && (!part.points.empty() || run + 1 < s.points.size()))
            part.points.insert(part.points.end(), s.points.begin() + run, s.points.end());
        emit();
        return true;
    }

    // Solve |a + t(b-a) - center| <= r0 + t(r1-r0). When one end
    // circle contains the other, the overlap can only start or end once.
    static std::pair<float, float> eraseInterval(Vec2 v, Vec2 d, double r0, double r1) {
        const double dr = r1 - r0;
        const double a = double(v.x)*v.x + double(v.y)*v.y - dr*dr;
        const double b = double(v.x)*d.x + double(v.y)*d.y + r0*dr;
        const double c = double(d.x)*d.x + double(d.y)*d.y - r0*r0;
        const double end = a - 2*b + c;
        if (c <= 0 && end <= 0) return {0, 1};
        if (a <= 0 && c >= 0 && end >= 0) return {};
        const double disc = b*b - a*c;
        if (disc <= 0) return {};
        const double root = std::sqrt(disc);
        if (a <= 0) {
            if (c < 0) return {0, float(c / (b - root))};
            return {float(c / (b + root)), 1};
        }
        return {float(std::max(0., (b - root)/a)), float(std::min(1., (b + root)/a))};
    }

    static bool pointInPolygon(Vec2 pt, const std::vector<Vec2>& poly) {
        bool inside = false;
        size_t n = poly.size();
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const Vec2& a = poly[i];
            const Vec2& b = poly[j];
            bool intersect = ((a.y > pt.y) != (b.y > pt.y)) &&
                             (pt.x < (b.x - a.x) * (pt.y - a.y) / ((b.y - a.y) + 1e-6f) + a.x);
            if (intersect) inside = !inside;
        }
        return inside;
    }

    void removeStrokeInternal(uint32_t id) {
        index_.remove(id);
        auto it = strokes_.find(id);
        if (it != strokes_.end()) {
            const RectF& b = it->second.bounds;
            if (b.x0 <= strokeBounds_.x0 || b.y0 <= strokeBounds_.y0 ||
                b.x1 >= strokeBounds_.x1 || b.y1 >= strokeBounds_.y1)
                strokeBoundsDirty_ = true;
            strokes_.erase(it);
        }
        selected_ids_.erase(id);
        auto pit = stroke_pos_.find(id);
        if (pit != stroke_pos_.end()) {
            size_t idx = pit->second;
            size_t lastIdx = stroke_order_.size() - 1;
            if (idx != lastIdx) {
                uint32_t movedId = stroke_order_[lastIdx];
                stroke_order_[idx] = movedId;
                stroke_pos_[movedId] = idx;
            }
            stroke_order_.pop_back();
            stroke_pos_.erase(pit);
        }
    }

    void restoreStrokeInternal(Stroke copy) {
        const uint32_t id = copy.id;
        index_.insert(id, copy.bounds);
        if (layerVisible(copy.layer_id)) strokeBounds_.include(copy.bounds);
        strokes_[id] = std::move(copy);
        if (!stroke_pos_.contains(id)) {
            stroke_pos_[id] = stroke_order_.size();
            stroke_order_.push_back(id);
        }
        next_id_ = std::max(next_id_, id + 1);
    }

    void swapTransformedStrokes(std::vector<Stroke>& snapshot) {
        strokeBoundsDirty_ = true;
        for (auto& previous : snapshot) {
            auto& current = strokes_.at(previous.id);
            std::swap(previous, current);
            index_.update(current.id, current.bounds);
        }
    }

    void swapHistoryItems(HistoryAction& act) {
        if (!act.items) return;
        items.swap(*act.items);
        if (act.kind != HistoryAction::Kind::TransformStrokes) selected_items_.reset();
    }

    void swapLayerAssignments(HistoryAction& act) {
        for (auto& [id, layerId] : act.strokeLayers) {
            auto stroke = strokes_.find(id);
            if (stroke != strokes_.end()) std::swap(layerId, stroke->second.layer_id);
        }
        const size_t count = std::min(act.itemLayers.size(), items.size());
        for (size_t i = 0; i < count; ++i) std::swap(act.itemLayers[i], items[i].layer_id);
        strokeBoundsDirty_ = true;
        clearSelection();
    }

    void pushUndo(HistoryAction act) {
        constexpr size_t kMaxHistory = 200;
        if (undo_stack_.size() >= kMaxHistory) {
            undo_stack_.erase(undo_stack_.begin());
        }
        undo_stack_.push_back(std::move(act));
        redo_stack_.clear();
        auto& latest = undo_stack_.back();
        latest.inkBytes += latest.strokeLayers.capacity() * sizeof(std::pair<uint32_t,uint32_t>);
        for (const auto* group : {&latest.strokes, &latest.fragments}) {
            latest.inkBytes += group->capacity() * sizeof(Stroke);
            for (const auto& stroke : *group)
                latest.inkBytes += stroke.points.capacity() * sizeof(StrokePoint)
                                 + stroke.samples.capacity() * sizeof(uint32_t);
        }
        trimHistory(16 * 1024 * 1024, true);
    }

    uint32_t next_id_ = 1;
    std::unordered_map<uint32_t, Stroke> strokes_;
    std::vector<uint32_t> stroke_order_;
    std::unordered_map<uint32_t, size_t> stroke_pos_;
    SpatialIndex index_;
    mutable RectF strokeBounds_;
    mutable bool strokeBoundsDirty_ = false;
    mutable std::vector<uint32_t> visible_ids_scratch_;
    mutable std::vector<const Stroke*> ink_scratch_;
    mutable std::vector<uint32_t> erase_ids_scratch_;
    std::vector<std::pair<float, float>> cuts_scratch_;
    std::unordered_set<uint32_t> selected_ids_;
    std::bitset<maxItems> selected_items_;
    std::vector<HistoryAction> undo_stack_;
    std::vector<HistoryAction> redo_stack_;
};

} // namespace inkcanvas
