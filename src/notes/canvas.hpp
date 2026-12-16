#pragma once

#include "note_types.hpp"
#include "objects.hpp"
#include "rasterizer.hpp"
#include "spatial_index.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace inkcanvas {

struct HistoryAction {
    enum class Kind : uint8_t {
        AddStrokes,
        RemoveStrokes,
        TranslateStrokes,
        Items,
    };
    std::vector<BoardItem> items;
    RectF itemBounds;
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

    static constexpr size_t maxItems = 64, maxPixels = 12 * 1024 * 1024;
    std::vector<BoardItem> items;

    // index == size appends. A null replacement deletes the selected item.
    bool changeItem(size_t index, const BoardItem* replacement) {
        if (index > items.size() || (index == items.size() && (!replacement || index >= maxItems)))
            return false;
        if (replacement && !replacement->bitmap) return false;
        size_t pixels = replacement ? replacement->bitmap->pixels.size() : 0;
        for (size_t i = 0; i < items.size(); ++i)
            if (i != index) pixels += items[i].bitmap->pixels.size();
        if (pixels > maxPixels) return false;
        HistoryAction act;
        act.kind = HistoryAction::Kind::Items;
        act.items = items;
        if (index < items.size()) act.itemBounds = items[index].bounds();
        if (replacement) {
            act.itemBounds.include(replacement->bounds());
            if (index < items.size()) items[index] = *replacement;
            else if (!replacement->text.empty()) items.push_back(*replacement);
            else {
                // A reference added later must never hide an existing label.
                auto firstLabel = std::find_if(items.begin(), items.end(),
                    [](const BoardItem& item) { return !item.text.empty(); });
                items.insert(firstLabel, *replacement);
            }
        } else items.erase(items.begin() + index);
        pushUndo(std::move(act));
        dirty_flag = true;
        return true;
    }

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
        if (stroke_order_.empty() && items.empty()) return;
        if (record_undo) {
            HistoryAction act;
            act.kind = HistoryAction::Kind::RemoveStrokes;
            act.items = items;
            for (auto& obj : items) act.itemBounds.include(obj.bounds());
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
        selected_ids_.clear();
        dirty_flag = true;
    }

    void resetEmpty() {
        items.clear();
        strokes_.clear();
        stroke_order_.clear();
        stroke_pos_.clear();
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

    // Keep only the originals and the final pieces, even when the same
    // stroke is cut hundreds of times during a single drag.
    struct Erasure {
        std::vector<Stroke> originals;
        std::unordered_set<uint32_t> pieces;
    };

    // One spatial query and at most one split per stroke per input batch.
    RectF eraseBatch(Erasure& drag, const std::vector<Vec2>& centers, float radius, bool brush) {
        RectF area, affected;
        for (auto p : centers) area.include(p.x, p.y, radius);
        index_.query(area, erase_ids_scratch_);
        for (auto id : erase_ids_scratch_) {
            auto sit = strokes_.find(id);
            if (sit == strokes_.end()) continue;
            auto& source = sit->second;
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
        for (auto id : drag.pieces) removeStrokeInternal(id);
        for (auto& s : drag.originals) addStroke(std::move(s), false);
        drag = {};
    }

    void finishErasure(Erasure& drag) {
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

    // Lasso select strokes whose points fall inside polygon `poly_world`
    size_t selectByLasso(const std::vector<Vec2>& poly_world) {
        selected_ids_.clear();
        if (poly_world.size() < 3) return 0;
        RectF bb;
        for (const auto& p : poly_world) bb.include(p.x, p.y);

        index_.query(bb, erase_ids_scratch_);
        for (uint32_t id : erase_ids_scratch_) {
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
        if (!stack.empty()) {
            r.include(stack.back().itemBounds);
            for (const auto& s : stack.back().strokes) r.include(s.bounds);
        }
        return r;
    }

    bool undo() {
        if (undo_stack_.empty()) return false;
        HistoryAction act = std::move(undo_stack_.back());
        undo_stack_.pop_back();
        if (!act.itemBounds.empty()) items.swap(act.items);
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
        if (!act.itemBounds.empty()) items.swap(act.items);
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
        for (const auto& item : items) bb.include(item.bounds());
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
    void render(Surface8& surf, const RectI& clip, const Stroke* active_stroke = nullptr,
                int skipItem = -1, bool fastDraft = false) const {
        RectI r = clip.clipped(surf.width, surf.height);
        if (r.empty()) return;

        if (fastDraft) surf.fillRect(r.x0, r.y0, r.x1, r.y1, 255);
        else surf.drawTemplate(bg_template, camera, r);
        for (size_t i = 0; i < items.size(); ++i)
            if (int(i) != skipItem) items[i].draw(surf, camera, r);

        RectF world_clip;
        Vec2 w0 = camera.screenToWorld(static_cast<float>(r.x0), static_cast<float>(r.y0));
        Vec2 w1 = camera.screenToWorld(static_cast<float>(r.x1), static_cast<float>(r.y1));
        world_clip.include(w0.x, w0.y, 16.0f / camera.zoom);
        world_clip.include(w1.x, w1.y, 16.0f / camera.zoom);

        index_.query(world_clip, visible_ids_scratch_);

        // Preserve draw order (ascending id approximates creation order nicely & fast)
        if (!std::is_sorted(visible_ids_scratch_.begin(), visible_ids_scratch_.end()))
            std::sort(visible_ids_scratch_.begin(), visible_ids_scratch_.end());

        const RectI* clipPixels = r.width() == surf.width && r.height() == surf.height ? nullptr : &r;
        // Single hash-lookup pass split into highlighters (underneath) and ink (on top)
        hl_scratch_.clear();
        ink_scratch_.clear();
        for (uint32_t id : visible_ids_scratch_) {
            auto it = strokes_.find(id);
            if (it == strokes_.end()) continue;
            const Stroke& st = it->second;
            if (!st.bounds.intersects(world_clip)) continue;
            if (st.tool == ToolType::Highlighter) hl_scratch_.push_back(&st);
            else ink_scratch_.push_back(&st);
        }
        for (const Stroke* st : hl_scratch_) rasterizeStroke(surf, *st, camera, clipPixels, fastDraft);
        for (const Stroke* st : ink_scratch_) rasterizeStroke(surf, *st, camera, clipPixels, fastDraft);

        if (active_stroke && !active_stroke->points.empty()) {
            rasterizeStroke(surf, *active_stroke, camera, clipPixels, fastDraft);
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
    // Union the erased intervals along each original segment. A single
    // batch can cross a long line several times in either direction.
    void cutStroke(const Stroke& s, const std::vector<Vec2>& centers, float radius, Erasure& drag) {
        if (s.points.size() == 1) return;
        RectF area;
        for (auto p : centers) area.include(p.x, p.y, radius);
        Stroke part;
        part.points.reserve(s.points.size());
        auto emit = [&] {
            if (part.points.empty()) return;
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
                return StrokePoint{a.x + u*v.x, a.y + u*v.y,
                    uint16_t(std::lround(a.pressure + u*(b.pressure - a.pressure))), 0};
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
        strokes_.erase(id);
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
        strokes_[s.id] = std::move(copy);
        if (stroke_pos_.find(s.id) == stroke_pos_.end()) {
            stroke_pos_[s.id] = stroke_order_.size();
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
        // Keep deleted photos from pinning unbounded memory in history.
        if (!undo_stack_.back().itemBounds.empty()) {
            std::unordered_set<const Surface8*> seen;
            size_t bytes = 0;
            auto account = [&](const auto& list) {
                for (auto& item : list)
                    if (seen.insert(item.bitmap.get()).second) bytes += item.bitmap->pixels.size();
            };
            account(items);
            for (size_t n = undo_stack_.size(); n > 0; --n) {
                account(undo_stack_[n-1].items);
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
    mutable std::vector<uint32_t> visible_ids_scratch_;
    mutable std::vector<const Stroke*> hl_scratch_;
    mutable std::vector<const Stroke*> ink_scratch_;
    mutable std::vector<uint32_t> erase_ids_scratch_;
    std::vector<std::pair<float, float>> cuts_scratch_;
    std::unordered_set<uint32_t> selected_ids_;
    std::vector<HistoryAction> undo_stack_;
    std::vector<HistoryAction> redo_stack_;
};

} // namespace inkcanvas
