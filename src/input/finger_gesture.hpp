#pragma once

#include "../gfx/geometry.hpp"
#include "pointer.hpp"
#include <array>

namespace inkcanvas {

// InkView exposes slots but no contact area. Treat one continuous set of
// contacts as a gesture. A split or recycled slot stays rejected until lift.
class FingerGesture {
    std::array<Vec2, 10> starts{}, last{};
    unsigned active = 0;
    int64_t down = 0, joined = 0, lifting = -1;
    bool drifted = false, pinchOnly = false;
    float previousSpan = 0;
    int closingSteps = 0;
    float unit = 1;

public:
    int peak = 0;

    bool update(const std::vector<PointerSample>& frame, int count, int64_t now, int w, int h) {
        if (count < 1 || count > 3 || w <= 0 || h <= 0) return false;
        if (!peak) {
            down = now;
            unit = std::min(w, h) / 1404.f;
        }
        unsigned mask = 0;
        for (const auto& p : frame) {
            if (!validContact(p)) continue;
            if (p.x < 0 || p.y < 0 || p.x >= w || p.y >= h) return false;
            if (p.slot < 0 || size_t(p.slot) >= starts.size()) return false;
            const unsigned bit = 1u << p.slot;
            if (mask & bit) return false;
            mask |= bit;
            Vec2 pos{p.x, p.y};
            if (!(active & bit)) {
                if (lifting >= 0 || now - down > 250) return false;
                if (now - down > 110) pinchOnly = true;
                starts[p.slot] = pos;
            } else if ((pos - last[p.slot]).lengthSq() > 320*320*unit*unit && count > 1) {
                return false;
            }
            last[p.slot] = pos;
            if ((pos - starts[p.slot]).lengthSq() > 16*16*unit*unit) drifted = true;
        }
        // A rolling palm can split into separate slots, then converge.
        // Reject the whole sequence before it can become a history tap.
        if (count > 1) {
            for (size_t i = 0; i < last.size(); ++i) {
                if (!(mask & (1u << i))) continue;
                for (size_t j = 0; j < i; ++j)
                    if ((mask & (1u << j)) && (last[i] - last[j]).lengthSq() < 48*48*unit*unit)
                        return false;
            }
        }
        if (active & ~mask) {
            if (mask & ~active) return false;
            if (lifting < 0) lifting = now;
        }
        if (count > peak) {
            peak = count;
            joined = now;
            if (count > 1) {
                for (size_t i = 0; i < starts.size(); ++i) {
                    if (!(mask & (1u << i))) continue;
                    starts[i] = last[i];
                    for (size_t j = 0; j < i; ++j) {
                        if (!(mask & (1u << j))) continue;
                        const float d = (last[i] - last[j]).lengthSq() / (unit*unit);
                        if (d < 100*100) return false;
                        // Wide pairs and staggered landings can start a pinch,
                        // but must never trigger shortcuts or a two-finger pan.
                        if (d > 760*760) pinchOnly = true;
                        if (count == 2) previousSpan = std::sqrt(d);
                    }
                }
            }
        }
        active = mask;
        return true;
    }

    bool tap(int64_t now) const {
        if (pinchOnly || drifted || !peak) return false;
        if (peak == 1) return now - down <= 450;
        const auto up = lifting < 0 ? now : lifting;
        return now - down <= 260 && up - joined >= 35 && now - up <= 90;
    }

    Vec2 start(int slot) const { return starts[slot]; }

    enum class Motion { Waiting, Pan, Pinch };

    Motion motion(int a, int b, int64_t now, bool zoomLocked = false) {
        if (peak != 2 || lifting >= 0 || now - joined > (zoomLocked ? 3000 : 1000))
            return Motion::Waiting;
        const Vec2 da = (last[a] - starts[a]) / unit;
        const Vec2 db = (last[b] - starts[b]) / unit;
        const Vec2 axis = (starts[a] - starts[b]) / unit;
        const float initial = axis.length();
        const float span = (axis + da - db).length();
        const float closing = initial - span;
        if (span < previousSpan - 2) ++closingSteps;
        else if (span > previousSpan + 3) closingSteps = 0;
        previousSpan = span;

        // Measure motion along the line between fingers. A thumb usually
        // travels much less than the index finger during a pinch.
        const float inwardA = -(da.x*axis.x + da.y*axis.y) / initial;
        const float inwardB = (db.x*axis.x + db.y*axis.y) / initial;
        if (closing >= 28 && std::min(inwardA, inwardB) >= 6)
            return zoomLocked ? Motion::Pan : Motion::Pinch;
        // A planted thumb needs sustained contraction, not a single slot jump.
        if (closingSteps >= 3 && closing >= std::max(64.f, initial * 0.18f) &&
            std::min(inwardA, inwardB) >= -4 &&
            closing*closing >= 0.8f * (da - db).lengthSq())
            return zoomLocked ? Motion::Pan : Motion::Pinch;

        const float small = std::min(da.lengthSq(), db.lengthSq());
        const float large = std::max(da.lengthSq(), db.lengthSq());
        if (small < 14*14 || small * 16 < large) return Motion::Waiting;
        if (closing <= -42 && inwardA < 0 && inwardB < 0)
            return zoomLocked ? Motion::Pan : Motion::Pinch;
        if (zoomLocked && (da + db).lengthSq() >= 40*40)
            return Motion::Pan;
        const float dot = da.x*db.x + da.y*db.y;
        if (!pinchOnly && now - joined <= 650 && dot > 0 &&
            dot*dot >= 0.5f*small*large && (da + db).lengthSq() >= 48*48)
            return Motion::Pan;
        return Motion::Waiting;
    }
};

} // namespace inkcanvas
