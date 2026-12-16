#pragma once

#include "rasterizer.hpp"
#include "shape_snap.hpp"
#include "spatial_index.hpp"
#include "types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace inkcanvas {

struct HistoryAction {
    enum class Kind : uint8_t {
        AddStrokes,
        RemoveStrokes,
        TranslateStrokes,
    };
    Kind kind = Kind::AddStrokes;
    std::vector<Stroke> strokes;      // for Add / Remove
    std::vector<uint32_t> stroke_ids; // for Translate
    std::vector<Stroke> fragments; // replacement pieces after a brush erasure
    Vec2 delta{};                     // for Translate
};

class Canvas {
public:
    Camera camera;
    TemplateType bg_template = TemplateType::DotGrid;
    std::vector<Bookmark> bookmarks;

    bool dirty_flag = false; // unsaved changes

    size_t strokeCount() const { return stroke_order_.size(); }
    bool canUndo() const { return !undo_stack_.empty(); }
    bool canRedo() const { return !redo_stack_.empty(); }
    bool hasSelection() const { return !selected_ids_.empty(); }
    const std::vector<uint32_t>& strokeOrder() const { return stroke_order_; }

    const Stroke* findStroke(uint32_t id) const {
        auto it = strokes_.find(id);
        return (it != strokes_.end()) ? &it->second : nullptr;
    }

    void clearAll(bool record_undo = true) {
        if (stroke_order_.empty()) return;
        if (record_undo) {
            HistoryAction act;
            act.kind = HistoryAction::Kind::RemoveStrokes;
            act.strokes.reserve(stroke_order_.size());
            for (uint32_t id : stroke_order_) {
                auto it = strokes_.find(id);
                if (it != strokes_.end()) act.strokes.push_back(it->second);
            }
            pushUndo(std::move(act));
        }
        strokes_.clear();
        stroke_order_.clear();
        index_.clear();
        selected_ids_.clear();
        dirty_flag = true;
    }

    void resetEmpty() {
        strokes_.clear();
        stroke_order_.clear();
        index_.clear();
        undo_stack_.clear();
        redo_stack_.clear();
        selected_ids_.clear();
        bookmarks.clear();
        camera = Camera{};
        next_id_ = 1;
        dirty_flag = false;
    }

    uint32_t addStroke(Stroke s, bool record_undo = true) {
        if (s.points.empty()) return 0;
        if (s.id == 0) {
            s.id = next_id_++;
        } else {
            next_id_ = std::max(next_id_, s.id + 1);
        }
        s.recomputeBounds();
        uint32_t id = s.id;
        index_.insert(id, s.bounds);
        if (record_undo) strokes_[id] = s;
        else strokes_[id] = std::move(s);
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

    // Erase all strokes touched within `world_radius` of world point `wp`
    std::vector<Stroke> eraseAt(Vec2 wp, float world_radius, bool record_undo = true) {
        RectF q;
        q.include(wp.x, wp.y, world_radius);
        std::vector<uint32_t> candidates;
        index_.query(q, candidates);

        std::vector<Stroke> removed;
        for (uint32_t id : candidates) {
            auto it = strokes_.find(id);
            if (it == strokes_.end()) continue;
            if (hitTestStroke(it->second, wp, world_radius)) {
                removed.push_back(std::move(it->second));
            }
        }
        if (!removed.empty()) {
            for (const auto& s : removed) {
                removeStrokeInternal(s.id);
            }
            if (record_undo) {
                HistoryAction act;
                act.kind = HistoryAction::Kind::RemoveStrokes;
                act.strokes = removed;
                pushUndo(std::move(act));
            }
            dirty_flag = true;
        }
        return removed;
    }

    // Keep only the originals and the final pieces, even when the same
    // stroke is cut hundreds of times during a single drag.
    struct Erasure {
        std::vector<Stroke> originals;
        std::unordered_set<uint32_t> pieces;
    };

    RectF eraseSample(Erasure& drag, Vec2 center, float radius, bool brush) {
        RectF affected;
        auto removed = eraseAt(center, radius, false);
        for (auto& s : removed) {
            if (brush) {
                cutStroke(s, center, radius + s.base_width * .6f, drag);
                affected.include(center.x, center.y, radius + s.base_width * 3);
            } else {
                affected.include(s.bounds);
            }
            if (!drag.pieces.erase(s.id))
                drag.originals.push_back(std::move(s));
        }
        return affected;
    }

    void cancelErasure(Erasure& drag) {
        for (auto id : drag.pieces) removeStrokeInternal(id);
        for (auto& s : drag.originals) addStroke(std::move(s), false);
        drag = {};
    }

    void finishErasure(Erasure& drag) {
        std::vector<Stroke> pieces;
        for (auto id : drag.pieces) pieces.push_back(strokes_.at(id));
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

    // Lasso select strokes whose points fall inside polygon `poly_world`
    size_t selectByLasso(const std::vector<Vec2>& poly_world) {
        selected_ids_.clear();
        if (poly_world.size() < 3) return 0;
        RectF bb;
        for (const auto& p : poly_world) bb.include(p.x, p.y);

        std::vector<uint32_t> candidates;
        index_.query(bb, candidates);
        for (uint32_t id : candidates) {
            auto it = strokes_.find(id);
            if (it == strokes_.end()) continue;
            const auto& pts = it->second.points;
            if (pts.empty()) continue;
            int inside = 0;
            size_t step = std::max<size_t>(1, pts.size() / 16);
            int sampled = 0;
            for (size_t i = 0; i < pts.size(); i += step) {
                ++sampled;
                if (pointInPolygon({pts[i].x, pts[i].y}, poly_world)) ++inside;
            }
            if (sampled > 0 && inside * 2 >= sampled) {
                selected_ids_.insert(id);
            }
        }
        return selected_ids_.size();
    }

    void clearSelection() { selected_ids_.clear(); }

    RectF selectionBounds() const {
        RectF bb;
        for (uint32_t id : selected_ids_) {
            auto it = strokes_.find(id);
            if (it != strokes_.end()) bb.include(it->second.bounds);
        }
        return bb;
    }

    void translateSelection(Vec2 delta, bool record_undo = true) {
        if (selected_ids_.empty() || (delta.x == 0.0f && delta.y == 0.0f)) return;
        std::vector<uint32_t> ids(selected_ids_.begin(), selected_ids_.end());
        translateStrokesInternal(ids, delta);
        if (record_undo) {
            HistoryAction act;
            act.kind = HistoryAction::Kind::TranslateStrokes;
            act.stroke_ids = std::move(ids);
            act.delta = delta;
            pushUndo(std::move(act));
        }
        dirty_flag = true;
    }

    void deleteSelection() {
        if (selected_ids_.empty()) return;
        HistoryAction act;
        act.kind = HistoryAction::Kind::RemoveStrokes;
        for (uint32_t id : selected_ids_) {
            auto it = strokes_.find(id);
            if (it != strokes_.end()) act.strokes.push_back(it->second);
        }
        for (const auto& s : act.strokes) removeStrokeInternal(s.id);
        selected_ids_.clear();
        if (!act.strokes.empty()) {
            pushUndo(std::move(act));
            dirty_flag = true;
        }
    }

    void duplicateSelection(Vec2 offset) {
        if (selected_ids_.empty()) return;
        HistoryAction act;
        act.kind = HistoryAction::Kind::AddStrokes;
        std::unordered_set<uint32_t> new_sel;
        for (uint32_t id : selected_ids_) {
            auto it = strokes_.find(id);
            if (it == strokes_.end()) continue;
            Stroke copy = it->second;
            copy.id = 0;
            for (auto& p : copy.points) { p.x += offset.x; p.y += offset.y; }
            uint32_t nid = addStroke(std::move(copy), false);
            if (nid) {
                new_sel.insert(nid);
                act.strokes.push_back(strokes_[nid]);
            }
        }
        selected_ids_ = std::move(new_sel);
        if (!act.strokes.empty()) {
            pushUndo(std::move(act));
            dirty_flag = true;
        }
    }

    RectF historyBounds(bool redo) const {
        const auto& stack = redo ? redo_stack_ : undo_stack_;
        RectF r;
        if (!stack.empty())
            for (const auto& s : stack.back().strokes) r.include(s.bounds);
        return r;
    }

    bool undo() {
        if (undo_stack_.empty()) return false;
        HistoryAction act = std::move(undo_stack_.back());
        undo_stack_.pop_back();
        if (act.kind == HistoryAction::Kind::AddStrokes) {
            for (const auto& s : act.strokes) removeStrokeInternal(s.id);
        } else if (act.kind == HistoryAction::Kind::RemoveStrokes) {
            for (const auto& s : act.fragments) removeStrokeInternal(s.id);
            for (const auto& s : act.strokes) restoreStrokeInternal(s);
        } else if (act.kind == HistoryAction::Kind::TranslateStrokes) {
            translateStrokesInternal(act.stroke_ids, {-act.delta.x, -act.delta.y});
        }
        redo_stack_.push_back(std::move(act));
        dirty_flag = true;
        return true;
    }

    bool redo() {
        if (redo_stack_.empty()) return false;
        HistoryAction act = std::move(redo_stack_.back());
        redo_stack_.pop_back();
        if (act.kind == HistoryAction::Kind::AddStrokes) {
            for (const auto& s : act.strokes) restoreStrokeInternal(s);
        } else if (act.kind == HistoryAction::Kind::RemoveStrokes) {
            for (const auto& s : act.strokes) removeStrokeInternal(s.id);
            for (const auto& s : act.fragments) restoreStrokeInternal(s);
        } else if (act.kind == HistoryAction::Kind::TranslateStrokes) {
            translateStrokesInternal(act.stroke_ids, act.delta);
        }
        undo_stack_.push_back(std::move(act));
        dirty_flag = true;
        return true;
    }

    RectF contentBounds() const {
        RectF bb;
        for (const auto& kv : strokes_) bb.include(kv.second.bounds);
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
    }

    // Render full or clipped viewport into `surf` using SpatialIndex O(k) query
    void render(Surface8& surf, const RectI& clip, const Stroke* active_stroke = nullptr) const {
        RectI r = clip.clipped(surf.width, surf.height);
        if (r.empty()) return;

        surf.drawTemplate(bg_template, camera, r);

        RectF world_clip;
        Vec2 w0 = camera.screenToWorld(static_cast<float>(r.x0), static_cast<float>(r.y0));
        Vec2 w1 = camera.screenToWorld(static_cast<float>(r.x1), static_cast<float>(r.y1));
        world_clip.include(w0.x, w0.y, 16.0f / camera.zoom);
        world_clip.include(w1.x, w1.y, 16.0f / camera.zoom);

        std::vector<uint32_t> visible_ids;
        index_.query(world_clip, visible_ids);

        // Preserve draw order (ascending id approximates creation order nicely & fast)
        std::sort(visible_ids.begin(), visible_ids.end());

        // Pass 1: highlighters underneath
        for (uint32_t id : visible_ids) {
            auto it = strokes_.find(id);
            if (it == strokes_.end() || it->second.tool != ToolType::Highlighter) continue;
            if (!it->second.bounds.intersects(world_clip)) continue;
            rasterizeStroke(surf, it->second, camera);
        }
        // Pass 2: opaque ink strokes on top
        for (uint32_t id : visible_ids) {
            auto it = strokes_.find(id);
            if (it == strokes_.end() || it->second.tool == ToolType::Highlighter) continue;
            if (!it->second.bounds.intersects(world_clip)) continue;
            rasterizeStroke(surf, it->second, camera);
        }

        if (active_stroke && !active_stroke->points.empty()) {
            rasterizeStroke(surf, *active_stroke, camera);
        }

        // Draw dashed selection box if lasso selection active
        if (!selected_ids_.empty()) {
            RectF sb = selectionBounds();
            if (!sb.empty()) {
                Vec2 s0 = camera.worldToScreen(sb.x0, sb.y0);
                Vec2 s1 = camera.worldToScreen(sb.x1, sb.y1);
                surf.strokeRect(static_cast<int>(s0.x) - 4, static_cast<int>(s0.y) - 4,
                                static_cast<int>(s1.x) + 4, static_cast<int>(s1.y) + 4, 2, 80);
            }
        }
    }

private:
    // Clip each segment against the circular nib, including two-point
    // lines whose endpoints both lie outside it.
    void cutStroke(const Stroke& s, Vec2 center, float radius, Erasure& drag) {
        Stroke part;
        auto emit = [&] {
            if (part.points.empty()) return;
            part.tool = s.tool;
            part.base_width = s.base_width;
            part.gray = s.gray;
            drag.pieces.insert(addStroke(std::move(part), false));
            part = {};
        };
        const float rr = radius * radius;
        const auto& start = s.points.front();
        if ((Vec2{start.x, start.y} - center).lengthSq() > rr)
            part.points.push_back(start);
        for (size_t i = 1; i < s.points.size(); ++i) {
            auto a = s.points[i - 1], b = s.points[i];
            Vec2 v{b.x - a.x, b.y - a.y}, d{center.x - a.x, center.y - a.y};
            float length2 = v.lengthSq();
            float t = length2 > 0 ? (v.x*d.x + v.y*d.y) / length2 : 0;
            if ((d - v * std::clamp(t, 0.f, 1.f)).lengthSq() >= rr) {
                part.points.push_back(b);
                continue;
            }
            if (length2 == 0) continue;
            float half = std::sqrt(std::max(0.f, rr - (d - v*t).lengthSq()) / length2);
            auto at = [&](float u) {
                return StrokePoint{a.x + u*v.x, a.y + u*v.y,
                    uint16_t(std::lround(a.pressure + u*(b.pressure - a.pressure))), 0};
            };
            if (t - half > 0) part.points.push_back(at(t - half));
            emit();
            if (t + half < 1) {
                part.points.push_back(at(t + half));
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
        strokes_.erase(id);
        selected_ids_.erase(id);
        stroke_order_.erase(std::remove(stroke_order_.begin(), stroke_order_.end(), id), stroke_order_.end());
    }

    void restoreStrokeInternal(const Stroke& s) {
        Stroke copy = s;
        copy.recomputeBounds();
        index_.insert(copy.id, copy.bounds);
        strokes_[s.id] = std::move(copy);
        if (std::find(stroke_order_.begin(), stroke_order_.end(), s.id) == stroke_order_.end()) {
            stroke_order_.push_back(s.id);
        }
        next_id_ = std::max(next_id_, s.id + 1);
    }

    void translateStrokesInternal(const std::vector<uint32_t>& ids, Vec2 delta) {
        for (uint32_t id : ids) {
            auto it = strokes_.find(id);
            if (it == strokes_.end()) continue;
            for (auto& p : it->second.points) {
                p.x += delta.x;
                p.y += delta.y;
            }
            it->second.recomputeBounds();
            index_.update(id, it->second.bounds);
        }
    }

    void pushUndo(HistoryAction act) {
        constexpr size_t kMaxHistory = 200;
        if (undo_stack_.size() >= kMaxHistory) {
            undo_stack_.erase(undo_stack_.begin());
        }
        undo_stack_.push_back(std::move(act));
        redo_stack_.clear();
    }

    uint32_t next_id_ = 1;
    std::unordered_map<uint32_t, Stroke> strokes_;
    std::vector<uint32_t> stroke_order_;
    SpatialIndex index_;
    std::unordered_set<uint32_t> selected_ids_;
    std::vector<HistoryAction> undo_stack_;
    std::vector<HistoryAction> redo_stack_;
};

} // namespace inkcanvas
