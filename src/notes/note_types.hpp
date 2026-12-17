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
    static constexpr float minWidth = 0.2f, maxWidth = 128.0f;
    uint32_t id = 0;
    uint32_t layer_id = 1;
    ToolType tool = ToolType::Fineliner;
    uint8_t gray = 0;         // 0 is black, 255 is white
    float base_width = 2.6f;  // world units
    RectF bounds;
    std::vector<StrokePoint> points;

    void recomputeBounds() {
        bounds = RectF{};
        float pad = base_width * (tool == ToolType::Highlighter ? 2.25f : 1.5f) + 2.0f;
        for (const auto& p : points) {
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
