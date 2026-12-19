#pragma once

#include "../gfx/geometry.hpp"
#include "../gfx/surface.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace inkcanvas {

enum class ToolType : uint8_t {
    Fineliner = 0,
    Fountain = 1,
    Highlighter = 2,
    StrokeEraser = 3,
    Lasso = 4,
    Pan = 5,
    Pencil = 6,
    Marker = 7,
};

enum class ShapeKind : uint8_t {
    Line = 0,
    Arrow = 1,
    Rect = 2,
    Circle = 3,
    Triangle = 4,
    Axes = 5,
};

struct StrokePoint {
    float x = 0.0f;
    float y = 0.0f;
    uint16_t pressure = 2048; // 0..4095
    uint16_t dt_ms = 0;       // milliseconds since the previous point
    int16_t tilt_x = 0;       // -9000..+9000 when reported
    int16_t tilt_y = 0;
    int64_t timestamp_us = 0; // monotonic event time when available
};

struct Stroke {
    static constexpr float coordinateLimit = 1e8f;
    static constexpr float minWidth = 0.2f, maxWidth = 128.0f;
    uint32_t id = 0;
    uint32_t layer_id = 1;
    ToolType tool = ToolType::Fineliner;
    uint8_t gray = 0;         // 0 is black, 255 is white
    float base_width = 2.6f;  // world units
    // Pre-v4 strokes retain their original smoothing.
    bool polyline = true;
    uint32_t order = 0; // Cut pieces inherit their parent's stacking position.
    RectF bounds;
    std::vector<StrokePoint> points;

    // Derived only from vector input. Compact in batches so an append
    // cannot change the sampling stride of the entire stroke.
    static constexpr size_t pointBudget = 4096;
    std::vector<uint32_t> samples;

    void compact(std::vector<uint32_t>& indices) const {
        auto score = [&](size_t i) {
            const auto& a = points[indices[i-1]];
            const auto& b = points[indices[i]];
            const auto& c = points[indices[i+1]];
            Vec2 u{b.x-a.x, b.y-a.y}, v{c.x-b.x, c.y-b.y};
            if (!v.lengthSq()) return -1.0f;
            if (!u.lengthSq()) return 0.0f;
            if (u.x*v.x + u.y*v.y <= 0) return std::numeric_limits<float>::max();
            float area = std::abs(u.x*v.y - u.y*v.x);
            return std::isfinite(area) ? area : 0.0f;
        };
        // Remove alternate low-area vertices. Keep reversals, including
        // small ones between long straight runs, ahead of smooth samples.
        std::vector<std::pair<float, size_t>> candidates;
        candidates.reserve(indices.size());
        for (size_t i = 1; i + 1 < indices.size(); ++i)
            candidates.emplace_back(score(i), i);
        const size_t count = indices.size() / 4;
        std::nth_element(candidates.begin(), candidates.begin()+count, candidates.end(),
            [](auto a, auto b) {
                if (a.first != b.first) return a.first < b.first;
                if ((a.second ^ b.second) & 1) return (a.second & 1) != 0;
                return a.second < b.second;
            });
        for (size_t i = 0; i < count; ++i) indices[candidates[i].second] = UINT32_MAX;
        std::erase(indices, UINT32_MAX);
    }

    bool appendSample(std::vector<uint32_t>& indices, uint32_t i, size_t limit) const {
        if (i < limit) return false;
        if (indices.empty()) {
            indices.reserve(limit);
            for (uint32_t j = 0; j < limit; ++j) indices.push_back(j);
        }
        bool changed = indices.size() == limit;
        if (changed) compact(indices);
        indices.push_back(i);
        return changed;
    }

    void prepareSamples(std::vector<uint32_t>& indices, size_t limit) const {
        indices.clear();
        for (size_t i = limit; i < points.size(); ++i)
            appendSample(indices, uint32_t(i), limit);
    }

    void recomputeBounds() {
        if (polyline) prepareSamples(samples, pointBudget);
        bounds = RectF{};
        float pad = base_width * (tool == ToolType::Highlighter ? 2.25f : 1.5f) + 2.0f;
        for (const auto& p : points) {
            if (std::abs(p.x) < coordinateLimit && std::abs(p.y) < coordinateLimit)
                bounds.include(p.x, p.y, pad);
        }
    }
};

struct Bookmark {
    std::string name;
    float cam_x = 0.0f;
    float cam_y = 0.0f;
    float zoom = 1.0f;
};

struct LayerInfo {
    uint32_t id = 1;
    std::string name = "Ink";
    bool visible = true;
    bool locked = false;
};

} // namespace inkcanvas
