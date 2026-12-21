#pragma once

#include "../gfx/surface.hpp"
#include "art.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace inkcanvas {

// Ask the platform to draw labels with glyphs outside the ASCII atlas.
struct NativeLabel {
    RectI rect;
    std::string title;
    bool selected = false;
};

// Scale the shared UI. A layout maps virtual units to screen pixels: by default
// x is centered on the screen and y counts up from the bottom edge. A layout can
// also be anchored elsewhere, for the side toolbar and the panels beside it.
struct UiLayout {
    int width = 0;
    int height = 0;
    int span = 1404;
    float scale = 1.0f;
    int ox = 0; // Screen offset applied after scaling; zero for the default bottom anchor.
    int oy = 0;

    void resize(int w, int h) {
        if (width == w && height == h) return;
        width = w;
        height = h;
        float density = std::sqrt(std::min(w, h) / 1404.0f);
        scale = std::min({(w > h ? 0.78f : 0.86f) * density, 1.05f, w / 1404.0f, h / 1040.0f});
        span = (w > h && w >= 1600 * scale) ? 1600 : 1404;
    }

    int px(int units) const { return int(std::lround(units * scale)); }
    int x(int u) const { return width / 2 + px(u - span / 2) + ox; }
    int y(int v) const { return height + px(v) + oy; }
    int topY(int v) const { return px(v) + oy; }

    // The same scale, with the virtual point (u, v) at the screen pixel (sx, sy).
    UiLayout anchored(int u, int v, int sx, int sy) const {
        UiLayout l = *this;
        l.ox = l.oy = 0;
        l.ox = sx - l.x(u);
        l.oy = sy - l.y(v);
        return l;
    }
    RectI rect(RectI r) const { return {x(r.x0), y(r.y0), x(r.x1), y(r.y1)}; }
    RectI topRect(RectI r) const { return {x(r.x0), topY(r.y0), x(r.x1), topY(r.y1)}; }
};

// Bilinear scaling for the icon and ASCII glyph masks.
struct MaskAtlas {
    int w = 0;
    int h = 0;
    // Only scale masks that appear on screen. All sources are static art assets.
    void prepare(const uint8_t* src, int count, int sw, int sh, int dw, int dh) {
        if (source == src && w == dw && h == dh && sourceW == sw && sourceH == sh &&
            int(masks.size()) == count) return;
        source = src;
        sourceW = sw;
        sourceH = sh;
        w = dw;
        h = dh;
        masks.clear();
        masks.resize(count);
        columns.resize(w);
        for (int x = 0; x < w; ++x) {
            float u = std::max(0.f, (x + .5f) * sw / w - .5f);
            columns[x] = {int(u), std::min(int(u)+1, sw-1), u-int(u)};
        }
    }

    void draw(Surface8& s, int x, int y, int index, bool inverse, bool dimmed = false) const {
        if (index < 0 || size_t(index) >= masks.size() || w <= 0 || h <= 0) return;
        auto& mask = masks[index];
        if (mask.empty()) scaleMask(index, mask);
        auto src = mask.data();
        for (int j = std::max(0, -y); j < std::min(h, s.height - y); ++j) {
            for (int i = std::max(0, -x); i < std::min(w, s.width - x); ++i) {
                int a = src[j * w + i];
                if (a) {
                    if (dimmed) a = (a * 72) >> 8; // Disabled icons use 28% opacity.
                    auto& dst = s.pixels[(y + j) * s.width + x + i];
                    dst = inverse ? dst + (255 - dst) * a / 255 : dst * (255 - a) / 255;
                }
            }
        }
    }

private:
    struct Column { int left, right; float weight; };
    const uint8_t* source = nullptr;
    int sourceW = 0, sourceH = 0;
    std::vector<Column> columns;
    mutable std::vector<std::vector<uint8_t>> masks;

    void scaleMask(int index, std::vector<uint8_t>& mask) const {
        auto src = source + size_t(index) * sourceW * sourceH;
        mask.resize(size_t(w)*h);
        for (int y = 0; y < h; ++y) {
            float v = std::max(0.f, (y + .5f) * sourceH / h - .5f);
            int j = int(v);
            auto row = src + j * sourceW;
            auto next = src + std::min(j+1, sourceH-1) * sourceW;
            for (int x = 0; x < w; ++x) {
                auto [left, right, weight] = columns[x];
                float a = row[left] + (row[right]-row[left])*weight;
                float b = next[left] + (next[right]-next[left])*weight;
                mask[y*w+x] = uint8_t(a + (b-a)*(v-j) + .5f);
            }
        }
    }
};

class UiChrome {
public:
    UiLayout layout;
    bool nativeText = false;
    std::vector<NativeLabel> nativeLabels;

    struct HitTarget {
        RectI rect;
        int action;
    };
    std::vector<HitTarget> buttons;

    static int glyph(unsigned char ch) { return (ch >= 32 && ch <= 126) ? ch - 32 : '?' - 32; }

    static int measure(const std::string& str) {
        int width = 0;
        for (auto ch : str) width += art::advance[glyph(ch)];
        return width;
    }

    int hit(Vec2 p) const {
        for (const auto& b : buttons) {
            if (b.rect.contains(int(p.x), int(p.y))) return b.action;
        }
        return -1;
    }

    void beginFrame(int w, int h, bool prepareAtlas, int iconUnits = 54) {
        buttons.clear();
        nativeLabels.clear();
        layout.resize(w, h);
        layout.ox = layout.oy = 0;
        if (prepareAtlas) prepareGlyphs(iconUnits);
    }

    void prepareGlyphs(int iconUnits) {
        int side = std::max(1, layout.px(iconUnits));
        icons.prepare(art::masks, art::Count, 48, 48, side, side);
        letters.prepare(art::masks + art::Count * 48 * 48, 95, 32, 38,
                        std::max(1, layout.px(32)), std::max(1, layout.px(38)));
    }

    // Draw with another layout until the returned scope ends.
    class LayoutScope {
    public:
        LayoutScope(UiLayout& target, const UiLayout& next) : target_(target), saved_(target) { target_ = next; }
        ~LayoutScope() { target_ = saved_; }
        LayoutScope(const LayoutScope&) = delete;
        LayoutScope& operator=(const LayoutScope&) = delete;

    private:
        UiLayout& target_;
        UiLayout saved_;
    };
    [[nodiscard]] LayoutScope withLayout(const UiLayout& next) { return LayoutScope(layout, next); }

    // Hit targets and labels are stored in screen pixels, mapped by the layout in use.
    void addHit(RectI virtualRect, int action) { buttons.push_back({layout.rect(virtualRect).clipped(layout.width, layout.height), action}); }
    void addScreenHit(RectI screenRect, int action) { buttons.push_back({screenRect, action}); }
    void addLabel(RectI virtualRect, std::string title, bool selected = false) {
        nativeLabels.push_back({layout.rect(virtualRect), std::move(title), selected});
    }

    void stamp(Surface8& s, int x, int y, int i, bool inverse = false, bool dimmed = false) const {
        icons.draw(s, layout.x(x) - icons.w / 2, layout.y(y) - icons.h / 2, i, inverse, dimmed);
    }

    // Scale thumbnails with nearest-neighbor sampling.
    void blitThumb(Surface8& dst, const Surface8& thumb, RectI virtualRect) const {
        RectI r = layout.rect(virtualRect).clipped(dst.width, dst.height);
        if (r.empty() || thumb.width <= 0 || thumb.height <= 0 || thumb.pixels.empty()) return;
        int rw = r.width(), rh = r.height();
        for (int y = 0; y < rh; ++y) {
            int sy = (y * thumb.height) / rh;
            const uint8_t* srcRow = thumb.pixels.data() + size_t(sy) * thumb.width;
            uint8_t* dstRow = dst.pixels.data() + size_t(r.y0 + y) * dst.width + r.x0;
            for (int x = 0; x < rw; ++x) {
                dstRow[x] = srcRow[(x * thumb.width) / rw];
            }
        }
    }

    void label(Surface8& s, int x, int y, const std::string& str, bool inverse = false) const {
        labelLeft(s, x - measure(str) / 2, y, str, inverse);
    }

    void labelLeft(Surface8& s, int x, int y, const std::string& str, bool inverse = false) const {
        for (auto ch : str) {
            int i = glyph(ch);
            letters.draw(s, layout.x(x), layout.y(y - 16), i, inverse);
            x += art::advance[i];
        }
    }

    void labelRight(Surface8& s, int x, int y, const std::string& str, bool inverse = false) const {
        labelLeft(s, x - measure(str), y, str, inverse);
    }

    void fill(Surface8& s, RectI r, int color) const {
        auto b = layout.rect(r);
        s.fillRect(b.x0, b.y0, b.x1, b.y1, color);
    }

    static void fillRoundedRect(Surface8& s, RectI b, int radius, uint8_t color) {
        if (b.empty()) return;
        radius = std::min({radius, b.width() / 2, b.height() / 2});
        if (radius <= 0) {
            s.fillRect(b.x0, b.y0, b.x1, b.y1, color);
            return;
        }
        int r2 = radius * radius;
        for (int i = 0; i < radius; ++i) {
            int d = radius - 1 - i;
            int inset = radius - int(std::round(std::sqrt(float(r2 - d * d))));
            s.fillRect(b.x0 + inset, b.y0 + i, b.x1 - inset, b.y0 + i + 1, color);
            s.fillRect(b.x0 + inset, b.y1 - 1 - i, b.x1 - inset, b.y1 - i, color);
        }
        if (b.y0 + radius < b.y1 - radius)
            s.fillRect(b.x0, b.y0 + radius, b.x1, b.y1 - radius, color);
    }

    void floatingCard(Surface8& s, RectI r) const {
        RectI sh = layout.rect({r.x0 + 5, r.y0 + 5, r.x1 + 5, r.y1 + 5});
        fillRoundedRect(s, sh, layout.px(24), 136);
        box(s, r, false, 24);
    }

    void box(Surface8& s, RectI r, bool solid, int cornerUnits = 14) const {
        r = layout.rect(r);
        int rad = layout.px(cornerUnits);
        fillRoundedRect(s, r, rad, 0);
        if (!solid) {
            int border = std::max(1, layout.px(2));
            fillRoundedRect(s, r.expanded(-border), std::max(0, rad - border), 255);
        }
    }

    void button(Surface8& s, int x, int y, int w, int id, const std::string& txt, bool inverse = false, bool dark = false) {
        addHit({x - w / 2, y - 40, x + w / 2, y + 40}, id);
        auto bounds = layout.rect({x - w / 2 + 6, y - 33, x + w / 2 - 6, y + 33});
        int radius = layout.px(19);
        if (inverse && dark) fillRoundedRect(s, bounds.expanded(layout.px(3)), radius+layout.px(3), 255);
        fillRoundedRect(s, bounds, radius, inverse ? 0 : 102);
        if (!inverse) {
            int edge = std::max(1, layout.px(2));
            fillRoundedRect(s, bounds.expanded(-edge), radius - edge, 249);
        }
        label(s, x, y, txt, inverse);
    }

    int hintBandHeight() const { return layout.px(128); }

    // Keep tips at the top, clear of the toolbar and its panels.
    void drawTopBubble(Surface8& s, const std::string& text, int dismissAction, bool bottom = false) {
        if (text.empty()) return;
        int w = layout.span, center = w / 2;
        int tw = measure(text);
        int closeSpace = (dismissAction >= 0) ? 62 : 0;
        int half = std::min(w / 2 - 24, (tw + closeSpace) / 2 + 40);
        RectI screenR = bottom
            ? RectI{layout.x(center - half), s.height - layout.px(110),
                    layout.x(center + half), s.height - layout.px(34)}
            : layout.topRect({center - half, 26, center + half, 102});

        int rad = layout.px(36);
        int sh = layout.px(4);
        fillRoundedRect(s, {screenR.x0 + sh, screenR.y0 + sh, screenR.x1 + sh, screenR.y1 + sh}, rad, 200);
        fillRoundedRect(s, screenR, rad, 0);
        int border = std::max(1, layout.px(2));
        fillRoundedRect(s, screenR.expanded(-border), std::max(0, rad - border), 255);

        int textX = center - (tw + closeSpace) / 2;
        int cy = (screenR.y0 + screenR.y1) / 2;
        int lx = layout.x(textX);
        int ly = cy - layout.px(16);
        for (auto ch : text) {
            int i = glyph(ch);
            letters.draw(s, lx, ly, i, false);
            lx += layout.px(art::advance[i]);
        }

        // The entire bubble dismisses the tip, not only the X.
        if (dismissAction >= 0) {
            int cx = screenR.x1 - layout.px(38);
            int arm = layout.px(10);
            float r = std::max(1.2f, 2.2f * layout.scale);
            s.drawCapsule(float(cx - arm), float(cy - arm), r, float(cx + arm), float(cy + arm), r, 90);
            s.drawCapsule(float(cx + arm), float(cy - arm), r, float(cx - arm), float(cy + arm), r, 90);
            addScreenHit(screenR.expanded(layout.px(10)), dismissAction);
        }
    }

protected:
    MaskAtlas icons, letters;
};

} // namespace inkcanvas
