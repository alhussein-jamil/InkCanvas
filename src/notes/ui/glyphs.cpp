#include "../notes_ui.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace inkcanvas {

// An arrow from the collapse slot to where the toolbar folds away: the tool button.
void Controls::drawArrowToBadge(Surface8& s, int cx, int cy, bool inv) {
    RectI b = badgeRect();
    float dx = float(b.x0 + b.x1) * 0.5f - float(layout.x(cx));
    float dy = float(b.y0 + b.y1) * 0.5f - float(layout.y(cy));
    float len = std::hypot(dx, dy);
    if (len < 1.0f) { dx = 0; dy = 1; len = 1; }
    dx /= len;
    dy /= len;
    auto at = [&](float along, float across) {
        return std::pair<int, int>{cx + int(std::lround(dx * along - dy * across)),
                                   cy + int(std::lround(dy * along + dx * across))};
    };
    uint8_t fg = inv ? 255 : 0;
    auto [tx, ty] = at(18, 0);
    auto [bx, by] = at(-18, 0);
    auto [lx, ly] = at(4, -14);
    auto [rx, ry] = at(4, 14);
    seg(s, bx, by, tx, ty, 2.6f, fg);
    seg(s, lx, ly, tx, ty, 2.6f, fg);
    seg(s, rx, ry, tx, ty, 2.6f, fg);
}

void Controls::drawFolderGlyph(Surface8& s, int cx, int cy, int hw, int hh, uint8_t fg, float lw) const {
    const int x0 = cx - hw, x1 = cx + hw;
    const int y0 = cy - hh, y1 = cy + hh;
    const int tabH = std::max(4, hh / 3);
    const int tabW = std::max(6, (hw * 4) / 5);
    const int slant = std::max(2, tabH / 2);
    seg(s, x0, y0, x0 + tabW, y0, lw, fg);
    seg(s, x0 + tabW, y0, x0 + tabW + slant, y0 + tabH, lw, fg);
    seg(s, x0 + tabW + slant, y0 + tabH, x1, y0 + tabH, lw, fg);
    seg(s, x1, y0 + tabH, x1, y1, lw, fg);
    seg(s, x1, y1, x0, y1, lw, fg);
    seg(s, x0, y1, x0, y0, lw, fg);
}

void Controls::drawCheckbox(Surface8& s, int cx, int cy, bool checked, uint8_t fg, uint8_t bg, int half) const {
    RectI r = layout.rect({cx - half, cy - half, cx + half, cy + half});
    int rad = layout.px(6);
    fillRoundedRect(s, r, rad, fg);
    if (!checked) {
        int border = std::max(1, layout.px(2));
        fillRoundedRect(s, r.expanded(-border), std::max(0, rad - border), bg);
    } else {
        seg(s, cx - 7, cy + 1, cx - 2, cy + 6, 2.7f, bg);
        seg(s, cx - 2, cy + 6, cx + 8, cy - 6, 2.7f, bg);
    }
}

// Procedural vector primitives for UI icons and glyphs.
void Controls::seg(Surface8& s, int x0, int y0, int x1, int y1, float rUnits, uint8_t g, bool textured) const {
    float r = std::max(1.0f, rUnits * layout.scale);
    s.drawCapsule(float(layout.x(x0)), float(layout.y(y0)), r,
                  float(layout.x(x1)), float(layout.y(y1)), r, g, false, nullptr, textured);
}

void Controls::drawBrushGlyph(Surface8& s, int cx, int cy, ToolType t, bool inv) const {
    uint8_t fg = inv ? 255 : 0;
    uint8_t bg = inv ? 0 : 255;
    uint8_t mid = inv ? 165 : 175;
    const float lw = 2.4f;
    if (t == ToolType::Fineliner) {
        stamp(s, cx, cy, art::Pen, inv);
    } else if (t == ToolType::Fountain) {
        stamp(s, cx, cy, art::Brush, inv);
    } else if (t == ToolType::Pencil) {
        // Eraser and ferrule at one end, sharpened wood and graphite at the other.
        seg(s, cx - 14, cy + 2,  cx + 10, cy - 22, lw, fg);
        seg(s, cx - 2,  cy + 14, cx + 22, cy - 10, lw, fg);
        seg(s, cx + 10, cy - 22, cx + 22, cy - 10, lw, fg);
        seg(s, cx + 4,  cy - 16, cx + 16, cy - 4,  lw, fg);
        seg(s, cx + 1,  cy - 13, cx + 13, cy - 1,  1.6f, fg);
        seg(s, cx - 8,  cy + 8,  cx + 7,  cy - 7,  1.5f, fg);
        seg(s, cx - 14, cy + 2,  cx - 22, cy + 22, lw, fg);
        seg(s, cx - 2,  cy + 14, cx - 22, cy + 22, lw, fg);
        seg(s, cx - 14, cy + 2,  cx - 2,  cy + 14, 1.6f, fg);
        seg(s, cx - 18, cy + 16, cx - 22, cy + 22, 3.0f, fg);
        seg(s, cx - 16, cy + 18, cx - 22, cy + 22, 3.0f, fg);
    } else if (t == ToolType::Marker) {
        // The broad nib and ink dash set the marker apart from the pen.
        seg(s, cx - 12, cy - 24, cx + 12, cy - 24, lw, fg);
        seg(s, cx - 12, cy - 24, cx - 12, cy + 4,  lw, fg);
        seg(s, cx + 12, cy - 24, cx + 12, cy + 4,  lw, fg);
        seg(s, cx - 12, cy + 4,  cx + 12, cy + 4,  lw, fg);
        seg(s, cx - 11, cy - 14, cx + 11, cy - 14, 1.8f, fg);
        seg(s, cx - 8,  cy + 4,  cx - 6,  cy + 13, lw, fg);
        seg(s, cx + 8,  cy + 4,  cx + 6,  cy + 13, lw, fg);
        seg(s, cx - 6,  cy + 13, cx + 6,  cy + 13, lw, fg);
        seg(s, cx - 5,  cy + 15, cx + 5,  cy + 21, 3.8f, fg);
        seg(s, cx - 5,  cy + 21, cx + 5,  cy + 15, 3.8f, fg);
        seg(s, cx - 22, cy + 26, cx + 22, cy + 26, 3.4f, fg);
    } else if (t == ToolType::Highlighter) {
        // Draw the pale highlight behind the chisel tip.
        seg(s, cx - 26, cy + 21, cx + 26, cy + 21, 6.5f, mid);
        seg(s, cx - 10, cy - 4,  cx + 12, cy - 24, lw, fg);
        seg(s, cx + 4,  cy + 10, cx + 24, cy - 10, lw, fg);
        seg(s, cx + 12, cy - 24, cx + 24, cy - 10, lw, fg);
        seg(s, cx - 10, cy - 4,  cx + 4,  cy + 10, lw, fg);
        seg(s, cx - 10, cy - 4,  cx - 21, cy + 12, lw, fg);
        seg(s, cx + 4,  cy + 10, cx - 11, cy + 20, lw, fg);
        seg(s, cx - 21, cy + 12, cx - 11, cy + 20, 3.2f, fg);
        (void)bg;
    }
}

void Controls::drawShapeGlyph(Surface8& s, int cx, int cy, ShapeKind sk, bool inv) const {
    uint8_t fg = inv ? 255 : 0;
    const float r = 2.6f;
    switch (sk) {
        case ShapeKind::Line:
            seg(s, cx - 24, cy + 20, cx + 24, cy - 20, r, fg);
            break;
        case ShapeKind::Arrow:
            seg(s, cx - 24, cy + 20, cx + 22, cy - 18, r, fg);
            seg(s, cx + 22, cy - 18, cx + 6,  cy - 18, r, fg);
            seg(s, cx + 22, cy - 18, cx + 19, cy - 2,  r, fg);
            break;
        case ShapeKind::Rect:
            seg(s, cx - 24, cy - 18, cx + 24, cy - 18, r, fg);
            seg(s, cx + 24, cy - 18, cx + 24, cy + 18, r, fg);
            seg(s, cx + 24, cy + 18, cx - 24, cy + 18, r, fg);
            seg(s, cx - 24, cy + 18, cx - 24, cy - 18, r, fg);
            break;
        case ShapeKind::Circle: {
            constexpr int kN = 28;
            for (int i = 0; i < kN; ++i) {
                float a0 = i * 6.2831853f / kN;
                float a1 = (i + 1) * 6.2831853f / kN;
                seg(s, cx + int(std::round(std::cos(a0) * 23)), cy + int(std::round(std::sin(a0) * 23)),
                       cx + int(std::round(std::cos(a1) * 23)), cy + int(std::round(std::sin(a1) * 23)), r, fg);
            }
            break;
        }
        case ShapeKind::Triangle:
            seg(s, cx, cy - 22, cx + 25, cy + 20, r, fg);
            seg(s, cx + 25, cy + 20, cx - 25, cy + 20, r, fg);
            seg(s, cx - 25, cy + 20, cx, cy - 22, r, fg);
            break;
        case ShapeKind::Axes:
            seg(s, cx - 20, cy + 20, cx - 20, cy - 22, r, fg);
            seg(s, cx - 20, cy - 22, cx - 27, cy - 12, r, fg);
            seg(s, cx - 20, cy - 22, cx - 13, cy - 12, r, fg);
            seg(s, cx - 20, cy + 20, cx + 24, cy + 20, r, fg);
            seg(s, cx + 24, cy + 20, cx + 14, cy + 13, r, fg);
            seg(s, cx + 24, cy + 20, cx + 14, cy + 27, r, fg);
            break;
    }
}

void Controls::drawEraserGlyph(Surface8& s, int cx, int cy, bool brushMode, bool inv) const {
    uint8_t fg = inv ? 255 : 0;
    if (!brushMode) {
        // Cross out a stroke for whole-stroke erase.
        seg(s, cx - 26, cy + 16, cx + 26, cy - 16, 2.4f, inv ? 180 : 140);
        seg(s, cx - 13, cy - 13, cx + 13, cy + 13, 3.0f, fg);
        seg(s, cx + 13, cy - 13, cx - 13, cy + 13, 3.0f, fg);
    } else {
        // Show the nib's footprint for brush erase.
        constexpr int kN = 24;
        for (int i = 0; i < kN; ++i) {
            float a0 = i * 6.2831853f / kN;
            float a1 = (i + 1) * 6.2831853f / kN;
            seg(s, cx + int(std::round(std::cos(a0) * 20)), cy + int(std::round(std::sin(a0) * 20)),
                   cx + int(std::round(std::cos(a1) * 20)), cy + int(std::round(std::sin(a1) * 20)), 2.5f, fg);
        }
        s.fillCircle(float(layout.x(cx)), float(layout.y(cy)), float(layout.px(6)), fg);
    }
}

} // namespace inkcanvas
