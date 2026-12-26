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
        constexpr size_t limit = 48;
        size_t closest = 0;
        int64_t best = INT64_MAX;
        const int64_t newArea = int64_t(r.width()) * r.height();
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
            RectI merged = old;
            merged.include(r);
            int64_t wasted = int64_t(merged.width()) * merged.height()
                           - int64_t(old.width()) * old.height() - newArea;
            if (wasted < best) {
                best = wasted;
                closest = i;
            }
        }
        if (pending.size() < limit) {
            pending.push_back(r);
            return;
        }
        // When at capacity, merge whichever pair (existing-existing or existing-new)
        // wastes the least area so a distant rect (e.g. the corner badge) stays isolated.
        size_t bestA = closest, bestB = pending.size();
        for (size_t i = 0; i < pending.size(); ++i) {
            const int64_t areaI = int64_t(pending[i].width()) * pending[i].height();
            for (size_t j = i + 1; j < pending.size(); ++j) {
                RectI merged = pending[i];
                merged.include(pending[j]);
                const int64_t areaJ = int64_t(pending[j].width()) * pending[j].height();
                const int64_t wasted = int64_t(merged.width()) * merged.height() - areaI - areaJ;
                if (wasted < best) {
                    best = wasted;
                    bestA = i;
                    bestB = j;
                }
            }
        }
        if (bestB == pending.size()) {
            pending[bestA].include(r);
        } else {
            pending[bestA].include(pending[bestB]);
            pending[bestB] = r;
        }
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
    static constexpr int64_t kSettleDelayMs = 550;

    // Speculation lives only in the display buffer. The next sample or
    // pen lift restores the real pixels, including any underlying strokes.
    static RectI drawLead(const Surface8& surface, uint8_t* fb, int stride, PenLead lead) {
        RectI dirty;
        if (!(lead.radius > 0 && lead.radius <= 8)) return dirty;
        Vec2 v = lead.to - lead.from;
        if (!(v.lengthSq() > 0 && v.lengthSq() <= 65)) return dirty;
        int steps = int(std::ceil(v.length()));
        for (int i = 1; i <= steps; ++i) {
            auto p = lead.from + v * (float(i) / steps);
            int r = int(std::ceil(lead.radius));
            for (int y = std::max(0, int(p.y) - r); y <= std::min(surface.height - 1, int(p.y) + r); ++y)
                for (int x = std::max(0, int(p.x) - r); x <= std::min(surface.width - 1, int(p.x) + r); ++x)
                    if ((p - Vec2{float(x), float(y)}).lengthSq() <= lead.radius * lead.radius) {
                        fb[size_t(y) * stride + x] = 0;
                        dirty.include(x, y);
                    }
        }
        return dirty;
    }

    // Removing a control must not dither unchanged paper, photos or
    // existing grayscale ink throughout the control's bounding rectangle.
    static RectI restore(const Surface8& surface, uint8_t* fb, int stride, RectI clip) {
        RectI changed;
        clip = clip.clipped(surface.width, surface.height);
        for (int y = clip.y0; y < clip.y1; ++y) {
            auto* dst = fb + size_t(y) * stride;
            const auto* src = surface.pixels.data() + size_t(y) * surface.width;
            for (int x = clip.x0; x < clip.x1; ++x) {
                if (dst[x] == src[x]) continue;
                auto target = monochrome(x, y, src[x]);
                if (dst[x] == target) continue;
                dst[x] = target;
                changed.include(x, y);
            }
        }
        return changed;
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
                int approxStart = -1;
                int approxEnd = -1;
                for (; x < clip.x1 && src[x] != dst[x]; ++x) {
                    const auto target = monochrome(x, y, src[x]);
                    if (target != dst[x] && !(target == 255 && src[x] < dst[x])) {
                        dst[x] = target;
                        changed.include(x, y);
                    }
                    // Queue only genuinely approximated/dithered gray pixels for
                    // idle grayscale settle; exact solid black/white pixels are
                    // handled by the 1 s quiet full-page 4-slot sync.
                    if (dst[x] != src[x]) {
                        if (approxStart < 0) approxStart = x;
                        approxEnd = x + 1;
                    }
                }
                if (approxStart >= 0) remember({approxStart, y, approxEnd, y + 1});
            }
        }
        return changed;
    }

    void track(RectI r, int64_t now) {
        remember(r);
        postpone(now);
    }

    void postpone(int64_t now) { settleAt = now + kSettleDelayMs; }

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
