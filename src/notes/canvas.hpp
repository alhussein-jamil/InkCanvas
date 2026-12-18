#pragma once

#include "note_types.hpp"
#include "objects.hpp"
#include "rasterizer.hpp"
#include "spatial_index.hpp"

#include <algorithm>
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
    size_t transformBytes = 0;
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
        dirty_flag = true;
        return true;
    }

    bool dirty_flag = false; // unsaved changes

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
        dirty_flag = true;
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
            dirty_flag = true;
            return true;
        }
        return false;
    }

    bool setActiveLayer(uint32_t id) {
        if (!findLayer(id) || activeLayerId == id) return activeLayerId == id;
        HistoryAction act;
        act.kind = HistoryAction::Kind::DocumentMetadata;
        act.layers = layers;
        act.activeLayer = activeLayerId;
        pushUndo(std::move(act));
        activeLayerId = id;
        dirty_flag = true;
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
            dirty_flag = true;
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
            dirty_flag = true;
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
        dirty_flag = true;
        return true;
    }

    const Stroke* findStroke(uint32_t id) const {
        auto it = strokes_.find(id);
        return (it != strokes_.end()) ? &it->second : nullptr;
    }

    void clearAll(bool record_undo = true) {
        if (stroke_order_.empty() && items.empty()) return;
        if (record_undo) {
            HistoryAction act;
            act.kind = HistoryAction::Kind::RemoveStrokes;
            if (!items.empty()) act.items = items;
            for (auto& obj : items) act.repaintBounds.include(obj.bounds());
            act.strokes.reserve(stroke_order_.size());
            for (uint32_t id : stroke_order_) {
                auto it = strokes_.find(id);
                if (it != strokes_.end()) act.strokes.push_back(it->second);
            }
            pushUndo(std::move(act));
        }
        items.clear();
        strokes_.clear();
        stroke_order_.clear();
        stroke_pos_.clear();
        index_.clear();
        strokeBounds_ = {};
        strokeBoundsDirty_ = false;
        clearSelection();
        dirty_flag = true;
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
        if (record_undo) strokes_[id] = s;
        else strokes_[id] = std::move(s);
        stroke_pos_[id] = stroke_order_.size();
        stroke_order_.push_back(id);
        if (record_undo) {
            HistoryAction act;
            act.kind = HistoryAction::Kind::AddStrokes;
            act.strokes.push_back(std::move(s));
            pushUndo(std::move(act));
        }
        dirty_flag = true;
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
        for (auto p : centers) area.include(p.x, p.y, radius);
        index_.query(area, erase_ids_scratch_);
        for (auto id : erase_ids_scratch_) {
            auto sit = strokes_.find(id);
            if (sit == strokes_.end()) continue;
            auto& source = sit->second;
            if (!layerVisible(source.layer_id) || layerLocked(source.layer_id)) continue;
            if (!source.bounds.intersects(area)) continue;
            bool hit = false;
            for (auto p : centers) {
                if (hitTestStroke(source, p, radius)) {
                    hit = true;
                    break;
                }
            }
            if (!hit) continue;
            Stroke s = std::move(source);
            removeStrokeInternal(id);
            dirty_flag = true;
            if (brush) {
                cutStroke(s, centers, radius + s.base_width * .6f, drag);
                affected.include(area.x0, area.y0, s.base_width * 3);
                affected.include(area.x1, area.y1, s.base_width * 3);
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

    bool transformSelection(Vec2 anchor, Vec2 delta, float scale) {
        if (!hasSelection() || (scale == 1.0f && delta.lengthSq() == 0.0f)) return true;
        for (size_t i = 0; i < items.size(); ++i) {
            if (!selected_items_.test(i)) continue;
            const float next = items[i].scale * scale;
            if (!(next > 0.0f && next <= BoardItem::kMaxScale)) return false;
        }
        HistoryAction act;
        act.kind = HistoryAction::Kind::TransformStrokes;
        const auto transform = [&](Vec2 pos) {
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
            act.transformBytes += sizeof(Stroke) + s.points.size() * sizeof(StrokePoint)
                                + s.samples.size() * sizeof(uint32_t);
            for (auto& p : s.points) {
                const auto pos = transform({p.x, p.y});
                p.x = pos.x;
                p.y = pos.y;
            }
            if (scale != 1.0f)
                s.base_width = std::clamp(s.base_width * scale, Stroke::minWidth, Stroke::maxWidth);
            s.recomputeBounds();
            index_.update(id, s.bounds);
            act.repaintBounds.include(s.bounds);
        }
        pushUndo(std::move(act));
        strokeBoundsDirty_ = true;
        dirty_flag = true;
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
        dirty_flag = true;
    }

    bool duplicateSelection(Vec2 offset) {
        if (!hasSelection()) return false;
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
                act.strokes.push_back(strokes_[nid]);
            }
        }
        selected_ids_ = std::move(new_sel);
        pushUndo(std::move(act));
        dirty_flag = true;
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

    bool undo() {
        if (undo_stack_.empty()) return false;
        HistoryAction act = std::move(undo_stack_.back());
        undo_stack_.pop_back();
        swapHistoryItems(act);
        if (act.kind == HistoryAction::Kind::DocumentMetadata) {
            std::swap(layers, act.layers);
            uint32_t currentActive = activeLayerId;
            activeLayerId = act.activeLayer;
            act.activeLayer = currentActive;
            swapLayerAssignments(act);
        } else if (act.kind == HistoryAction::Kind::AddStrokes) {
            for (const auto& s : act.strokes) removeStrokeInternal(s.id);
        } else if (act.kind == HistoryAction::Kind::RemoveStrokes) {
            for (const auto& s : act.fragments) removeStrokeInternal(s.id);
            for (const auto& s : act.strokes) restoreStrokeInternal(s);
        } else if (act.kind == HistoryAction::Kind::TransformStrokes) {
            swapTransformedStrokes(act.strokes);
        }
        redo_stack_.push_back(std::move(act));
        dirty_flag = true;
        return true;
    }

    bool redo() {
        if (redo_stack_.empty()) return false;
        HistoryAction act = std::move(redo_stack_.back());
        redo_stack_.pop_back();
        swapHistoryItems(act);
        if (act.kind == HistoryAction::Kind::DocumentMetadata) {
            std::swap(layers, act.layers);
            uint32_t currentActive = activeLayerId;
            activeLayerId = act.activeLayer;
            act.activeLayer = currentActive;
            swapLayerAssignments(act);
        } else if (act.kind == HistoryAction::Kind::AddStrokes) {
            for (const auto& s : act.strokes) restoreStrokeInternal(s);
        } else if (act.kind == HistoryAction::Kind::RemoveStrokes) {
            for (const auto& s : act.strokes) removeStrokeInternal(s.id);
            for (const auto& s : act.fragments) restoreStrokeInternal(s);
        } else if (act.kind == HistoryAction::Kind::TransformStrokes) {
            swapTransformedStrokes(act.strokes);
        }
        undo_stack_.push_back(std::move(act));
        dirty_flag = true;
        return true;
    }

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

        if (fastDraft) surf.fillRect(r.x0, r.y0, r.x1, r.y1, 255);
        else surf.drawTemplate(bg_template, paperView ? *paperView : camera, r);
        for (size_t i = 0; i < items.size(); ++i)
            if (int(i) != skipItem && (!skipSelection || !selected_items_.test(i)) &&
                layerVisible(items[i].layer_id)) items[i].draw(surf, camera, r);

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
    void sortForPainting(std::vector<const Stroke*>& ink, const Stroke* active_stroke) const {
        // Highlighter stays below ordinary ink within each layer.
        auto key = [&](const Stroke* st) {
            auto layer = std::find_if(layers.begin(), layers.end(),
                [&](const LayerInfo& l) { return l.id == st->layer_id; });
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

    // Merge erased intervals: one batch can cross the same segment several times.
    void cutStroke(const Stroke& s, const std::vector<Vec2>& centers, float radius, Erasure& drag) {
        if (s.points.size() == 1) return;
        RectF area;
        for (auto p : centers) area.include(p.x, p.y, radius);
        Stroke part;
        part.points.reserve(s.points.size());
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
        const float rr = radius * radius;
        for (size_t i = 1; i < s.points.size(); ++i) {
            const auto& a = s.points[i - 1];
            const auto& b = s.points[i];
            Vec2 v{b.x - a.x, b.y - a.y};
            float length2 = v.lengthSq();
            if (length2 == 0) continue;
            cuts.clear();
            if (std::max(a.x,b.x) >= area.x0 && std::min(a.x,b.x) <= area.x1 &&
                std::max(a.y,b.y) >= area.y0 && std::min(a.y,b.y) <= area.y1) {
                for (auto p : centers) {
                    Vec2 d{p.x - a.x, p.y - a.y};
                    float t = (v.x*d.x + v.y*d.y) / length2;
                    if ((d - v * std::clamp(t, 0.f, 1.f)).lengthSq() >= rr) continue;
                    float half = std::sqrt(std::max(0.f, rr - (d - v*t).lengthSq()) / length2);
                    cuts.emplace_back(std::max(0.f, t - half), std::min(1.f, t + half));
                }
            }
            if (cuts.empty()) {
                if (part.points.empty()) part.points.push_back(a);
                part.points.push_back(b);
                continue;
            }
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
            }
        }
        emit();
    }

    static bool hitTestStroke(const Stroke& s, Vec2 p, float radius) {
        if (!s.bounds.intersects(RectF{p.x - radius, p.y - radius, p.x + radius, p.y + radius})) {
            return false;
        }
        float r = radius + s.base_width * 0.6f;
        float r2 = r * r;
        if (s.points.size() == 1) {
            Vec2 a{s.points[0].x, s.points[0].y};
            return (p - a).lengthSq() <= r2;
        }
        for (size_t i = 1; i < s.points.size(); ++i) {
            Vec2 a{s.points[i - 1].x, s.points[i - 1].y};
            Vec2 b{s.points[i].x, s.points[i].y};
            Vec2 ab = b - a;
            float len2 = ab.lengthSq();
            float t = (len2 > 1e-5f) ? std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
            Vec2 closest = a + ab * t;
            if ((p - closest).lengthSq() <= r2) return true;
        }
        return false;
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

    void restoreStrokeInternal(const Stroke& s) {
        Stroke copy = s;
        copy.recomputeBounds();
        index_.insert(copy.id, copy.bounds);
        if (layerVisible(copy.layer_id)) strokeBounds_.include(copy.bounds);
        strokes_[s.id] = std::move(copy);
        if (stroke_pos_.find(s.id) == stroke_pos_.end()) {
            stroke_pos_[s.id] = stroke_order_.size();
            stroke_order_.push_back(s.id);
        }
        next_id_ = std::max(next_id_, s.id + 1);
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
        if (undo_stack_.back().transformBytes > 0) {
            constexpr size_t budget = 16 * 1024 * 1024;
            size_t bytes = undo_stack_.back().transformBytes;
            for (size_t n = undo_stack_.size() - 1; n > 0; --n) {
                bytes += undo_stack_[n-1].transformBytes;
                if (bytes > budget) {
                    undo_stack_.erase(undo_stack_.begin(), undo_stack_.begin() + n);
                    break;
                }
            }
        }
        // Cap history so deleted photos can't pile up in memory.
        if (undo_stack_.back().items) {
            std::unordered_set<const Surface8*> seen;
            size_t bytes = 0;
            auto account = [&](const auto& list) {
                for (auto& item : list)
                    if (seen.insert(item.bitmap.get()).second) bytes += item.bitmap->pixels.size();
            };
            account(items);
            for (size_t n = undo_stack_.size(); n > 0; --n) {
                if (auto& saved = undo_stack_[n-1].items) account(*saved);
                if (bytes > maxPixels * 2) {
                    undo_stack_.erase(undo_stack_.begin(), undo_stack_.begin() + n);
                    break;
                }
            }
        }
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
