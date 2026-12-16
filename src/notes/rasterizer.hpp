#pragma once

#include "note_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace inkcanvas {

inline float strokePointRadius(const Stroke& s, const StrokePoint& p, float zoom) {
    float w = s.base_width;
    if (s.tool == ToolType::Fountain) {
        float pf = (p.pressure > 0) ? (static_cast<float>(p.pressure) / 4095.0f) : 0.55f;
        w = s.base_width * (0.45f + 1.15f * std::clamp(pf, 0.0f, 1.0f));
    } else if (s.tool == ToolType::Pencil) {
        float pf = (p.pressure > 0) ? (static_cast<float>(p.pressure) / 4095.0f) : 0.6f;
        w = s.base_width * (0.75f + 0.55f * std::clamp(pf, 0.0f, 1.0f));
    } else if (s.tool == ToolType::Marker) {
        w = s.base_width * 2.2f;
    } else if (s.tool == ToolType::Highlighter) {
        w = s.base_width * 4.5f;
    }
    return std::max(0.65f, 0.5f * w * zoom);
}

inline RectI rasterizeStroke(Surface8& surf, const Stroke& s, const Camera& cam, const RectI* clip = nullptr) {
    RectI dirty;
    if (s.points.empty()) return dirty;
    const bool mult = (s.tool == ToolType::Highlighter);
    const bool textured = (s.tool == ToolType::Pencil);
    const uint8_t gray = (s.tool == ToolType::Highlighter) ? 195 : s.gray;

    if (s.points.size() == 1) {
        Vec2 sp = cam.worldToScreen(s.points[0].x, s.points[0].y);
        float r = strokePointRadius(s, s.points[0], cam.zoom);
        surf.fillCircle(sp.x, sp.y, r, gray, mult, clip);
        dirty = RectI{
            static_cast<int>(std::floor(sp.x - r - 1)),
            static_cast<int>(std::floor(sp.y - r - 1)),
            static_cast<int>(std::ceil(sp.x + r + 1)),
            static_cast<int>(std::ceil(sp.y + r + 1))
        };
        return dirty;
    }

    const bool uniformRadius = (s.tool != ToolType::Fountain && s.tool != ToolType::Pencil);
    const float constR = uniformRadius ? strokePointRadius(s, s.points[0], cam.zoom) : 0.0f;
    const float clipPad = clip ? (s.base_width * cam.zoom * (mult ? 2.25f : (s.tool == ToolType::Marker ? 1.3f : 1.0f)) + 2.0f) : 0.0f;
    const float cx = cam.x, cy = cam.y, cz = cam.zoom;

    float prevX = (s.points[0].x - cx) * cz;
    float prevY = (s.points[0].y - cy) * cz;
    float prevR = uniformRadius ? constR : strokePointRadius(s, s.points[0], cz);

    for (size_t i = 1; i < s.points.size(); ++i) {
        float curX = (s.points[i].x - cx) * cz;
        float curY = (s.points[i].y - cy) * cz;
        float curR = uniformRadius ? constR : strokePointRadius(s, s.points[i], cz);
        if (!clip ||
            !(std::max(prevX, curX) < clip->x0 - clipPad || std::min(prevX, curX) > clip->x1 + clipPad ||
              std::max(prevY, curY) < clip->y0 - clipPad || std::min(prevY, curY) > clip->y1 + clipPad)) {
            dirty.include(surf.drawCapsule(prevX, prevY, prevR, curX, curY, curR, gray, mult, clip, textured));
        }
        prevX = curX;
        prevY = curY;
        prevR = curR;
    }
    return dirty;
}

} // namespace inkcanvas
