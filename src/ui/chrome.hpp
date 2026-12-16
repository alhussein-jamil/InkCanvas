#pragma once

#include "../gfx/surface.hpp"
#include "art.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace inkcanvas {

// Platform-rendered UTF-8 text label (fallback when text has non-ASCII glyphs)
struct NativeLabel {
    RectI rect;
    std::string title;
    bool selected = false;
};

// DPI-aware virtual coordinate layout anchored to the bottom of the screen.
// Shared across all workspaces (Notes and future Reader/Library views).
struct UiLayout {
    int width = 0;
    int height = 0;
    int span = 1404;
    float scale = 1.0f;

    void resize(int w, int h) {
        if (width == w && height == h) return;
        width = w;
        height = h;
        float density = std::sqrt(std::min(w, h) / 1404.0f);
        scale = std::min({(w > h ? 0.78f : 0.86f) * density, 1.05f, w / 1404.0f, h / 1040.0f});
        span = (w > h && w >= 1600 * scale) ? 1600 : 1404;
    }

    int px(int units) const { return int(std::lround(units * scale)); }
    int x(int u) const { return width / 2 + px(u - span / 2); }
    int y(int v) const { return height + px(v); }
    int topY(int v) const { return px(v); }
    RectI rect(RectI r) const { return {x(r.x0), y(r.y0), x(r.x1), y(r.y1)}; }
    RectI topRect(RectI r) const { return {x(r.x0), topY(r.y0), x(r.x1), topY(r.y1)}; }
};

// Scaled bilinear alpha-mask atlas for crisp E-Ink icons and ASCII typography
struct MaskAtlas {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> data;

    void prepare(const uint8_t* src, int count, int sw, int sh, int dw, int dh) {
        if (w == dw && h == dh) return;
        w = dw;
        h = dh;
        data.resize(size_t(count) * w * h);
        for (int k = 0; k < count; ++k) {
            for (int y = 0; y < h; ++y) {
                float v = std::max(0.0f, (y + 0.5f) * sh / h - 0.5f);
                int j = int(v);
                auto row = src + j * sw;
                auto next = src + std::min(j + 1, sh - 1) * sw;
                for (int x = 0; x < w; ++x) {
                    float u = std::max(0.0f, (x + 0.5f) * sw / w - 0.5f);
                    int i = int(u), right = std::min(i + 1, sw - 1);
                    float a = row[i] + (row[right] - row[i]) * (u - i);
                    float b = next[i] + (next[right] - next[i]) * (u - i);
                    data[(k * h + y) * w + x] = uint8_t(a + (b - a) * (v - j) + 0.5f);
                }
            }
            src += sw * sh;
        }
    }

    void draw(Surface8& s, int x, int y, int index, bool inverse) const {
        auto src = data.data() + index * w * h;
        for (int j = std::max(0, -y); j < std::min(h, s.height - y); ++j) {
            for (int i = std::max(0, -x); i < std::min(w, s.width - x); ++i) {
                int a = src[j * w + i];
                if (a) s.pixels[(y + j) * s.width + x + i] = inverse ? a : 255 - a;
            }
        }
    }
};

// Reusable E-Ink chrome painter: floating cards, rounded boxes, pills, icons, text, and hit targets.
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
        if (prepareAtlas) {
            int side = std::max(1, layout.px(iconUnits));
            icons.prepare(art::masks, art::Count, 48, 48, side, side);
            letters.prepare(art::masks + art::Count * 48 * 48, 95, 32, 38,
                            std::max(1, layout.px(32)), std::max(1, layout.px(38)));
        }
    }

    void endFrame() {
        for (auto& b : buttons) b.rect = layout.rect(b.rect);
        for (auto& l : nativeLabels) l.rect = layout.rect(l.rect);
    }

    void addHit(RectI virtualRect, int action) {
        buttons.push_back({virtualRect, action});
    }

    void stamp(Surface8& s, int x, int y, int i, bool inverse = false) const {
        icons.draw(s, layout.x(x) - icons.w / 2, layout.y(y) - icons.h / 2, i, inverse);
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

    void floatingCard(Surface8& s, RectI r) const {
        RectI sh = layout.rect({r.x0 + 5, r.y0 + 5, r.x1 + 5, r.y1 + 5});
        int rad = layout.px(18);
        if (!sh.empty()) {
            int rr = std::min({rad, sh.width() / 2, sh.height() / 2});
            for (int i = 0; i < rr; ++i) {
                int d = rr - 1 - i;
                int inset = rr - int(std::round(std::sqrt(float(rr * rr - d * d))));
                s.fillRect(sh.x0 + inset, sh.y0 + i, sh.x1 - inset, sh.y0 + i + 1, 200);
                s.fillRect(sh.x0 + inset, sh.y1 - 1 - i, sh.x1 - inset, sh.y1 - i, 200);
            }
            if (sh.y0 + rr < sh.y1 - rr)
                s.fillRect(sh.x0, sh.y0 + rr, sh.x1, sh.y1 - rr, 200);
        }
        box(s, r, false, 18);
    }

    void box(Surface8& s, RectI r, bool solid, int cornerUnits = 14) const {
        r = layout.rect(r);
        auto rounded = [&](RectI b, int radius, int color) {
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
        };
        int rad = layout.px(cornerUnits);
        rounded(r, rad, 0);
        if (!solid)
            rounded(r.expanded(-std::max(1, layout.px(2))), std::max(0, rad - layout.px(2)), 255);
    }

    void button(Surface8& s, int x, int y, int w, int id, const std::string& txt, bool inverse = false) {
        buttons.push_back({{x - w / 2, y - 40, x + w / 2, y + 40}, id});
        box(s, {x - w / 2 + 6, y - 32, x + w / 2 - 6, y + 32}, inverse, 14);
        label(s, x, y, txt, inverse);
    }

    int hintBandHeight() const { return layout.px(128); }

    // Top-center floating notification / tooltip bubble with crisp 'x' dismiss button.
    // Anchored to top edge so it never overlaps bottom dock or open popovers.
    void drawTopBubble(Surface8& s, const std::string& text, int dismissAction) {
        if (text.empty()) return;
        int w = layout.span, center = w / 2;
        int tw = measure(text);
        int closeSpace = (dismissAction >= 0) ? 62 : 0;
        int half = std::min(w / 2 - 24, (tw + closeSpace) / 2 + 40);
        RectI screenR = layout.topRect({center - half, 26, center + half, 102});

        // Subtle drop shadow + rounded white card with black outline
        auto drawRounded = [&](RectI b, int radius, int color) {
            if (b.empty()) return;
            radius = std::min({radius, b.width() / 2, b.height() / 2});
            int r2 = radius * radius;
            for (int i = 0; i < radius; ++i) {
                int d = radius - 1 - i;
                int inset = radius - int(std::round(std::sqrt(float(r2 - d * d))));
                s.fillRect(b.x0 + inset, b.y0 + i, b.x1 - inset, b.y0 + i + 1, color);
                s.fillRect(b.x0 + inset, b.y1 - 1 - i, b.x1 - inset, b.y1 - i, color);
            }
            if (b.y0 + radius < b.y1 - radius)
                s.fillRect(b.x0, b.y0 + radius, b.x1, b.y1 - radius, color);
        };
        int rad = layout.px(36);
        int sh = layout.px(4);
        drawRounded({screenR.x0 + sh, screenR.y0 + sh, screenR.x1 + sh, screenR.y1 + sh}, rad, 200);
        drawRounded(screenR, rad, 0);
        int border = std::max(1, layout.px(2));
        drawRounded(screenR.expanded(-border), std::max(0, rad - border), 255);

        // Text centered in the content portion of the pill
        int textX = center - (tw + closeSpace) / 2;
        int cy = (screenR.y0 + screenR.y1) / 2;
        int lx = layout.x(textX);
        int ly = cy - layout.px(16);
        for (auto ch : text) {
            int i = glyph(ch);
            letters.draw(s, lx, ly, i, false);
            lx += layout.px(art::advance[i]);
        }

        // Crisp 'x' dismiss glyph on the right; tapping anywhere on the bubble hides it
        if (dismissAction >= 0) {
            int cx = screenR.x1 - layout.px(38);
            int arm = layout.px(10);
            float r = std::max(1.2f, 2.2f * layout.scale);
            s.drawCapsule(float(cx - arm), float(cy - arm), r, float(cx + arm), float(cy + arm), r, 90);
            s.drawCapsule(float(cx + arm), float(cy - arm), r, float(cx - arm), float(cy + arm), r, 90);
            // Store in virtual bottom-anchored coords so endFrame() transforms it back accurately
            int vy0 = int(std::lround((screenR.y0 - layout.height) / layout.scale)) - 10;
            int vy1 = int(std::lround((screenR.y1 - layout.height) / layout.scale)) + 10;
            buttons.push_back({{center - half - 10, vy0, center + half + 10, vy1}, dismissAction});
        }
    }

protected:
    MaskAtlas icons, letters;
};

} // namespace inkcanvas
