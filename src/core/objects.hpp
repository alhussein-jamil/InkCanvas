#pragma once

#include "art.hpp"
#include "rasterizer.hpp"
#include <memory>
#include <string>

namespace inkcanvas {

// Payloads are immutable and shared across moves, resizes and undo history.
struct BoardItem {
    Vec2 origin{};
    float scale = 1;
    std::string text;
    std::shared_ptr<const Surface8> bitmap;

    RectF bounds() const {
        if (!bitmap) return {};
        return {origin.x, origin.y, origin.x + bitmap->width * scale, origin.y + bitmap->height * scale};
    }

    RectI screen(const Camera& cam) const {
        auto a = cam.worldToScreen(origin.x, origin.y);
        float k = cam.zoom * scale;
        int x = std::lround(a.x), y = std::lround(a.y);
        return {x, y, x + std::max(1, int(std::lround(bitmap->width*k))),
                      y + std::max(1, int(std::lround(bitmap->height*k)))};
    }

    void draw(Surface8& dst, const Camera& cam, RectI clip) const {
        auto box = screen(cam);
        int x0 = std::max(box.x0, clip.x0), x1 = std::min(box.x1, clip.x1);
        int y0 = std::max(box.y0, clip.y0), y1 = std::min(box.y1, clip.y1);
        if (x1 <= x0 || y1 <= y0) return;
        // Fixed-point sampling keeps division out of the per-pixel loop.
        int64_t step = (int64_t(bitmap->width) << 24) / box.width();
        for (int y = y0; y < y1; ++y) {
            int sy = int(int64_t(y - box.y0) * bitmap->height / box.height());
            auto src = bitmap->pixels.data() + sy * bitmap->width;
            auto row = dst.pixels.data() + y * dst.width;
            if (text.empty() && box.width() == bitmap->width) {
                std::memcpy(row + x0, src + (x0 - box.x0), x1 - x0);
                continue;
            }
            int64_t u = (x0 - box.x0) * step;
            if (text.empty()) {
                for (int x = x0; x < x1; ++x, u += step) row[x] = src[u >> 24];
            } else {
                for (int x = x0; x < x1; ++x, u += step)
                    row[x] = std::min(row[x], src[u >> 24]);
            }
        }
    }
};

// The same baked font renders in the editor, on the reader and in exports.
inline std::shared_ptr<const Surface8> labelBitmap(const std::string& value) {
    if (value.empty() || value.size() > 512) return {};
    std::vector<int> glyphs;
    int width = 0;
    for (size_t i = 0; i < value.size();) {
        unsigned char c = value[i++];
        char32_t cp = c;
        if (c >= 128) {
            if (c < 194 || c >= 240) return {};
            int count = c < 224 ? 1 : 2;
            cp = c & (count == 1 ? 31 : 15);
            for (int j = 0; j < count; ++j) {
                if (i == value.size() || (value[i] & 192) != 128) return {};
                cp = (cp << 6) | (value[i++] & 63);
            }
            if (count == 2 && cp < 2048) return {};
        }
        int g = int(cp) - 32;
        if (cp < 32 || cp > 126) {
            auto end = std::end(art::extra) - 1;
            auto found = std::find(std::begin(art::extra), end, cp);
            if (found == end) return {};
            g = 95 + int(found - art::extra);
        }
        glyphs.push_back(g);
        width += art::advance[g];
        if (glyphs.size() > 120 || width > 4096) return {};
    }
    auto img = std::make_shared<Surface8>();
    img->resize(width + 4, 38);
    int left = 2;
    for (int g : glyphs) {
        auto mask = art::masks + art::Count * 48 * 48 + g * 32 * 38;
        for (int y = 0; y < 38; ++y)
            for (int x = 0; x < 32 && x + left < img->width; ++x) {
                auto& p = img->pixels[y * img->width + left + x];
                p = std::min(p, uint8_t(255 - mask[y * 32 + x]));
            }
        left += art::advance[g];
    }
    return img;
}

std::shared_ptr<const Surface8> importImage(const std::string& path);
} // namespace inkcanvas
