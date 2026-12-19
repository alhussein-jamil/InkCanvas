#pragma once

#include "../gfx/surface.hpp"

#include <span>
#include <vector>

namespace inkcanvas {

// DU can drive black and white pixels. Keep exact shades in the canvas and
// approximate them only in the reader's framebuffer until writing pauses.
class InkPreview {
    std::vector<RectI> pending;
    int64_t settleAt = 0;

    void remember(RectI r) {
        if (r.empty()) return;
        // Pencil grain leaves small gaps. Coalesce nearby runs and bound
        // the number of panel submissions even during continuous writing.
        constexpr int gap = 8;
        constexpr size_t limit = 16;
        size_t closest = 0;
        int64_t best = INT64_MAX;
        for (size_t i = pending.size(); i-- > 0;) {
            auto& old = pending[i];
            int dx = std::max({0, r.x0 - old.x1, old.x0 - r.x1});
            int dy = std::max({0, r.y0 - old.y1, old.y0 - r.y1});
            if (dx <= gap && dy <= gap) {
                old.include(r);
                // Keep the most recently written region first for idle repair.
                if (i + 1 != pending.size()) std::swap(old, pending.back());
                return;
            }
            int64_t cost = int64_t(dx) * dx + int64_t(dy) * dy;
            if (cost < best) {
                best = cost;
                closest = i;
            }
        }
        if (pending.size() < limit) pending.push_back(r);
        else pending[closest].include(r);
    }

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
            int x = clip.x0;
            while (x < clip.x1) {
                while (x < clip.x1 && src[x] == dst[x]) ++x;
                const int start = x;
                for (; x < clip.x1 && src[x] != dst[x]; ++x) {
                    const auto target = monochrome(x, y, src[x]);
                    if (target == dst[x] || (target == 255 && src[x] < dst[x])) continue;
                    dst[x] = target;
                    changed.include(x, y);
                }
                // Include solid black and deferred gray even if DU misses a transition.
                if (start < x) remember({start, y, x, y + 1});
            }
        }
        return changed;
    }

    void track(RectI r, int64_t now) {
        remember(r);
        postpone(now);
    }

    void postpone(int64_t now) { settleAt = now + 180; }

    void coveredBy(RectI r) {
        pending.erase(std::remove_if(pending.begin(), pending.end(), [&](RectI p) {
            return r.x0 <= p.x0 && r.y0 <= p.y0 && r.x1 >= p.x1 && r.y1 >= p.y1;
        }), pending.end());
    }

    std::span<const RectI> due(int64_t now) const {
        if (now < settleAt) return {};
        return pending;
    }
};

} // namespace inkcanvas
