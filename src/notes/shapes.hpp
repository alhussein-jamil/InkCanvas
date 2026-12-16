#pragma once

#include "note_types.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace inkcanvas {

// Geometric shape generator for all 6 InkCanvas shapes (Line, Arrow, Rect, Circle, Triangle, Axes).
class ShapeBuilder {
public:
    static void build(ShapeKind kind, Vec2 originScreen, Vec2 endScreen,
                      const Camera& cam, bool livePreview, std::vector<StrokePoint>& out) {
        out.clear();
        auto append = [&](Vec2 s) {
            Vec2 w = cam.screenToWorld(s.x, s.y);
            out.push_back({w.x, w.y, 2048, 0});
        };

        Vec2 delta = endScreen - originScreen;
        float dist = delta.length();
        if (dist < 3.0f) return;

        switch (kind) {
            case ShapeKind::Line: {
                append(originScreen);
                append(endScreen);
                break;
            }
            case ShapeKind::Arrow: {
                append(originScreen);
                append(endScreen);
                // Crisp vector arrowhead (proportional to length, clamped 16..42 px)
                float headLen = std::clamp(dist * 0.22f, 16.0f, 42.0f);
                Vec2 dir = delta / dist;
                Vec2 perp{-dir.y, dir.x};
                Vec2 base = endScreen - dir * headLen;
                Vec2 left = base + perp * (headLen * 0.45f);
                Vec2 right = base - perp * (headLen * 0.45f);
                append(left);
                append(endScreen);
                append(right);
                break;
            }
            case ShapeKind::Rect: {
                float x0 = std::min(originScreen.x, endScreen.x);
                float y0 = std::min(originScreen.y, endScreen.y);
                float x1 = std::max(originScreen.x, endScreen.x);
                float y1 = std::max(originScreen.y, endScreen.y);
                append({x0, y0});
                append({x1, y0});
                append({x1, y1});
                append({x0, y1});
                append({x0, y0});
                break;
            }
            case ShapeKind::Circle: {
                int n = livePreview
                    ? 48
                    : std::clamp(int(std::ceil(5.0f * std::sqrt(dist * Camera::kMaxZoom / cam.zoom))), 32, 1024);
                out.reserve(size_t(n + 1));
                for (int i = 0; i < n; ++i) {
                    float a = 6.283185307f * float(i) / float(n);
                    append(originScreen + Vec2{std::cos(a), std::sin(a)} * dist);
                }
                if (!out.empty()) out.push_back(out.front());
                break;
            }
            case ShapeKind::Triangle: {
                float x0 = std::min(originScreen.x, endScreen.x);
                float y0 = std::min(originScreen.y, endScreen.y);
                float x1 = std::max(originScreen.x, endScreen.x);
                float y1 = std::max(originScreen.y, endScreen.y);
                float midX = (x0 + x1) * 0.5f;
                append({midX, y0});
                append({x1, y1});
                append({x0, y1});
                append({midX, y0});
                break;
            }
            case ShapeKind::Axes: {
                // Cartesian X/Y axes from origin (bottom-left of drag) or centered if dragged down-right
                float x0 = std::min(originScreen.x, endScreen.x);
                float y0 = std::min(originScreen.y, endScreen.y);
                float x1 = std::max(originScreen.x, endScreen.x);
                float y1 = std::max(originScreen.y, endScreen.y);
                float w = x1 - x0;
                float h = y1 - y0;
                if (w < 12.0f || h < 12.0f) return;
                float head = std::clamp(std::min(w, h) * 0.12f, 12.0f, 26.0f);
                // Y-axis (top arrow down to origin)
                append({x0 - head * 0.45f, y0 + head});
                append({x0, y0});
                append({x0 + head * 0.45f, y0 + head});
                append({x0, y0});
                append({x0, y1});
                // X-axis (origin right to X arrow)
                append({x1, y1});
                append({x1 - head, y1 - head * 0.45f});
                append({x1, y1});
                append({x1 - head, y1 + head * 0.45f});
                break;
            }
        }
    }
};

} // namespace inkcanvas
