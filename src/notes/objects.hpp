#pragma once

#include "../ui/art.hpp"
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
        const int bw = bitmap->width;
        const int bh = bitmap->height;
        const int boxW = box.width();
        const int boxH = box.height();
        const bool opaque = text.empty();

        // Fast 1:1 path: direct row memcpy when unscaled
        if (opaque && boxW == bw && boxH == bh) {
            const int dx = x0 - box.x0;
            const size_t span = static_cast<size_t>(x1 - x0);
            for (int y = y0; y < y1; ++y) {
                const uint8_t* src = bitmap->pixels.data() + static_cast<size_t>(y - box.y0) * bw + dx;
                uint8_t* row = dst.pixels.data() + static_cast<size_t>(y) * dst.width + x0;
                std::memcpy(row, src, span);
            }
            return;
        }

        // Pure 32-bit 16.16 fixed-point sampling: zero divisions in both Y and X loops on ARMv7
        const uint32_t stepX = (static_cast<uint32_t>(bw) << 16) / static_cast<uint32_t>(boxW);
        const uint32_t stepY = (static_cast<uint32_t>(bh) << 16) / static_cast<uint32_t>(boxH);
        uint32_t v = static_cast<uint32_t>(y0 - box.y0) * stepY;
        const uint32_t uStart = static_cast<uint32_t>(x0 - box.x0) * stepX;

        for (int y = y0; y < y1; ++y, v += stepY) {
            int sy = std::min(bh - 1, static_cast<int>(v >> 16));
            const uint8_t* src = bitmap->pixels.data() + static_cast<size_t>(sy) * bw;
            uint8_t* row = dst.pixels.data() + static_cast<size_t>(y) * dst.width;
            if (opaque && boxW == bw) {
                std::memcpy(row + x0, src + (x0 - box.x0), static_cast<size_t>(x1 - x0));
                continue;
            }
            uint32_t u = uStart;
            if (opaque) {
                for (int x = x0; x < x1; ++x, u += stepX) row[x] = src[u >> 16];
            } else {
                for (int x = x0; x < x1; ++x, u += stepX)
                    row[x] = std::min(row[x], src[u >> 16]);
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

// Crisp framed sticky-note card rendered with the same baked font (no external dependencies)
inline std::shared_ptr<const Surface8> stickyNoteBitmap(const std::string& value) {
    auto inner = labelBitmap(value);
    if (!inner) return {};
    int padX = 28, padTop = 30, padBot = 24;
    int w = std::max(220, inner->width + padX * 2);
    int h = std::max(110, inner->height + padTop + padBot);
    auto card = std::make_shared<Surface8>();
    card->resize(w, h);
    card->fillRect(0, 0, w, h, 244);               // Soft paper tint
    card->fillRect(0, 0, w, 16, 215);              // Subtle top header strip
    card->strokeRect(0, 0, w, h, 3, 20);           // Crisp border
    card->fillRect(w - 18, h - 18, w - 3, h - 3, 220); // Folded corner accent
    int ox = (w - inner->width) / 2;
    int oy = padTop + (h - padTop - padBot - inner->height) / 2;
    for (int y = 0; y < inner->height; ++y) {
        const uint8_t* src = inner->pixels.data() + size_t(y) * inner->width;
        uint8_t* dst = card->pixels.data() + size_t(oy + y) * w + ox;
        for (int x = 0; x < inner->width; ++x) {
            if (src[x] < dst[x]) dst[x] = src[x];
        }
    }
    return card;
}

std::shared_ptr<const Surface8> importImage(const std::string& path);
} // namespace inkcanvas
