#pragma once

#include "note_types.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <algorithm>
#include <vector>

namespace inkcanvas {

// Find nearby strokes without scanning the whole canvas.
class SpatialIndex {
public:
    static constexpr float kCellSize = 192.0f;

    void clear() {
        large_.clear();
        cells_.clear();
        stroke_cells_.clear();
    }

    void insert(uint32_t stroke_id, const RectF& bounds) {
        if (bounds.empty()) return;
        int cx0 = cellCoord(bounds.x0);
        int cy0 = cellCoord(bounds.y0);
        int cx1 = cellCoord(bounds.x1);
        int cy1 = cellCoord(bounds.y1);

        // Store bounds once for strokes that cover thousands of cells.
        if ((int64_t(cx1) - cx0 + 1) * (int64_t(cy1) - cy0 + 1) > 1024) {
            large_[stroke_id] = bounds;
            return;
        }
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
        if (it == stroke_cells_.end()) {
            large_.erase(stroke_id);
            return;
        }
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
        if (!new_bounds.empty()) {
            const int cx0 = cellCoord(new_bounds.x0);
            const int cy0 = cellCoord(new_bounds.y0);
            const int cx1 = cellCoord(new_bounds.x1);
            const int cy1 = cellCoord(new_bounds.y1);
            const int64_t count = (int64_t(cx1) - cx0 + 1) * (int64_t(cy1) - cy0 + 1);
            if (count > 1024) {
                auto lit = large_.find(stroke_id);
                if (lit != large_.end()) {
                    lit->second = new_bounds;
                    return;
                }
            } else {
                auto it = stroke_cells_.find(stroke_id);
                if (it != stroke_cells_.end()) {
                    const auto& keys = it->second;
                    if (int64_t(keys.size()) == count &&
                        keys.front() == packKey(cx0, cy0) &&
                        keys.back() == packKey(cx1, cy1))
                        return;
                }
            }
        }
        remove(stroke_id);
        insert(stroke_id, new_bounds);
    }

    void query(const RectF& area, std::vector<uint32_t>& out_ids) const {
        out_ids.clear();
        if (area.empty()) return;
        for (const auto& [id, bounds] : large_)
            if (bounds.intersects(area)) out_ids.push_back(id);
        if (cells_.empty()) return;

        int cx0 = cellCoord(area.x0);
        int cy0 = cellCoord(area.y0);
        int cx1 = cellCoord(area.x1);
        int cy1 = cellCoord(area.y1);

        // At far zoom levels, scan active strokes instead of thousands of cells.
        int64_t cell_count = static_cast<int64_t>(cx1 - cx0 + 1) * static_cast<int64_t>(cy1 - cy0 + 1);
        if (cell_count > 4096) {
            out_ids.reserve(stroke_cells_.size());
            for (const auto& kv : stroke_cells_) {
                out_ids.push_back(kv.first);
            }
            return;
        }

        // Most nib queries stay in one cell. The IDs are already unique there.
        if (cell_count == 1) {
            auto it = cells_.find(packKey(cx0, cy0));
            if (it != cells_.end()) out_ids.insert(out_ids.end(), it->second.begin(), it->second.end());
            return;
        }
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                auto cit = cells_.find(packKey(cx, cy));
                if (cit == cells_.end()) continue;
                out_ids.insert(out_ids.end(), cit->second.begin(), cit->second.end());
            }
        }
        // Dense queries often collect the same stroke from several cells.
        // Emit set bits in ID order so erasure and paint order remain stable.
        // Very sparse IDs from old files stay on the comparison-sort path.
        if (out_ids.size() >= 128) {
            uint32_t last = *std::max_element(out_ids.begin(), out_ids.end());
            size_t words = last / 32 + 1;
            if (words <= 32768 && words <= out_ids.size()) {
                visits_.assign(words, 0);
                for (uint32_t id : out_ids) visits_[id / 32] |= uint32_t(1) << (id % 32);
                out_ids.clear();
                for (uint32_t i = 0; i < words; ++i) {
                    uint32_t word = visits_[i];
                    while (word) {
                        out_ids.push_back(i * 32 + std::countr_zero(word));
                        word &= word - 1;
                    }
                }
                return;
            }
        }
        std::sort(out_ids.begin(), out_ids.end());
        out_ids.erase(std::unique(out_ids.begin(), out_ids.end()), out_ids.end());
    }

private:
    mutable std::vector<uint32_t> visits_;
    std::unordered_map<uint32_t, RectF> large_;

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
