#pragma once

#include "note_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace inkcanvas {

struct RasterizationLimits {
    size_t maxInputPoints = 4096;
    size_t maxSegments = 4096;
};

struct RasterizationStats {
    size_t pointsConsidered = 0;
    size_t segmentsEmitted = 0;
    size_t sourcePoints = 0;
    bool budgetApplied = false;
};

// A tap on an integer coordinate must reach a pixel center even at minimum zoom.
inline constexpr float kMinDotRadius = 0.708f;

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

inline bool validInkPoint(Vec2 p) {
    constexpr float maxScreen = 2 * Stroke::coordinateLimit * Camera::kMaxZoom;
    return std::abs(p.x) <= maxScreen && std::abs(p.y) <= maxScreen;
}

inline RefreshKind inkRefresh(const Stroke& s) {
    return s.gray || s.tool == ToolType::Highlighter || s.tool == ToolType::Pencil
        ? RefreshKind::Partial : RefreshKind::Handwrite;
}

inline RectI inkBounds(const Stroke& s, const Camera& cam, size_t start = 0) {
    RectI result;
    if (!(cam.zoom > 0 && cam.zoom <= Camera::kMaxZoom) ||
        !(s.base_width > 0 && s.base_width <= Stroke::maxWidth)) return {};
    for (size_t i = start; i < s.points.size(); ++i) {
        const auto& pt = s.points[i];
        Vec2 p = cam.worldToScreen(pt.x, pt.y);
        if (!validInkPoint(p)) return {};
        int pad = int(std::ceil(strokePointRadius(s, pt, cam.zoom))) + 2;
        result.include({int(p.x)-pad, int(p.y)-pad, int(p.x)+pad+1, int(p.y)+pad+1});
    }
    return result;
}

inline RectI rasterizeInk(Surface8& surf, const Stroke& s, const Camera& cam,
                          const RectI* clip, const std::vector<uint32_t>& samples,
                          size_t firstSegment = 1) {
    RectI dirty;
    const bool highlight = s.tool == ToolType::Highlighter;
    const bool pencil = s.tool == ToolType::Pencil;
    const size_t count = samples.empty() ? s.points.size() : samples.size();
    bool drewSegment = false;
    Vec2 a{};
    float ra = 0;
    const size_t start = firstSegment - 1;
    for (size_t i = start; i < count; ++i) {
        const auto& pt = s.points[samples.empty() ? i : samples[i]];
        Vec2 b = cam.worldToScreen(pt.x, pt.y);
        if (!validInkPoint(b)) return dirty;
        float rb = strokePointRadius(s, pt, cam.zoom);
        if (i == start) { a = b; ra = rb; continue; }
        if (a.x == b.x && a.y == b.y) continue;
        // Long strokes can cross a small eraser patch. Reject distant
        // segments before calculating capsule bounds and scanline spans.
        const float pad = std::max(ra, rb) + 1;
        if (!clip || (std::max(a.x, b.x) + pad > clip->x0 && std::min(a.x, b.x) - pad < clip->x1 &&
                      std::max(a.y, b.y) + pad > clip->y0 && std::min(a.y, b.y) - pad < clip->y1))
            dirty.include(surf.drawCapsule(a.x, a.y, ra, b.x, b.y, rb,
                highlight ? 195 : s.gray, highlight, clip, pencil));
        drewSegment = true;
        a = b;
        ra = rb;
    }
    if (!drewSegment && count) {
        ra = std::max(kMinDotRadius, ra);
        dirty = surf.drawCapsule(a.x, a.y, ra, a.x, a.y, ra,
            highlight ? 195 : s.gray, highlight, clip, pencil);
    }
    return dirty;
}

// During navigation collapse short, nearly straight runs in screen space.
// Preserve corners, reversals and endpoints. The saved path is never changed.
inline RectI rasterizeNavigationInk(Surface8& surf, const Stroke& s, const Camera& cam,
                                    const RectI* clip, const std::vector<uint32_t>& samples) {
    const size_t count = samples.empty() ? s.points.size() : samples.size();
    if (count < 3) return rasterizeInk(surf, s, cam, clip, samples);
    auto point = [&](size_t i) -> const StrokePoint& {
        return s.points[samples.empty() ? i : samples[i]];
    };
    auto screen = [&](size_t i) { return cam.worldToScreen(point(i).x, point(i).y); };
    const bool highlight = s.tool == ToolType::Highlighter;
    const auto shade = highlight ? 195 : s.gray;
    const float radius = strokePointRadius(s, point(0), cam.zoom);
    RectI dirty;
    Vec2 a = screen(0), b = screen(1);
    if (!validInkPoint(a) || !validInkPoint(b)) return {};
    const RectI viewport = clip ? clip->clipped(surf.width, surf.height)
                                : RectI{0, 0, surf.width, surf.height};
    auto emit = [&] {
        // At thumbnail scale a one-pixel centerline stays connected. Use the
        // clipped rasterizer for boundary crossings and wider brush marks.
        if (!highlight && radius <= 0.8f &&
            a.x >= viewport.x0 && a.x < viewport.x1 && a.y >= viewport.y0 && a.y < viewport.y1 &&
            b.x >= viewport.x0 && b.x < viewport.x1 && b.y >= viewport.y0 && b.y < viewport.y1) {
            surf.drawLineBresenham(int(a.x), int(a.y), int(b.x), int(b.y), shade);
            dirty.include(int(a.x), int(a.y));
            dirty.include(int(b.x), int(b.y));
        } else {
            dirty.include(surf.drawCapsule(a.x, a.y, radius, b.x, b.y, radius, shade, highlight, clip));
        }
        a = b;
    };
    for (size_t i = 2; i < count; ++i) {
        Vec2 c = screen(i);
        if (!validInkPoint(c)) return {};
        const Vec2 u = b - a, v = c - b;
        const float cross = u.x*v.y - u.y*v.x;
        if (u.lengthSq() > 12*12 || u.x*v.x + u.y*v.y < 0 ||
            cross*cross > 0.64f * (c-a).lengthSq()) emit();
        b = c;
    }
    emit();
    return dirty;
}

inline RectI rasterizeStroke(Surface8& surf, const Stroke& s, const Camera& cam,
                             const RectI* clip = nullptr, bool fastDraft = false) {
    RectI dirty;
    if (s.points.empty()) return dirty;
    if (s.polyline && fastDraft) return rasterizeNavigationInk(surf, s, cam, clip, s.samples);
    if (s.polyline) return rasterizeInk(surf, s, cam, clip, s.samples);
    for (const auto& p : s.points)
        if (!validInkPoint(cam.worldToScreen(p.x, p.y))) return {};
    const bool mult = (s.tool == ToolType::Highlighter);
    const bool textured = (s.tool == ToolType::Pencil) && !fastDraft;
    const uint8_t gray = mult ? 195 : s.gray;

    if (s.points.size() == 1) {
        Vec2 sp = cam.worldToScreen(s.points[0].x, s.points[0].y);
        float r = std::max(kMinDotRadius, strokePointRadius(s, s.points[0], cam.zoom));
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

    auto emitSeg = [&](float x0, float y0, float r0, float x1, float y1, float r1) {
        if (!clip ||
            !(std::max(x0, x1) < clip->x0 - clipPad || std::min(x0, x1) > clip->x1 + clipPad ||
              std::max(y0, y1) < clip->y0 - clipPad || std::min(y0, y1) > clip->y1 + clipPad)) {
            dirty.include(surf.drawCapsule(x0, y0, r0, x1, y1, r1, gray, mult, clip, textured));
        }
    };
    // Uniform-width chains arrive as many short capsules; merge runs that stay within 0.25 px
    // of one chord so each pixel row is filled once instead of several times.
    constexpr int kMaxRun = 8;
    float runX[kMaxRun + 1], runY[kMaxRun + 1];
    int run = 0;
    auto flush = [&] {
        if (run > 0) emitSeg(runX[0], runY[0], constR, runX[run], runY[run], constR);
        run = 0;
    };
    auto drawSeg = [&](float x0, float y0, float r0, float x1, float y1, float r1) {
        if (!uniformRadius) return emitSeg(x0, y0, r0, x1, y1, r1);
        if (run > 0 && (runX[run] != x0 || runY[run] != y0)) flush();
        if (run == 0) {
            runX[0] = x0;
            runY[0] = y0;
        } else if (run < kMaxRun) {
            float cx = x1 - runX[0], cy = y1 - runY[0], len2 = cx * cx + cy * cy;
            bool fits = true;
            for (int k = 1; k <= run && fits; ++k) {
                float px = runX[k] - runX[0], py = runY[k] - runY[0];
                float t = px * cx + py * cy, cross = px * cy - py * cx;
                fits = t >= 0 && t <= len2 && cross * cross <= 0.0625f * len2;
            }
            if (!fits) {
                float sx = runX[run], sy = runY[run];
                flush();
                runX[0] = sx;
                runY[0] = sy;
            }
        } else {
            float sx = runX[run], sy = runY[run];
            flush();
            runX[0] = sx;
            runY[0] = sy;
        }
        ++run;
        runX[run] = x1;
        runY[run] = y1;
    };

    const size_t n = s.points.size();
    if (fastDraft) {
        float px0 = (s.points[0].x - cx) * cz;
        float py0 = (s.points[0].y - cy) * cz;
        float pr0 = uniformRadius ? constR : strokePointRadius(s, s.points[0], cz);
        size_t step = (n > 20) ? 2 : 1;
        for (size_t i = step; i < n; i += step) {
            float px1 = (s.points[i].x - cx) * cz;
            float py1 = (s.points[i].y - cy) * cz;
            float pr1 = uniformRadius ? constR : strokePointRadius(s, s.points[i], cz);
            drawSeg(px0, py0, pr0, px1, py1, pr1);
            px0 = px1; py0 = py1; pr0 = pr1;
        }
        if (step > 1 && (n - 1) % step != 0) {
            float px1 = (s.points[n - 1].x - cx) * cz;
            float py1 = (s.points[n - 1].y - cy) * cz;
            float pr1 = uniformRadius ? constR : strokePointRadius(s, s.points[n - 1], cz);
            drawSeg(px0, py0, pr0, px1, py1, pr1);
        }
        flush();
        return dirty;
    }

    float p0x = (s.points[0].x - cx) * cz;
    float p0y = (s.points[0].y - cy) * cz;
    float r0 = uniformRadius ? constR : strokePointRadius(s, s.points[0], cz);

    float p1x = (s.points[1].x - cx) * cz;
    float p1y = (s.points[1].y - cy) * cz;
    float r1 = uniformRadius ? constR : strokePointRadius(s, s.points[1], cz);

    if (s.points.size() == 2) {
        drawSeg(p0x, p0y, r0, p1x, p1y, r1);
        flush();
        return dirty;
    }

    // Keep sharp corners (dot <= 0) and draw near-straight bends (<= 0.6 px) as one segment.
    // Sample other midpoint Bezier curves at 1/3, 2/3 and 1 without allocating.
    float m0x = 0.5f * (p0x + p1x);
    float m0y = 0.5f * (p0y + p1y);
    float rm0 = 0.5f * (r0 + r1);
    drawSeg(p0x, p0y, r0, m0x, m0y, rm0);

    for (size_t i = 1; i + 1 < n; ++i) {
        float p2x = (s.points[i + 1].x - cx) * cz;
        float p2y = (s.points[i + 1].y - cy) * cz;
        float r2 = uniformRadius ? constR : strokePointRadius(s, s.points[i + 1], cz);

        float m1x = 0.5f * (p1x + p2x);
        float m1y = 0.5f * (p1y + p2y);
        float rm1 = 0.5f * (r1 + r2);

        bool visible = !clip ||
            !(std::max({m0x, p1x, m1x}) < clip->x0 - clipPad ||
              std::min({m0x, p1x, m1x}) > clip->x1 + clipPad ||
              std::max({m0y, p1y, m1y}) < clip->y0 - clipPad ||
              std::min({m0y, p1y, m1y}) > clip->y1 + clipPad);

        if (visible) {
            float v0x = p1x - p0x;
            float v0y = p1y - p0y;
            float v1x = p2x - p1x;
            float v1y = p2y - p1y;
            float cdx = m1x - m0x;
            float cdy = m1y - m0y;
            float chordLenSq = cdx * cdx + cdy * cdy;
            float cross = (p1x - m0x) * cdy - (p1y - m0y) * cdx;

            if (v0x * v1x + v0y * v1y <= 0.0f) {
                drawSeg(m0x, m0y, rm0, p1x, p1y, r1);
                drawSeg(p1x, p1y, r1, m1x, m1y, rm1);
            } else if (cross * cross > 0.36f * chordLenSq) {
                constexpr float kW0 = 4.0f / 9.0f;
                constexpr float kW1 = 4.0f / 9.0f;
                constexpr float kW2 = 1.0f / 9.0f;
                float q1x = kW0 * m0x + kW1 * p1x + kW2 * m1x;
                float q1y = kW0 * m0y + kW1 * p1y + kW2 * m1y;
                float qr1 = rm0 + (rm1 - rm0) * (1.0f / 3.0f);
                float q2x = kW2 * m0x + kW1 * p1x + kW0 * m1x;
                float q2y = kW2 * m0y + kW1 * p1y + kW0 * m1y;
                float qr2 = rm0 + (rm1 - rm0) * (2.0f / 3.0f);
                drawSeg(m0x, m0y, rm0, q1x, q1y, qr1);
                drawSeg(q1x, q1y, qr1, q2x, q2y, qr2);
                drawSeg(q2x, q2y, qr2, m1x, m1y, rm1);
            } else {
                drawSeg(m0x, m0y, rm0, m1x, m1y, rm1);
            }
        }

        p0x = p1x; p0y = p1y; r0 = r1;
        p1x = p2x; p1y = p2y; r1 = r2;
        m0x = m1x; m0y = m1y; rm0 = rm1;
    }

    drawSeg(m0x, m0y, rm0, p1x, p1y, r1);
    flush();
    return dirty;
}

inline RectI rasterizeStrokeBounded(Surface8& surf, const Stroke& s, const Camera& cam,
                                    const RectI* clip = nullptr, bool fastDraft = false,
                                    RasterizationLimits limits = {},
                                    RasterizationStats* stats = nullptr) {
    limits.maxInputPoints = std::clamp(limits.maxInputPoints, size_t(64), size_t(4096));
    limits.maxSegments = std::clamp(limits.maxSegments, size_t(64), size_t(4096));
    if (stats) *stats = {0, 0, s.points.size(), false};

    const size_t sourcePoints = s.points.size();
    if (!(cam.zoom > 0 && cam.zoom <= Camera::kMaxZoom) ||
        !(s.base_width > 0 && s.base_width <= Stroke::maxWidth) ||
        (clip && clip->clipped(surf.width, surf.height).empty())) return {};
    const size_t targetPoints = std::min(limits.maxSegments + 1, limits.maxInputPoints);
    if (s.polyline && sourcePoints > targetPoints) {
        std::vector<uint32_t> temporary;
        const bool cached = targetPoints == Stroke::pointBudget && !s.samples.empty();
        if (!cached) s.prepareSamples(temporary, targetPoints);
        const auto& indices = cached ? s.samples : temporary;
        if (stats) *stats = {indices.size(), indices.size()-1, sourcePoints, true};
        if (fastDraft) return rasterizeNavigationInk(surf, s, cam, clip, indices);
        return rasterizeInk(surf, s, cam, clip, indices);
    }
    if (sourcePoints <= limits.maxInputPoints &&
        (sourcePoints == 0 || sourcePoints - 1 <= limits.maxSegments)) {
        if (stats) {
            stats->pointsConsidered = sourcePoints;
            stats->segmentsEmitted = sourcePoints > 1 ? sourcePoints - 1 : 0;
        }
        return rasterizeStroke(surf, s, cam, clip, fastDraft);
    }
    if (sourcePoints == 0) return {};

    const size_t step = std::max<size_t>(1,
        (sourcePoints - 1 + targetPoints - 2) / (targetPoints - 1));
    Stroke bounded;
    bounded.polyline = false;
    bounded.id = s.id;
    bounded.layer_id = s.layer_id;
    bounded.tool = s.tool;
    bounded.gray = s.gray;
    bounded.base_width = s.base_width;
    bounded.points.reserve(std::min(sourcePoints, targetPoints));
    for (size_t i = 0; i < sourcePoints; i += step)
        bounded.points.push_back(s.points[i]);
    if (bounded.points.empty() || bounded.points.back().x != s.points.back().x ||
        bounded.points.back().y != s.points.back().y)
        bounded.points.push_back(s.points.back());
    if (bounded.points.size() > targetPoints)
        bounded.points.resize(targetPoints);
    bounded.recomputeBounds();

    if (stats) {
        stats->pointsConsidered = bounded.points.size();
        stats->segmentsEmitted = bounded.points.size() > 1 ? bounded.points.size() - 1 : 0;
        stats->budgetApplied = true;
    }
    return rasterizeStroke(surf, bounded, cam, clip, fastDraft);
}

} // namespace inkcanvas
