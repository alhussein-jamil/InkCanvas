#pragma once

#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace inkcanvas {

enum class TemplateType : uint8_t {
    Blank = 0,
    DotGrid = 1,
    SquareGrid = 2,
    Ruled = 3,
    Isometric = 4,
};

enum class RefreshKind : uint8_t {
    None = 0,
    Handwrite = 1, // PartialUpdateHandwrite / DynamicUpdateA2 (lowest latency)
    Fast = 2,      // DynamicUpdateA2 / DynamicUpdateBW (pan/zoom/UI)
    Partial = 3,   // PartialUpdate after fast refreshes
    Full = 4,      // FullUpdate to clear ghosting
};

enum class HandwriteMode : uint8_t { Direct, Ink, Restore };

struct PenLead {
    Vec2 from, to;
    float radius = 0;
};

struct RefreshRequest {
    RefreshKind kind = RefreshKind::None;
    RectI rect;
    HandwriteMode handwrite = HandwriteMode::Direct;

    PenLead lead{};

    void merge(RefreshKind k, const RectI& r) {
        if (k == RefreshKind::None || r.empty()) return;
        if (static_cast<uint8_t>(k) > static_cast<uint8_t>(kind)) kind = k;
        rect.include(r);
    }

    void clear() {
        lead = {};
        kind = RefreshKind::None;
        rect = RectI{};
        handwrite = HandwriteMode::Direct;
    }
};

// A scrolling surface keeps a contiguous viewport inside a larger allocation.
// Framebuffer copies, exports and comparisons see only the visible bytes.
class PixelBuffer {
    std::vector<uint8_t> storage;
    size_t offset = 0, padding = 0;

public:
    void reset(size_t count, size_t margin) {
        storage.assign(count + 2 * margin, 255);
        offset = padding = margin;
    }
    size_t size() const { return storage.empty() ? 0 : storage.size() - 2 * padding; }
    bool empty() const { return storage.empty(); }
    auto begin() { return storage.begin() + (empty() ? 0 : offset); }
    auto begin() const { return storage.begin() + (empty() ? 0 : offset); }
    auto end() { return begin() + size(); }
    auto end() const { return begin() + size(); }
    uint8_t* data() { return empty() ? nullptr : storage.data() + offset; }
    const uint8_t* data() const { return empty() ? nullptr : storage.data() + offset; }
    uint8_t& operator[](size_t i) { return storage[offset + i]; }
    uint8_t operator[](size_t i) const { return storage[offset + i]; }
    bool operator==(const PixelBuffer& other) const {
        return size() == other.size() && std::equal(begin(), end(), other.begin());
    }

    PixelBuffer() = default;
    PixelBuffer(const PixelBuffer& other) { *this = other; }
    PixelBuffer& operator=(const PixelBuffer& other) {
        if (this != &other) {
            storage.assign(other.begin(), other.end());
            offset = padding = 0;
        }
        return *this;
    }
    PixelBuffer(PixelBuffer&&) noexcept = default;
    PixelBuffer& operator=(PixelBuffer&&) noexcept = default;

    // The caller replaces the exposed rows and the wrapped ends of each row.
    void shift(ptrdiff_t displacement) {
        if (!displacement || empty()) return;
        const auto next = ptrdiff_t(offset) - displacement;
        if (next >= 0 && size_t(next) <= 2 * padding) {
            offset = size_t(next);
            return;
        }
        const size_t distance = size_t(std::abs(displacement));
        if (distance >= size()) return;
        auto* src = data() + (displacement < 0 ? distance : 0);
        offset = padding;
        auto* dst = data() + (displacement > 0 ? distance : 0);
        std::memmove(dst, src, size() - distance);
    }
};

// 8-bit grayscale (0 is black, 255 is white), with blits to 8-, 24- or 32-bit framebuffers.
class Surface8 {
public:
    int width = 0;
    int height = 0;
    PixelBuffer pixels;

    void resize(int w, int h, bool scrolling = false) {
        if (w == width && h == height && !pixels.empty()) return;
        width = std::max(1, w);
        height = std::max(1, h);
        size_t count = size_t(width) * height;
        pixels.reset(count, scrolling ? std::min<size_t>(count / 5, 512 * 1024) : 0);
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

    static inline void darkenSpan(uint8_t* dst, int count, uint8_t gray) {
        int i = 0;
#if defined(__ARM_NEON)
        uint8x16_t vgray = vdupq_n_u8(gray);
        for (; i + 16 <= count; i += 16) {
            uint8x16_t vdst = vld1q_u8(dst + i);
            vst1q_u8(dst + i, vminq_u8(vdst, vgray));
        }
#endif
        for (; i < count; ++i) {
            dst[i] = std::min(dst[i], gray);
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
            float h2 = r2 - dy * dy;
            if (h2 < 0) continue;
            float h = std::sqrt(h2);
            fillSpan(y, cx - h, cx + h, ix0, ix1 + 1, gray, multiply);
        }
    }

    // Fill pixels whose centers lie in [lo, hi] on row y, limited to [minX, maxX).
    void fillSpan(int y, float lo, float hi, int minX, int maxX, uint8_t gray, bool multiply) {
        if (!(lo <= hi)) return;
        // Both bounds are clamped to >= -1 first, so truncation plus one step replaces ceil/floor calls.
        float l = std::clamp(lo - 0.5f, -1.0f, float(width)), h = std::clamp(hi - 0.5f, -1.0f, float(width));
        int li = static_cast<int>(l), hi_i = static_cast<int>(h);
        int xs = std::max(minX, li + (static_cast<float>(li) < l));
        int xe = std::min(maxX, hi_i - (static_cast<float>(hi_i) > h) + 1);
        if (xe <= xs) return;
        uint8_t* row = pixels.data() + static_cast<size_t>(y) * width;
        if (multiply) darkenSpan(row + xs, xe - xs, gray);
        else std::memset(row + xs, gray, static_cast<size_t>(xe - xs));
    }

    // Draw a tapered capsule and return its dirty screen rectangle.
    // Pencil grain is deterministic so it doesn't change on redraw.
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
        if (dr == 0 && !textured) {
            // A stadium is convex, so each row is one span: union of both end discs and the band
            // |cross| <= r*len limited to the projection 0 <= t <= 1. Cost is per row, not per pixel.
            const float rr = r0 * r0, rl = r0 * std::sqrt(len2);
            const float ivy = vy != 0 ? 1.0f / vy : 0, ivx = vx != 0 ? 1.0f / vx : 0;
            for (int y = by0; y < by1; ++y) {
                float py = static_cast<float>(y) + 0.5f;
                float lo = INFINITY, hi = -INFINITY;
                float d0 = py - y0;
                if (std::abs(d0) <= r0) {
                    float h = std::sqrt(rr - d0 * d0);
                    lo = x0 - h;
                    hi = x0 + h;
                }
                float d1 = py - y1;
                if (std::abs(d1) <= r0) {
                    float h = std::sqrt(rr - d1 * d1);
                    lo = std::min(lo, x1 - h);
                    hi = std::max(hi, x1 + h);
                }
                float blo = -INFINITY, bhi = INFINITY;
                if (vy != 0) {
                    float a = (d0 * vx - rl) * ivy, b = (d0 * vx + rl) * ivy;
                    blo = std::min(a, b);
                    bhi = std::max(a, b);
                } else if (std::abs(d0) > r0) {
                    blo = INFINITY;
                }
                if (vx != 0) {
                    float a = -d0 * vy * ivx, b = (len2 - d0 * vy) * ivx;
                    blo = std::max(blo, std::min(a, b));
                    bhi = std::min(bhi, std::max(a, b));
                } else if (d0 * vy < 0 || d0 * vy > len2) {
                    blo = INFINITY;
                }
                if (blo <= bhi) {
                    lo = std::min(lo, x0 + blo);
                    hi = std::max(hi, x0 + bhi);
                }
                fillSpan(y, lo, hi, bx0, bx1, gray, multiply);
            }
            return {bx0, by0, bx1, by1};
        }
        bool narrow = std::abs(vy) > 4 && bx1 - bx0 > 16;
        float slope = narrow ? vx / vy : 0;
        float extent = narrow ? max_r * std::sqrt(1 + slope * slope) + 1 : 0;
        const float const_r2 = r0 * r0;
        const float const_inv_r2 = (r0 > 0.5f) ? (1.0f / const_r2) : 0.0f;

        for (int y = by0; y < by1; ++y) {
            float py = static_cast<float>(y) + 0.5f - y0;
            uint8_t* row = pixels.data() + static_cast<size_t>(y) * width;
            int left = bx0, right = bx1;
            if (narrow) {
                float center = x0 + py * slope;
                left = int(std::clamp(center - extent, float(bx0), float(bx1)));
                right = int(std::clamp(center + extent, float(bx0 - 1), float(bx1 - 1))) + 1;
            }
            if (!textured) {
                auto covers = [&](int x) {
                    float px = static_cast<float>(x) + 0.5f - x0;
                    float t = std::clamp((px * vx + py * vy) * inv_len2, 0.0f, 1.0f);
                    float dx = px - vx * t;
                    float dy = py - vy * t;
                    float r = r0 + dr * t;
                    return dx * dx + dy * dy <= r * r;
                };
                // A tapered capsule is convex: trim both ends, then fill one span.
                while (left < right && !covers(left)) ++left;
                while (right > left && !covers(right - 1)) --right;
                if (right <= left) continue;
                if (multiply) darkenSpan(row + left, right - left, gray);
                else std::memset(row + left, gray, right - left);
                continue;
            }
            const uint32_t yHash = static_cast<uint32_t>(y) * 668265263u;
            const float py_vy = py * vy;
            for (int x = left; x < right; ++x) {
                float px = static_cast<float>(x) + 0.5f - x0;
                float t = std::clamp((px * vx + py_vy) * inv_len2, 0.0f, 1.0f);
                float dx = px - vx * t;
                float dy = py - vy * t;
                float d2 = dx * dx + dy * dy;
                float r2 = dr == 0 ? const_r2 : (r0 + dr * t) * (r0 + dr * t);
                if (d2 <= r2) {
                    uint32_t hash = (static_cast<uint32_t>(x) * 374761393u) ^ yHash;
                    hash = (hash ^ (hash >> 13)) * 1274126177u;
                    uint32_t grain = (hash >> 24) & 255u;
                    float edge = dr == 0 ? (d2 * const_inv_r2) : (r2 > 0.25f ? d2 / r2 : 0.0f);
                    uint32_t thresh = static_cast<uint32_t>(215.0f - edge * 135.0f);
                    if (grain < thresh) {
                        uint8_t shade = static_cast<uint8_t>(std::min<int>(255, int(gray) + 45 + int(grain & 31u)));
                        if (shade < row[x]) row[x] = shade;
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

    // Anchor the paper pattern to the canvas, then clip to the dirty screen rectangle.
    void drawTemplate(TemplateType tpl, const Camera& cam, const RectI& clip) {
        RectI r = clip.clipped(width, height);
        if (r.empty()) return;
        fillRect(r.x0, r.y0, r.x1, r.y1, 255);
        if (tpl == TemplateType::Blank) return;

        float base_step = 48.0f;
        float screen_step = base_step * cam.zoom;
        while (screen_step < 18.0f) { base_step *= 2.0f; screen_step *= 2.0f; }
        while (screen_step > 140.0f) { base_step *= 0.5f; screen_step *= 0.5f; }

        Vec2 w0 = cam.screenToWorld(static_cast<float>(r.x0), static_cast<float>(r.y0));
        Vec2 w1 = cam.screenToWorld(static_cast<float>(r.x1), static_cast<float>(r.y1));

        float start_x = std::floor(w0.x / base_step) * base_step;
        float start_y = std::floor(w0.y / base_step) * base_step;

        if (tpl == TemplateType::DotGrid || tpl == TemplateType::Isometric) {
            const bool iso = tpl == TemplateType::Isometric;
            const float stride = iso ? base_step * .8660254f : base_step;
            const float stepPx = base_step * cam.zoom;
            const int radius = screen_step >= 36 ? 2 : 1;
            int first = int(std::floor(w0.y / stride)) - 1;
            int end = int(std::ceil(w1.y / stride)) + 1;
            const float xStartWorld = start_x - base_step;
            const float xEndWorld = w1.x + base_step;
            const int dotCount = std::max(0, int(std::floor((xEndWorld - xStartWorld) / base_step)) + 1);
            for (int row = first; row <= end; ++row) {
                int y = std::lround((row * stride - cam.y) * cam.zoom);
                if (y + radius < r.y0 || y - radius >= r.y1) continue;
                float offset = iso && (row & 1) ? base_step * .5f : 0.f;
                const float sx0 = (xStartWorld + offset - cam.x) * cam.zoom;
                const bool interiorY = y >= r.y0 + radius && y + radius < r.y1;
                for (int colIdx = 0; colIdx < dotCount; ++colIdx) {
                    const float sx = sx0 + colIdx * stepPx;
                    int x = std::lround(sx);
                    if (x + radius < r.x0 || x - radius >= r.x1) continue;
                    const bool interior = interiorY && x >= r.x0 + radius && x + radius < r.x1;
                    if (interior && radius == 1) {
                        uint8_t* p0 = pixels.data() + static_cast<size_t>(y - 1) * width + (x - 1);
                        std::memset(p0, 105, 3);
                        std::memset(p0 + width, 105, 3);
                        std::memset(p0 + 2 * static_cast<size_t>(width), 105, 3);
                    } else if (interior && radius == 2) {
                        uint8_t* p0 = pixels.data() + static_cast<size_t>(y - 2) * width + (x - 2);
                        std::memset(p0 + 1, 105, 3);
                        std::memset(p0 + width, 105, 5);
                        std::memset(p0 + 2 * static_cast<size_t>(width), 105, 5);
                        std::memset(p0 + 3 * static_cast<size_t>(width), 105, 5);
                        std::memset(p0 + 4 * static_cast<size_t>(width) + 1, 105, 3);
                    } else {
                        for (int j = -radius; j <= radius; ++j) {
                            if (y + j < r.y0 || y + j >= r.y1) continue;
                            int extent = radius - (radius == 2 && std::abs(j) == 2);
                            fillRect(std::max(r.x0, x - extent), y + j, std::min(r.x1, x + extent + 1), y + j + 1, 105);
                        }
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
                if (sx >= r.x0 && sx < r.x1) {
                    uint8_t* col = pixels.data() + static_cast<size_t>(r.y0) * width + sx;
                    for (int y = r.y0; y < r.y1; ++y, col += width) *col = 212;
                }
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

    // Large UI requests often contain only a small changed panel. Compare
    // complete rows first and trim unchanged margins in cache-sized blocks.
    RectI changedBounds(const uint8_t* fb, int stride, RectI clip) const {
        clip = clip.clipped(width, height);
        if (!fb || stride < width || clip.empty()) return clip;
        RectI result;
        constexpr int block = 64;
        constexpr int fineBlock = 16;
        const size_t span = size_t(clip.width());
        int y0 = clip.y0;
        while (y0 < clip.y1 &&
               !std::memcmp(pixels.data() + size_t(y0) * width + clip.x0,
                            fb + size_t(y0) * stride + clip.x0, span)) {
            ++y0;
        }
        if (y0 >= clip.y1) return result;
        int y1 = clip.y1;
        while (y1 > y0 + 1 &&
               !std::memcmp(pixels.data() + size_t(y1 - 1) * width + clip.x0,
                            fb + size_t(y1 - 1) * stride + clip.x0, span)) {
            --y1;
        }
        for (int y = y0; y < y1; ++y) {
            const auto* src = pixels.data() + size_t(y) * width;
            const auto* dst = fb + size_t(y) * stride;
            int left = clip.x0, right = clip.x1;
            if (y != y0 && y != y1 - 1 && !std::memcmp(src + left, dst + left, size_t(right - left)))
                continue;
            while (right - left > block && !std::memcmp(src + left, dst + left, block)) left += block;
            while (right - left > block && !std::memcmp(src + right - block, dst + right - block, block)) right -= block;
            while (right - left > fineBlock && !std::memcmp(src + left, dst + left, fineBlock)) left += fineBlock;
            while (right - left > fineBlock && !std::memcmp(src + right - fineBlock, dst + right - fineBlock, fineBlock)) right -= fineBlock;
            result.include({left, y, right, y + 1});
        }
        return result;
    }

    // Copy only the dirty rectangle to InkView's framebuffer.
    void blitToFramebuffer(uint8_t* fb_addr, int fb_w, int fb_h, int fb_scanline, int fb_depth,
                           const RectI& dirty) const {
        if (!fb_addr || pixels.empty()) return;
        RectI r = dirty.clipped(std::min(width, fb_w), std::min(height, fb_h));
        if (r.empty()) return;

        if (fb_depth != 8 && fb_depth != 24 && fb_depth != 32) return;
        int bpp = fb_depth >> 3;
        if (fb_scanline < int64_t(fb_w) * bpp) return;
        int rw = r.width();
        if (bpp == 1) {
            if (rw == width && fb_scanline == width) {
                auto offset = size_t(r.y0) * width;
                std::memcpy(fb_addr + offset, pixels.data() + offset, size_t(r.height()) * width);
                return;
            }
            for (int y = r.y0; y < r.y1; ++y) {
                std::memcpy(fb_addr + size_t(y) * fb_scanline + r.x0,
                            pixels.data() + static_cast<size_t>(y) * width + r.x0,
                            static_cast<size_t>(rw));
            }
        } else if (bpp == 3) {
            for (int y = r.y0; y < r.y1; ++y) {
                const uint8_t* src = pixels.data() + static_cast<size_t>(y) * width + r.x0;
                uint8_t* dst = fb_addr + size_t(y) * fb_scanline + r.x0 * 3;
                for (int i = 0; i < rw; ++i) {
                    uint8_t v = src[i];
                    dst[0] = v; dst[1] = v; dst[2] = v;
                    dst += 3;
                }
            }
        } else if (bpp == 4) {
            for (int y = r.y0; y < r.y1; ++y) {
                const uint8_t* src = pixels.data() + static_cast<size_t>(y) * width + r.x0;
                uint8_t* dst = fb_addr + size_t(y) * fb_scanline + r.x0 * 4;
                for (int i = 0; i < rw; ++i) {
                    uint8_t v = src[i];
                    dst[0] = v; dst[1] = v; dst[2] = v; dst[3] = 255;
                    dst += 4;
                }
            }
        }
    }
};

} // namespace inkcanvas
