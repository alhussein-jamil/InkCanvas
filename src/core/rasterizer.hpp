#pragma once

#include "types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace inkcanvas {

// High-speed 8-bit grayscale surface (0=black, 255=white) with direct blit to 8/24/32bpp E-Ink FB.
class Surface8 {
public:
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;

    void resize(int w, int h) {
        if (w == width && h == height && !pixels.empty()) return;
        width = std::max(1, w);
        height = std::max(1, h);
        pixels.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 255);
    }

    void clear(uint8_t gray = 255) {
        if (!pixels.empty()) {
            std::memset(pixels.data(), gray, pixels.size());
        }
    }

    inline void setPixel(int x, int y, uint8_t gray) {
        if (static_cast<unsigned>(x) < static_cast<unsigned>(width) &&
            static_cast<unsigned>(y) < static_cast<unsigned>(height)) {
            pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = gray;
        }
    }

    inline void darkenPixel(int x, int y, uint8_t gray) {
        if (static_cast<unsigned>(x) < static_cast<unsigned>(width) &&
            static_cast<unsigned>(y) < static_cast<unsigned>(height)) {
            uint8_t& dst = pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            if (gray < dst) dst = gray;
        }
    }

    void fillRect(int x0, int y0, int x1, int y1, uint8_t gray) {
        x0 = std::max(0, x0);
        y0 = std::max(0, y0);
        x1 = std::min(width, x1);
        y1 = std::min(height, y1);
        if (x1 <= x0 || y1 <= y0) return;
        size_t span = static_cast<size_t>(x1 - x0);
        if (x1 - x0 == width) {
            std::memset(pixels.data() + size_t(y0) * width, gray, span * (y1 - y0));
            return;
        }
        for (int y = y0; y < y1; ++y) {
            std::memset(pixels.data() + static_cast<size_t>(y) * width + x0, gray, span);
        }
    }

    void strokeRect(int x0, int y0, int x1, int y1, int thickness, uint8_t gray) {
        fillRect(x0, y0, x1, y0 + thickness, gray);
        fillRect(x0, y1 - thickness, x1, y1, gray);
        fillRect(x0, y0, x0 + thickness, y1, gray);
        fillRect(x1 - thickness, y0, x1, y1, gray);
    }

    void fillCircle(float cx, float cy, float r, uint8_t gray, bool multiply = false, const RectI* clip = nullptr) {
        int ix0 = std::max(0, static_cast<int>(std::floor(cx - r)));
        int iy0 = std::max(0, static_cast<int>(std::floor(cy - r)));
        int ix1 = std::min(width - 1, static_cast<int>(std::ceil(cx + r)));
        int iy1 = std::min(height - 1, static_cast<int>(std::ceil(cy + r)));
        if (clip) {
            ix0 = std::max(ix0, clip->x0);
            ix1 = std::min(ix1, clip->x1 - 1);
            iy0 = std::max(iy0, clip->y0);
            iy1 = std::min(iy1, clip->y1 - 1);
        }
        float r2 = r * r;
        for (int y = iy0; y <= iy1; ++y) {
            float dy = static_cast<float>(y) + 0.5f - cy;
            float dy2 = dy * dy;
            uint8_t* row = pixels.data() + static_cast<size_t>(y) * width;
            for (int x = ix0; x <= ix1; ++x) {
                float dx = static_cast<float>(x) + 0.5f - cx;
                if (dx * dx + dy2 <= r2) {
                    if (multiply) {
                        if (gray < row[x]) row[x] = gray;
                    } else {
                        row[x] = gray;
                    }
                }
            }
        }
    }

    // Ultra-fast tapered capsule segment rasterizer (returns dirty screen RectI)
    // `textured`: deterministic graphite grain stipple for Pencil brush
    RectI drawCapsule(float x0, float y0, float r0,
                      float x1, float y1, float r1,
                      uint8_t gray, bool multiply = false, const RectI* clip = nullptr,
                      bool textured = false) {
        float max_r = std::max(r0, r1);
        int bx0 = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - max_r - 1.0f)));
        int by0 = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - max_r - 1.0f)));
        int bx1 = std::min(width, static_cast<int>(std::ceil(std::max(x0, x1) + max_r + 1.0f)));
        int by1 = std::min(height, static_cast<int>(std::ceil(std::max(y0, y1) + max_r + 1.0f)));
        if (clip) {
            bx0 = std::max(bx0, clip->x0);
            by0 = std::max(by0, clip->y0);
            bx1 = std::min(bx1, clip->x1);
            by1 = std::min(by1, clip->y1);
        }
        if (bx1 <= bx0 || by1 <= by0) return {};

        float vx = x1 - x0;
        float vy = y1 - y0;
        float len2 = vx * vx + vy * vy;

        if (len2 < 0.01f) {
            fillCircle(x0, y0, max_r, gray, multiply, clip);
            return {bx0, by0, bx1, by1};
        }

        float inv_len2 = 1.0f / len2;
        float dr = r1 - r0;
        bool narrow = std::abs(vy) > 4 && bx1 - bx0 > 16;
        float slope = narrow ? vx / vy : 0;
        float extent = narrow ? max_r * std::sqrt(1 + slope * slope) + 1 : 0;

        for (int y = by0; y < by1; ++y) {
            float py = static_cast<float>(y) + 0.5f - y0;
            uint8_t* row = pixels.data() + static_cast<size_t>(y) * width;
            int left = bx0, right = bx1;
            if (narrow) {
                float center = x0 + py * slope;
                left = std::max(left, int(center - extent));
                right = std::min(right, int(center + extent) + 1);
            }
            auto covers = [&](int x) {
                float px = static_cast<float>(x) + 0.5f - x0;
                float t = std::clamp((px * vx + py * vy) * inv_len2, 0.0f, 1.0f);
                float dx = px - vx * t;
                float dy = py - vy * t;
                float r = r0 + dr * t;
                return dx * dx + dy * dy <= r * r;
            };
            if (!multiply && !textured && dr == 0 && right - left >= 10) {
                while (left < right && !covers(left)) ++left;
                while (right > left && !covers(right - 1)) --right;
                if (right > left) std::memset(row + left, gray, right - left);
                continue;
            }
            for (int x = left; x < right; ++x) {
                float px = static_cast<float>(x) + 0.5f - x0;
                float t = std::clamp((px * vx + py * vy) * inv_len2, 0.0f, 1.0f);
                float dx = px - vx * t;
                float dy = py - vy * t;
                float r = r0 + dr * t;
                float d2 = dx * dx + dy * dy;
                if (d2 <= r * r) {
                    if (textured) {
                        // Deterministic graphite grain: denser at center, airy at edges
                        uint32_t h = (static_cast<uint32_t>(x) * 374761393u) ^ (static_cast<uint32_t>(y) * 668265263u);
                        h = (h ^ (h >> 13)) * 1274126177u;
                        uint32_t grain = (h >> 24) & 255u;
                        float edge = (r > 0.5f) ? (d2 / (r * r)) : 0.0f;
                        uint32_t thresh = static_cast<uint32_t>(215.0f - edge * 135.0f);
                        if (grain < thresh) {
                            uint8_t shade = static_cast<uint8_t>(std::min<int>(255, int(gray) + 45 + int(grain & 31u)));
                            if (shade < row[x]) row[x] = shade;
                        }
                    } else if (multiply) {
                        if (gray < row[x]) row[x] = gray;
                    } else {
                        row[x] = gray;
                    }
                }
            }
        }
        return {bx0, by0, bx1, by1};
    }

    void drawLineBresenham(int x0, int y0, int x1, int y1, uint8_t gray) {
        int dx = std::abs(x1 - x0);
        int sx = x0 < x1 ? 1 : -1;
        int dy = -std::abs(y1 - y0);
        int sy = y0 < y1 ? 1 : -1;
        int err = dx + dy;
        while (true) {
            setPixel(x0, y0, gray);
            if (x0 == x1 && y0 == y1) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }

    // Draw infinite world-space background template clipped to dirty screen rect
    void drawTemplate(TemplateType tpl, const Camera& cam, const RectI& clip) {
        RectI r = clip.clipped(width, height);
        if (r.empty()) return;
        fillRect(r.x0, r.y0, r.x1, r.y1, 255);
        if (tpl == TemplateType::Blank) return;

        // World spacing adapts cleanly by powers of 2 when zoomed far out
        float base_step = 48.0f;
        float screen_step = base_step * cam.zoom;
        while (screen_step < 18.0f) { base_step *= 2.0f; screen_step *= 2.0f; }
        while (screen_step > 140.0f) { base_step *= 0.5f; screen_step *= 0.5f; }

        Vec2 w0 = cam.screenToWorld(static_cast<float>(r.x0), static_cast<float>(r.y0));
        Vec2 w1 = cam.screenToWorld(static_cast<float>(r.x1), static_cast<float>(r.y1));

        float start_x = std::floor(w0.x / base_step) * base_step;
        float start_y = std::floor(w0.y / base_step) * base_step;

        if (tpl == TemplateType::DotGrid || tpl == TemplateType::Isometric) {
            // Include centers outside the clip so partial pans preserve edge dots.
            const bool iso = tpl == TemplateType::Isometric;
            const float stride = iso ? base_step * .8660254f : base_step;
            const int radius = screen_step >= 36 ? 2 : 1;
            int first = int(std::floor(w0.y / stride)) - 1;
            int end = int(std::ceil(w1.y / stride)) + 1;
            for (int row = first; row <= end; ++row) {
                int y = std::lround((row * stride - cam.y) * cam.zoom);
                if (y + radius < r.y0 || y - radius >= r.y1)
                    continue;
                float offset = iso && (row & 1) ? base_step * .5f : 0.f;
                for (float wx = start_x - base_step; wx <= w1.x + base_step; wx += base_step) {
                    int x = std::lround((wx + offset - cam.x) * cam.zoom);
                    if (x + radius < r.x0 || x - radius >= r.x1)
                        continue;
                    for (int j = -radius; j <= radius; ++j) {
                        if (y + j < r.y0 || y + j >= r.y1)
                            continue;
                        int extent = radius - (radius == 2 && std::abs(j) == 2);
                        fillRect(std::max(r.x0, x - extent), y + j, std::min(r.x1, x + extent + 1), y + j + 1,
                                 105);
                    }
                }
            }
        } else if (tpl == TemplateType::SquareGrid) {
            for (float wy = start_y; wy <= w1.y + base_step; wy += base_step) {
                int sy = static_cast<int>(std::round((wy - cam.y) * cam.zoom));
                if (sy >= r.y0 && sy < r.y1) fillRect(r.x0, sy, r.x1, sy + 1, 212);
            }
            for (float wx = start_x; wx <= w1.x + base_step; wx += base_step) {
                int sx = static_cast<int>(std::round((wx - cam.x) * cam.zoom));
                if (sx >= r.x0 && sx < r.x1) fillRect(sx, r.y0, sx + 1, r.y1, 212);
            }
        } else if (tpl == TemplateType::Ruled) {
            float line_step = base_step * 1.25f;
            float sy0 = std::floor(w0.y / line_step) * line_step;
            for (float wy = sy0; wy <= w1.y + line_step; wy += line_step) {
                int sy = static_cast<int>(std::round((wy - cam.y) * cam.zoom));
                if (sy >= r.y0 && sy < r.y1) fillRect(r.x0, sy, r.x1, sy + 1, 200);
            }
        }
    }

    // Blit a dirty rect directly into a PocketBook InkView framebuffer (8bpp, 24bpp, or 32bpp)
    void blitToFramebuffer(uint8_t* fb_addr, int fb_w, int fb_h, int fb_scanline, int fb_depth,
                           const RectI& dirty) const {
        if (!fb_addr || pixels.empty()) return;
        RectI r = dirty.clipped(std::min(width, fb_w), std::min(height, fb_h));
        if (r.empty()) return;

        int bpp = fb_depth >> 3;
        int rw = r.width();
        if (bpp == 1) {
            if (rw == width && fb_scanline == width) {
                auto offset = size_t(r.y0) * width;
                std::memcpy(fb_addr + offset, pixels.data() + offset, size_t(r.height()) * width);
                return;
            }
            for (int y = r.y0; y < r.y1; ++y) {
                std::memcpy(fb_addr + y * fb_scanline + r.x0,
                            pixels.data() + static_cast<size_t>(y) * width + r.x0,
                            static_cast<size_t>(rw));
            }
        } else if (bpp == 3) {
            for (int y = r.y0; y < r.y1; ++y) {
                const uint8_t* src = pixels.data() + static_cast<size_t>(y) * width + r.x0;
                uint8_t* dst = fb_addr + y * fb_scanline + r.x0 * 3;
                for (int i = 0; i < rw; ++i) {
                    uint8_t v = src[i];
                    dst[0] = v; dst[1] = v; dst[2] = v;
                    dst += 3;
                }
            }
        } else if (bpp == 4) {
            for (int y = r.y0; y < r.y1; ++y) {
                const uint8_t* src = pixels.data() + static_cast<size_t>(y) * width + r.x0;
                uint8_t* dst = fb_addr + y * fb_scanline + r.x0 * 4;
                for (int i = 0; i < rw; ++i) {
                    uint8_t v = src[i];
                    dst[0] = v; dst[1] = v; dst[2] = v; dst[3] = 255;
                    dst += 4;
                }
            }
        }
    }
};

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
