#pragma once

#include "../../gfx/geometry.hpp"
#include "../../gfx/surface.hpp"

namespace inkcanvas {

// Keep the first dot separate. A floating panel and side column can be
// far apart, so clearing either should leave the canvas between them alone.
struct DeferredRepaint {
    RectI rect;
    bool shown = false;

    void include(RectI r) {
        if (r.empty()) return;
        rect.include(r);
        shown = false;
    }

    RefreshRequest take(bool idle) {
        if (rect.empty()) return {};
        if (idle) {
            RefreshRequest result{RefreshKind::Partial, rect};
            rect = {};
            return result;
        }
        if (shown) return {};
        shown = true;
        return {RefreshKind::Handwrite, rect, HandwriteMode::Restore};
    }
};

} // namespace inkcanvas
