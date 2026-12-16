#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace inkcanvas {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const { return {x / s, y / s}; }

    float lengthSq() const { return x * x + y * y; }
    float length() const { return std::sqrt(lengthSq()); }
};

struct RectI {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;

    bool empty() const { return x1 <= x0 || y1 <= y0; }
    int width() const { return empty() ? 0 : (x1 - x0); }
    int height() const { return empty() ? 0 : (y1 - y0); }

    void include(int x, int y) {
        if (empty()) {
            x0 = x;
            y0 = y;
            x1 = x + 1;
            y1 = y + 1;
        } else {
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x + 1);
            y1 = std::max(y1, y + 1);
        }
    }

    void include(const RectI& r) {
        if (r.empty()) return;
        if (empty()) {
            *this = r;
        } else {
            x0 = std::min(x0, r.x0);
            y0 = std::min(y0, r.y0);
            x1 = std::max(x1, r.x1);
            y1 = std::max(y1, r.y1);
        }
    }

    RectI expanded(int pad) const {
        if (empty()) return {};
        return {x0 - pad, y0 - pad, x1 + pad, y1 + pad};
    }

    RectI clipped(int max_w, int max_h) const {
        if (empty()) return {};
        return {
            std::max(0, x0),
            std::max(0, y0),
            std::min(max_w, x1),
            std::min(max_h, y1)
        };
    }

    bool contains(int x, int y) const {
        return x >= x0 && x < x1 && y >= y0 && y < y1;
    }
};

struct RectF {
    float x0 = std::numeric_limits<float>::infinity();
    float y0 = std::numeric_limits<float>::infinity();
    float x1 = -std::numeric_limits<float>::infinity();
    float y1 = -std::numeric_limits<float>::infinity();

    bool empty() const { return x1 < x0 || y1 < y0; }
    float width() const { return empty() ? 0.0f : (x1 - x0); }
    float height() const { return empty() ? 0.0f : (y1 - y0); }

    void include(float x, float y, float pad = 0.0f) {
        x0 = std::min(x0, x - pad);
        y0 = std::min(y0, y - pad);
        x1 = std::max(x1, x + pad);
        y1 = std::max(y1, y + pad);
    }

    void include(const RectF& r) {
        if (r.empty()) return;
        x0 = std::min(x0, r.x0);
        y0 = std::min(y0, r.y0);
        x1 = std::max(x1, r.x1);
        y1 = std::max(y1, r.y1);
    }

    bool intersects(const RectF& o) const {
        if (empty() || o.empty()) return false;
        return !(x1 < o.x0 || o.x1 < x0 || y1 < o.y0 || o.y1 < y0);
    }
};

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

enum class TemplateType : uint8_t {
    Blank = 0,
    DotGrid = 1,
    SquareGrid = 2,
    Ruled = 3,
    Isometric = 4,
};

enum class Handedness : uint8_t {
    RightHanded = 0,
    LeftHanded = 1,
};

enum class CornerPos : uint8_t {
    TopRight = 0,
    TopLeft = 1,
    BottomRight = 2,
    BottomLeft = 3,
};

struct StrokePoint {
    float x = 0.0f;
    float y = 0.0f;
    uint16_t pressure = 2048; // 0..4095
    uint16_t dt_ms = 0;       // delta ms from previous point
};

struct Stroke {
    uint32_t id = 0;
    ToolType tool = ToolType::Fineliner;
    uint8_t gray = 0;         // 0 = pure black, 255 = white
    float base_width = 2.6f;  // world units
    RectF bounds;
    std::vector<StrokePoint> points;

    void recomputeBounds() {
        bounds = RectF{};
        float pad = base_width * 1.5f + 2.0f;
        for (const auto& p : points) {
            bounds.include(p.x, p.y, pad);
        }
    }
};

struct Camera {
    float x = 0.0f;    // world coordinate at top-left of screen
    float y = 0.0f;
    float zoom = 1.0f; // screen pixels per world unit

    static constexpr float kMinZoom = 0.15f;
    static constexpr float kMaxZoom = 6.0f;

    Vec2 screenToWorld(float sx, float sy) const {
        return {x + sx / zoom, y + sy / zoom};
    }

    Vec2 worldToScreen(float wx, float wy) const {
        return {(wx - x) * zoom, (wy - y) * zoom};
    }

    RectF visibleWorld(int screen_w, int screen_h) const {
        RectF r;
        r.x0 = x;
        r.y0 = y;
        r.x1 = x + static_cast<float>(screen_w) / zoom;
        r.y1 = y + static_cast<float>(screen_h) / zoom;
        return r;
    }

    void zoomAt(float sx, float sy, float factor) {
        Vec2 before = screenToWorld(sx, sy);
        zoom = std::clamp(zoom * factor, kMinZoom, kMaxZoom);
        x = before.x - sx / zoom;
        y = before.y - sy / zoom;
    }
};

struct Bookmark {
    std::string name;
    float cam_x = 0.0f;
    float cam_y = 0.0f;
    float zoom = 1.0f;
};

} // namespace inkcanvas
