#pragma once

#include "types.hpp"

#include <cmath>
#include <vector>

namespace inkcanvas {

// Geometric shape recognizer for "Hold-to-Straighten" (Line, Circle/Ellipse, Rectangle, Triangle).
class ShapeSnapper {
public:
    static bool trySnap(const std::vector<StrokePoint>& pts, std::vector<StrokePoint>& out_pts) {
        if (pts.size() < 6) return false;

        // Compute path length and bounding box
        float path_len = 0.0f;
        RectF bb;
        for (size_t i = 0; i < pts.size(); ++i) {
            bb.include(pts[i].x, pts[i].y);
            if (i > 0) {
                path_len += (Vec2{pts[i].x, pts[i].y} - Vec2{pts[i - 1].x, pts[i - 1].y}).length();
            }
        }
        if (path_len < 24.0f) return false;

        Vec2 start{pts.front().x, pts.front().y};
        Vec2 end{pts.back().x, pts.back().y};
        float direct_dist = (end - start).length();
        float diag = std::sqrt(bb.width() * bb.width() + bb.height() * bb.height());
        if (diag < 16.0f) return false;

        // 1. Straight line test: direct distance close to path length & small max perpendicular deviation
        if (direct_dist > 20.0f && (direct_dist / path_len) > 0.88f) {
            float max_dev = 0.0f;
            Vec2 dir = (end - start) / direct_dist;
            for (const auto& p : pts) {
                Vec2 rel{p.x - start.x, p.y - start.y};
                float proj = rel.x * dir.x + rel.y * dir.y;
                Vec2 closest = start + dir * proj;
                float d = (Vec2{p.x, p.y} - closest).length();
                max_dev = std::max(max_dev, d);
            }
            if (max_dev < std::max(10.0f, direct_dist * 0.08f)) {
                // Snap nearly horizontal/vertical lines cleanly
                Vec2 snapped_end = end;
                float angle = static_cast<float>(std::atan2(static_cast<double>(end.y - start.y),
                                                            static_cast<double>(end.x - start.x)));
                constexpr float kSnapRad = 0.087f; // ~5 degrees
                float deg90 = std::round(angle / 1.5707963f) * 1.5707963f;
                if (std::abs(angle - deg90) < kSnapRad) {
                    snapped_end = {
                        start.x + direct_dist * std::cos(deg90),
                        start.y + direct_dist * std::sin(deg90)
                    };
                }
                emitLine(start, snapped_end, pts.front().pressure, out_pts);
                return true;
            }
        }

        // 2. Closed shape tests (Circle / Ellipse / Rectangle)
        bool is_closed = direct_dist < std::max(28.0f, diag * 0.25f);
        if (!is_closed) return false;

        Vec2 center{(bb.x0 + bb.x1) * 0.5f, (bb.y0 + bb.y1) * 0.5f};
        float rx = bb.width() * 0.5f;
        float ry = bb.height() * 0.5f;
        if (rx < 10.0f || ry < 10.0f) return false;

        // Test Ellipse / Circle fit: normalized radial error |(x-cx)^2/rx^2 + (y-cy)^2/ry^2 - 1|
        float radial_err_sum = 0.0f;
        for (const auto& p : pts) {
            float nx = (p.x - center.x) / rx;
            float ny = (p.y - center.y) / ry;
            float r = std::sqrt(nx * nx + ny * ny);
            radial_err_sum += std::abs(r - 1.0f);
        }
        float mean_radial_err = radial_err_sum / static_cast<float>(pts.size());

        // Test axis-aligned Rectangle fit: distance of each point to nearest BB edge
        float rect_err_sum = 0.0f;
        for (const auto& p : pts) {
            float dx = std::min(std::abs(p.x - bb.x0), std::abs(p.x - bb.x1));
            float dy = std::min(std::abs(p.y - bb.y0), std::abs(p.y - bb.y1));
            rect_err_sum += std::min(dx, dy);
        }
        float mean_rect_err = (rect_err_sum / static_cast<float>(pts.size())) / diag;

        if (mean_rect_err < 0.055f && mean_rect_err < mean_radial_err * 0.85f) {
            emitRect(bb, pts.front().pressure, out_pts);
            return true;
        }

        if (mean_radial_err < 0.16f) {
            // Snap nearly-circular ellipses to exact circles
            float ratio = rx / ry;
            if (ratio > 0.84f && ratio < 1.19f) {
                float r = (rx + ry) * 0.5f;
                rx = ry = r;
            }
            emitEllipse(center, rx, ry, pts.front().pressure, out_pts);
            return true;
        }

        return false;
    }

private:
    static void emitLine(Vec2 a, Vec2 b, uint16_t p, std::vector<StrokePoint>& out) {
        out.clear();
        int steps = std::max(2, static_cast<int>((b - a).length() / 12.0f));
        out.reserve(static_cast<size_t>(steps + 1));
        for (int i = 0; i <= steps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(steps);
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, p, 0});
        }
    }

    static void emitRect(const RectF& bb, uint16_t p, std::vector<StrokePoint>& out) {
        out.clear();
        Vec2 corners[5] = {
            {bb.x0, bb.y0}, {bb.x1, bb.y0}, {bb.x1, bb.y1}, {bb.x0, bb.y1}, {bb.x0, bb.y0}
        };
        for (int s = 0; s < 4; ++s) {
            Vec2 a = corners[s], b = corners[s + 1];
            int steps = std::max(2, static_cast<int>((b - a).length() / 16.0f));
            for (int i = 0; i < steps; ++i) {
                float t = static_cast<float>(i) / static_cast<float>(steps);
                out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, p, 0});
            }
        }
        out.push_back({bb.x0, bb.y0, p, 0});
    }

    static void emitEllipse(Vec2 c, float rx, float ry, uint16_t p, std::vector<StrokePoint>& out) {
        out.clear();
        constexpr int kSegs = 64;
        out.reserve(kSegs + 1);
        for (int i = 0; i <= kSegs; ++i) {
            float a = static_cast<float>(i) * (6.2831853f / static_cast<float>(kSegs));
            out.push_back({c.x + rx * std::cos(a), c.y + ry * std::sin(a), p, 0});
        }
    }
};

} // namespace inkcanvas
