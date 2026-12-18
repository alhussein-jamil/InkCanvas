#pragma once

#include "../gfx/surface.hpp"

namespace inkcanvas {

// DU can drive black and white pixels. Keep exact shades in the canvas and
// approximate them only in the reader's framebuffer until writing pauses.
class InkPreview {
    RectI pending;
    int64_t settleAt = 0;

    static uint8_t monochrome(int x, int y, uint8_t shade) {
        // A fixed threshold per pixel keeps grain stable.
        constexpr uint8_t bayer[4][4] = {
            {  8, 136,  40, 168}, {200,  72, 232, 104},
            { 56, 184,  24, 152}, {248, 120, 216,  88}
        };
        return shade < bayer[y & 3][x & 3] ? 0 : 255;
    }

public:
    // A dismissed control can expose any shade, including pixels lighter
    // than its icons. DU needs a binary target for the entire old control.
    static void restore(const Surface8& surface, uint8_t* fb, int stride, RectI clip) {
        clip = clip.clipped(surface.width, surface.height);
        for (int y = clip.y0; y < clip.y1; ++y) {
            auto* dst = fb + size_t(y) * stride;
            const auto* src = surface.pixels.data() + size_t(y) * surface.width;
            for (int x = clip.x0; x < clip.x1; ++x)
                dst[x] = monochrome(x, y, src[x]);
        }
    }

    RectI paint(const Surface8& surface, uint8_t* fb, int stride, RectI clip) {
        RectI changed;
        clip = clip.clipped(surface.width, surface.height);
        for (int y = clip.y0; y < clip.y1; ++y) {
            auto* dst = fb + size_t(y) * stride;
            const auto* src = surface.pixels.data() + size_t(y) * surface.width;
            int left = clip.x1, right = clip.x0;
            for (int x = clip.x0; x < clip.x1; ++x) {
                if (src[x] == dst[x]) continue;
                uint8_t target = monochrome(x, y, src[x]);
                // Preserve settled gray during the binary preview.
                if (target == dst[x] || (target == 255 && src[x] < dst[x])) {
                    pending.include(x, y);
                    continue;
                }
                dst[x] = target;
                left = std::min(left, x);
                right = x+1;
            }
            if (left < right) changed.include({left, y, right, y+1});
        }
        // DU may miss a transition even when framebuffer bytes are correct.
        // Include solid black strokes in the final panel update too.
        pending.include(changed);
        return changed;
    }

    void postpone(int64_t now) { settleAt = now + 180; }

    void coveredBy(RectI r) {
        if (r.x0 <= pending.x0 && r.y0 <= pending.y0 &&
            r.x1 >= pending.x1 && r.y1 >= pending.y1) pending = {};
    }

    RectI takeDue(int64_t now) {
        if (now < settleAt) return {};
        RectI result = pending;
        pending = {};
        return result;
    }
};

} // namespace inkcanvas
