#pragma once

#include "types.hpp"

#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace inkcanvas {

// Spatial hash grid for O(k) queries on an unbounded infinite canvas.
class SpatialIndex {
public:
    static constexpr float kCellSize = 512.0f;

    void clear() {
        cells_.clear();
        stroke_cells_.clear();
    }

    void insert(uint32_t stroke_id, const RectF& bounds) {
        if (bounds.empty()) return;
        int cx0 = cellCoord(bounds.x0);
        int cy0 = cellCoord(bounds.y0);
        int cx1 = cellCoord(bounds.x1);
        int cy1 = cellCoord(bounds.y1);

        // Guard against pathological gigantic bounds
        constexpr int kMaxSpan = 128;
        if (cx1 - cx0 > kMaxSpan) cx1 = cx0 + kMaxSpan;
        if (cy1 - cy0 > kMaxSpan) cy1 = cy0 + kMaxSpan;

        auto& keys = stroke_cells_[stroke_id];
        keys.clear();
        keys.reserve(static_cast<size_t>((cx1 - cx0 + 1) * (cy1 - cy0 + 1)));
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                uint64_t k = packKey(cx, cy);
                cells_[k].push_back(stroke_id);
                keys.push_back(k);
            }
        }
    }

    void remove(uint32_t stroke_id) {
        auto it = stroke_cells_.find(stroke_id);
        if (it == stroke_cells_.end()) return;
        for (uint64_t k : it->second) {
            auto cit = cells_.find(k);
            if (cit == cells_.end()) continue;
            auto& vec = cit->second;
            for (size_t i = 0; i < vec.size(); ++i) {
                if (vec[i] == stroke_id) {
                    vec[i] = vec.back();
                    vec.pop_back();
                    break;
                }
            }
            if (vec.empty()) {
                cells_.erase(cit);
            }
        }
        stroke_cells_.erase(it);
    }

    void update(uint32_t stroke_id, const RectF& new_bounds) {
        remove(stroke_id);
        insert(stroke_id, new_bounds);
    }

    void query(const RectF& area, std::vector<uint32_t>& out_ids) const {
        out_ids.clear();
        if (area.empty() || cells_.empty()) return;

        int cx0 = cellCoord(area.x0);
        int cy0 = cellCoord(area.y0);
        int cx1 = cellCoord(area.x1);
        int cy1 = cellCoord(area.y1);

        // If zoomed way out over thousands of cells, iterate active stroke_cells_ directly
        int64_t cell_count = static_cast<int64_t>(cx1 - cx0 + 1) * static_cast<int64_t>(cy1 - cy0 + 1);
        if (cell_count > 4096) {
            out_ids.reserve(stroke_cells_.size());
            for (const auto& kv : stroke_cells_) {
                out_ids.push_back(kv.first);
            }
            return;
        }

        std::unordered_set<uint32_t> seen;
        seen.reserve(256);
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                auto cit = cells_.find(packKey(cx, cy));
                if (cit == cells_.end()) continue;
                for (uint32_t id : cit->second) {
                    if (seen.insert(id).second) {
                        out_ids.push_back(id);
                    }
                }
            }
        }
    }

private:
    static int cellCoord(float v) {
        return static_cast<int>(std::floor(v / kCellSize));
    }

    static uint64_t packKey(int32_t cx, int32_t cy) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(cy));
    }

    std::unordered_map<uint64_t, std::vector<uint32_t>> cells_;
    std::unordered_map<uint32_t, std::vector<uint64_t>> stroke_cells_;
};

} // namespace inkcanvas
