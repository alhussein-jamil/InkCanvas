#include "../notes_ui.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace inkcanvas {

void Controls::draw(Surface8& s, float zoom, TemplateType paper, const std::string& name) {
    beginFrame(s.width, s.height, panel != Panel::Menu && (!hidden || !badgeHidden || !hint.empty()), 54);
    if (panel == Panel::Menu) {
        drawHome(s, name);
        if (!hint.empty()) drawHint(s);
        return;
    }
    if (hidden) {
        if (!badgeHidden) drawBadge(s);
    } else {
        drawColumn(s, zoom);
        drawPanel(s, paper);
    }
    if (!hint.empty()) drawHint(s);
}

void Controls::drawMiniMap(Surface8& s, const RectF& content, const Camera& camera) const {
    const auto view = camera.visibleWorld(s.width, s.height);
    RectI mr = layout.topRect({layout.span - 164, 32, layout.span - 28, 208});
    if (mr.empty()) return;
    s.fillRect(mr.x0, mr.y0, mr.x1, mr.y1, 255);
    s.strokeRect(mr.x0, mr.y0, mr.x1, mr.y1, std::max(1, layout.px(2)), 60);

    const auto percent = std::to_string(int(std::round(camera.zoom * 100))) + "%";
    s.fillRect(mr.x0, mr.y1, mr.x1, layout.topY(252), 0);
    int xLabel = layout.span - 96 - measure(percent) / 2;
    for (char ch : percent) {
        const int i = glyph(ch);
        letters.draw(s, layout.x(xLabel), layout.topY(214), i, true);
        xLabel += art::advance[i];
    }

    RectF world = view;
    if (!content.empty()) world.include(content);
    float padW = std::max(100.0f, world.width() * 0.12f);
    float padH = std::max(100.0f, world.height() * 0.12f);
    world.x0 -= padW; world.x1 += padW;
    world.y0 -= padH; world.y1 += padH;

    RectI inner = mr.expanded(-std::max(4, layout.px(8)));
    float sx = float(inner.width()) / std::max(1.0f, world.width());
    float sy = float(inner.height()) / std::max(1.0f, world.height());
    float sc = std::min(sx, sy);
    float ox = inner.x0 + (inner.width() - world.width() * sc) * 0.5f;
    float oy = inner.y0 + (inner.height() - world.height() * sc) * 0.5f;

    auto mapRect = [&](const RectF& r) -> RectI {
        return RectI{
            int(std::lround(ox + (r.x0 - world.x0) * sc)),
            int(std::lround(oy + (r.y0 - world.y0) * sc)),
            int(std::lround(ox + (r.x1 - world.x0) * sc)),
            int(std::lround(oy + (r.y1 - world.y0) * sc))
        }.clipped(inner.x1, inner.y1);
    };
    if (!content.empty()) {
        RectI cr = mapRect(content);
        if (!cr.empty()) s.fillRect(cr.x0, cr.y0, cr.x1, cr.y1, 205);
    }
    RectI vr = mapRect(view);
    if (inner.width() < 4 || inner.height() < 4) return;
    int x = std::clamp(vr.x0, inner.x0, inner.x1 - 4);
    int y = std::clamp(vr.y0, inner.y0, inner.y1 - 4);
    s.strokeRect(x, y, std::max(x + 4, vr.x1), std::max(y + 4, vr.y1),
                 std::max(1, layout.px(2)), 0);
}

void Controls::drawWidthPreview(Surface8& s) {
    auto scope = withLayout(panelLayout(Panel::Brushes));
    int c = layout.span / 2;
    const int cardBottom = 0;
    auto area = widthArea();
    s.fillRect(area.x0, area.y0, area.x1, area.y1, 255);

    // Use the canvas brush so the preview matches the next stroke.
    int py = cardBottom - 148;
    Stroke preview;
    preview.tool = activeBrush;
    preview.base_width = inkWidth();
    preview.gray = (activeBrush == ToolType::Highlighter) ? 195 : inkShade;
    int sx0 = layout.x(c - 320);
    int sx1 = layout.x(c + 320);
    int cy = layout.y(py);
    int amp = layout.px(22);
    constexpr int kPts = 44;
    preview.points.reserve(kPts);
    for (int i = 0; i < kPts; ++i) {
        float t = float(i) / float(kPts - 1);
        float x = sx0 + (sx1 - sx0) * t;
        float y = cy - std::sin(t * 6.2831853f) * amp;
        uint16_t pres = uint16_t(1200 + 2400 * std::sin(t * 3.1415926f));
        preview.points.push_back({x, y, pres, 0});
    }
    Camera idCam;
    rasterizeStrokeBounded(s, preview, idCam, &area);

    int sy = cardBottom - 56;
    s.fillCircle(float(layout.x(c - sliderRadius - 44)), float(layout.y(sy)), float(layout.px(6)), 80);
    s.fillCircle(float(layout.x(c + sliderRadius + 44)), float(layout.y(sy)), float(layout.px(16)), 0);
    fill(s, {c - sliderRadius, sy - 3, c + sliderRadius + 1, sy + 3}, 170);
    int thumbX = c - sliderRadius + (halfPixels - minWidth) * 2 * sliderRadius / (maxWidth - minWidth);
    fill(s, {c - sliderRadius, sy - 4, thumbX, sy + 4}, 0);
    s.fillCircle(float(layout.x(thumbX)), float(layout.y(sy)), float(layout.px(21)), 0);
    s.fillCircle(float(layout.x(thumbX)), float(layout.y(sy)), float(layout.px(9)), 255);
}

// The collapsed toolbar: one button drawn in its own badgeSize square.
void Controls::drawBadge(Surface8& s) {
    RectI br = badgeRect();
    auto scope = withLayout(layout.anchored(0, 0, br.x0, br.y0));
    RectI vb{0, 0, badgeSize, badgeSize};
    // A dark button shows the hold took and the button now follows the finger.
    if (badgeDragging) box(s, vb, true, 18);
    else floatingCard(s, vb);
    int bc = badgeSize / 2;
    if (tool == art::Erase) stamp(s, bc, bc, art::Erase, badgeDragging);
    else if (tool == art::Line) drawShapeGlyph(s, bc, bc, activeShape, badgeDragging);
    else if (tool == art::Move) stamp(s, bc, bc, art::Move, badgeDragging);
    else drawBrushGlyph(s, bc, bc, activeBrush, badgeDragging);
    addHit(vb.expanded(12), CornerToggle);
}

void Controls::drawColumn(Surface8& s, float zoom) {
    // Each toolbar layout is a column of slots on the chosen side.
    const int unit = dockUnit();
    const int mid = sideW / 2;
    RectI card = columnCard(panel);
    auto scope = withLayout(layout.anchored(0, 0, card.x0, card.y0));
    floatingCard(s, {0, 0, sideW, columnLength(panel)});
    int slotY = sidePad;
    auto slot = [&](int action, bool dark, auto drawFn) {
        int cy = slotY + unit / 2;
        int half = std::min(38, unit / 2 - 4);
        if (dark) box(s, {mid - 42, cy - half, mid + 42, cy + half}, true, 16);
        drawFn(mid, cy, dark);
        if (action >= 0) addHit({-sideGap, slotY, sideW + sideGap, slotY + unit}, action);
        slotY += unit;
    };
    auto iconSlot = [&](int icon, int action, bool dark = false) {
        slot(action, dark, [&](int cx, int cy, bool inv) { stamp(s, cx, cy, icon, inv); });
    };

    // Keep lasso actions close while the selection is active.
    if (panel == Panel::Lasso) {
        slot(LassoDup, false, [&](int cx, int cy, bool inv) {
            uint8_t fg = inv ? 255 : 0;
            seg(s, cx - 18, cy - 16, cx + 8,  cy - 16, 2.2f, fg);
            seg(s, cx - 18, cy - 16, cx - 18, cy + 10, 2.2f, fg);
            seg(s, cx - 18, cy + 10, cx - 6,  cy + 10, 2.2f, fg);
            seg(s, cx + 8,  cy - 16, cx + 8,  cy - 6,  2.2f, fg);
            seg(s, cx - 6,  cy - 4,  cx + 18, cy - 4,  2.4f, fg);
            seg(s, cx + 18, cy - 4,  cx + 18, cy + 18, 2.4f, fg);
            seg(s, cx + 18, cy + 18, cx - 6,  cy + 18, 2.4f, fg);
            seg(s, cx - 6,  cy + 18, cx - 6,  cy - 4,  2.4f, fg);
        });
        slot(ApplyWidth, false, [&](int x, int y, bool) {
            for (int i = -1; i <= 1; ++i)
                seg(s, x - 18, y + 13*i, x + 18, y + 13*i, 3.f + 1.5f*i, 0);
        });
        iconSlot(art::Refresh, RotateInk);
        iconSlot(art::Trash, LassoDelete);
        iconSlot(art::Check, LassoDone, true);
        return;
    }

    if (panel == Panel::Pick) {
        iconSlot(art::Close, Cancel);
        iconSlot(art::Select, -1);
        return;
    }

    if (panel == Panel::Place) {
        iconSlot(art::Close, Cancel);
        if (existing) iconSlot(art::Trash, Remove);
        if (textItem) iconSlot(art::Text, EditText);
        iconSlot(art::Check, Accept, true);
        return;
    }

    constexpr int dockIcons[kDockCount] = {
        art::Pen,
        art::Erase,
        art::Select,
        art::Plus,         // Insert: Shapes, Text, Image
        art::Undo,
        art::Redo,
        art::Zoom,
        DocumentOpen,      // Pages & Layers
        art::Gear,         // Paper & Settings
        art::Menu,         // Home
        art::Down          // Collapse; drawn as an arrow toward the tool button
    };
    for (int i = 0; i < kDockCount; ++i) {
        if (i == 4 || i == 7 || i == 10) {
            fill(s, {mid - 24, slotY + dividerGap / 2 - 1, mid + 24, slotY + dividerGap / 2 + 1}, 195);
            slotY += dividerGap;
        }
        int icon = dockIcons[i];
        bool open = (icon == art::Pen && panel == Panel::Brushes) ||
                    (icon == art::Erase && panel == Panel::Eraser) ||
                    (icon == art::Plus && (panel == Panel::Insert || panel == Panel::Images)) ||
                    (icon == art::Zoom && panel == Panel::Scale) ||
                    (icon == DocumentOpen && panel == Panel::Document) ||
                    (icon == art::Gear && panel == Panel::Settings);
        bool selected = (icon == art::Pen && tool == art::Pen) ||
                        (icon == art::Erase && tool == art::Erase) ||
                        (icon == art::Plus && tool == art::Line) ||
                        (icon == art::Zoom && tool == art::Move) ||
                        open;
        int act = (icon == art::Down) ? int(Hide) : (icon == art::Select ? int(SelectItem) : icon);
        slot(act, selected, [&](int cx, int cy, bool inv) {
            if (icon == DocumentOpen) {
                stamp(s, cx, cy, art::Menu, inv);
            } else if (icon == art::Menu) {
                stamp(s, cx, cy, art::Home, inv);
            } else if (icon == art::Zoom) {
                label(s, cx, cy, std::to_string(int(std::round(zoom * 100))) + "%", inv);
            } else if (icon == art::Pen && !open) {
                drawBrushGlyph(s, cx, cy, activeBrush, inv);
            } else if (icon == art::Plus && tool == art::Line && !open) {
                drawShapeGlyph(s, cx, cy, activeShape, inv);
            } else if (icon == art::Down) {
                drawArrowToBadge(s, cx, cy, inv);
            } else {
                bool dim = (icon == art::Undo && !canUndo) || (icon == art::Redo && !canRedo);
                stamp(s, cx, cy, open ? art::Close : icon, inv, dim);
            }
        });
    }
}

// Square targets stay fixed when the action is inactive or unavailable.
void Controls::iconTarget(Surface8& s, int x, int y, int action, bool active, bool dark) {
    if (active) fillRoundedRect(s, layout.rect({x-36,y-36,x+36,y+36}), layout.px(16), dark ? 255 : 0);
    if (action >= 0) addHit({x-44, y-44, x+44, y+44}, action);
}

void Controls::actionIcon(Surface8& s, int x, int y, int action, int glyph, bool active,
                          bool enabled, bool dark) {
    iconTarget(s, x, y, enabled ? action : -1, active, dark);
    stamp(s, x, y, glyph, active != dark, !enabled);
}

void Controls::drawNotebook(Surface8& s, int c) {
    constexpr int header = -628, body = -350, footer = -72;
    floatingCard(s, {c-500, -700, c+500, 0});
    for (int y : {-560, -140}) fill(s, {c-456, y-1, c+456, y+1}, 210);

    // The title and arrows always refer to the current selection.
    const size_t number = showLayers ? layerNumber : pageNumber;
    const size_t count = showLayers ? layerCount : pageCount;
    label(s, c, header, (showLayers ? "Layers   " : "Pages   ") +
          std::to_string(number) + " / " + std::to_string(count));
    actionIcon(s, c-420, header, showLayers ? DocumentLayerPrev : DocumentPagePrev,
               art::Previous, false, number > 1);
    actionIcon(s, c+420, header, showLayers ? DocumentLayerNext : DocumentPageNext,
               art::Next, false, number < count);

    if (showLayers) {
        for (int i = 0; i < int(layerRows.size()); ++i) {
            const auto& row = layerRows[i];
            int y = body + (2*i+1-int(layerRows.size()))*62;
            bool selected = layerStart+i+1 == number;
            RectI rect{c-436,y-54,c+436,y+54};
            if (selected) fillRoundedRect(s, layout.rect(rect), layout.px(16), 232);
            if (selected) stamp(s, c-376, y, art::Check);
            fittedLabel(s, c-222, c+222, y, row.name, false, true);
            actionIcon(s, c+268, y, LayerEye+i, row.visible ? art::Eye : art::EyeOff);
            actionIcon(s, c+376, y, LayerLock+i, row.locked ? art::Lock : art::Unlock, row.locked);
            addHit({rect.x0,rect.y0,c+224,rect.y1}, LayerRow+i);
        }
    } else {
        for (int i = 0; i < int(tiles.size()); ++i) {
            int x = c + (2*i+1-int(tiles.size()))*154;
            bool selected = gridStart+i+1 == number;
            RectI paper{x-124, body-178, x+124, body+132};
            RectI edge = layout.rect(paper);
            fillRoundedRect(s, edge, layout.px(16), selected ? 0 : 155);
            fillRoundedRect(s, edge.expanded(-layout.px(selected ? 6 : 2)), layout.px(12), 255);
            blitThumb(s, tiles[i].image, {x-108,body-167,x+108,body+121});
            fittedLabel(s, x-140, x+140, body+164, tiles[i].name, false, true);
            addHit({x-140,body-190,x+140,body+196}, GridPage+i);
        }
    }
    if (confirmRemoval) {
        label(s, c, footer, "Remove this page?");
        actionIcon(s, c-306, footer, RemovePage, art::Close);
        actionIcon(s, c+306, footer, ConfirmRemove, art::Check, true);
        return;
    }

    for (int x : {-204, 204}) fill(s, {c+x-1,footer-30,c+x+1,footer+30}, 195);
    actionIcon(s, c-408, footer, showLayers ? LayersTab : -1, art::Menu, !showLayers);
    actionIcon(s, c-272, footer, showLayers ? -1 : LayersTab, art::Layers, showLayers);
    actionIcon(s, c, footer, showLayers ? RenameLayer : RenamePage, art::Pen);
    if (!showLayers) {
        actionIcon(s, c-136, footer, RestorePage, art::Restore, false, canRestorePage);
        actionIcon(s, c+136, footer, RemovePage, art::Trash, false, count > 1);
    }
    actionIcon(s, c+272, footer, showLayers ? JumpLayer : JumpDocument, art::Jump);
    actionIcon(s, c+408, footer, showLayers ? DocumentAddLayer : DocumentAddPage, art::Plus, true);
}

void Controls::drawPanel(Surface8& s, TemplateType paper) {
    if (!panelExtent(panel).depth) return;
    // Panels are drawn upward from virtual y = 0 at their bottom edge.
    auto scope = withLayout(panelLayout(panel));
    const int w = layout.span;
    const int cardBottom = 0;

    if (panel == Panel::Brushes) {
        int c = w / 2;
        int y0 = cardBottom - 508;
        floatingCard(s, {c - 460, y0, c + 460, cardBottom});

        const ToolType bTypes[5] = {
            ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil,
            ToolType::Marker, ToolType::Highlighter
        };
        const int bActs[5] = {
            BrushFineliner, BrushFountain, BrushPencil, BrushMarker, BrushHighlighter
        };
        int by = y0 + 58;
        for (int i = 0; i < 5; ++i) {
            int bx = c - 300 + i * 150;
            bool sel = (activeBrush == bTypes[i]);
            iconTarget(s, bx, by, bActs[i], sel);
            drawBrushGlyph(s, bx, by, bTypes[i], sel);
        }

        fill(s, {c - 410, y0 + 108, c + 410, y0 + 110}, 215);
        int py = y0 + 154;
        auto matchesPreset = [&](int idx) {
            const auto& p = presets[idx];
            return activeBrush == p.brush && halfPixels == p.width &&
                   (p.brush == ToolType::Highlighter || inkShade == p.shade);
        };
        button(s, c - 300, py, 216, PresetA, "Pen A", matchesPreset(0));
        button(s, c - 104, py, 152, StoreA, "Save");
        fill(s, {c - 1, py - 26, c + 1, py + 26}, 195);
        button(s, c + 136, py, 216, PresetB, "Pen B", matchesPreset(1));
        button(s, c + 332, py, 152, StoreB, "Save");

        fill(s, {c - 410, y0 + 202, c + 410, y0 + 204}, 215);
        int shadeY = y0 + 250;
        if (activeBrush == ToolType::Highlighter) {
            s.fillCircle(float(layout.x(c)), float(layout.y(shadeY)),
                         float(layout.px(25)), 195);
        }
        for (int i = 0; activeBrush != ToolType::Highlighter && i < 6; ++i) {
            int sx = c - 325 + i * 130;
            uint8_t g = kShades[i];
            bool sel = (inkShade == g);
            float fx = float(layout.x(sx)), fy = float(layout.y(shadeY));
            if (sel) {
                s.fillCircle(fx, fy, float(layout.px(35)), 0);
                s.fillCircle(fx, fy, float(layout.px(30)), 255);
            } else {
                s.fillCircle(fx, fy, float(layout.px(28)), 140);
            }
            s.fillCircle(fx, fy, float(layout.px(25)), g);
            addHit({sx - 44, shadeY - 40, sx + 44, shadeY + 40}, Shade0 + i);
        }
        fill(s, {c - 410, y0 + 298, c + 410, y0 + 300}, 215);

        drawWidthPreview(s);
        addHit({c - 400, cardBottom - 102, c + 400, cardBottom - 12}, Slider);

    } else if (panel == Panel::Eraser) {
        int c = w / 2;
        floatingCard(s, {c - 240, cardBottom - 124, c + 240, cardBottom});
        int cy = cardBottom - 62;
        if (confirmClear) {
            label(s, c, cy, "Clear layer?");
            actionIcon(s, c-174, cy, CancelClear, art::Close);
            actionIcon(s, c+174, cy, ClearCanvas, art::Check, true);
            return;
        }
        iconTarget(s, c-136, cy, WholeErase, !brushErase);
        drawEraserGlyph(s, c-136, cy, false, !brushErase);
        iconTarget(s, c, cy, BrushErase, brushErase);
        drawEraserGlyph(s, c, cy, true, brushErase);
        fill(s, {c+67,cy-30,c+69,cy+30}, 205);
        actionIcon(s, c+136, cy, ClearCanvas, art::Trash);

    } else if (panel == Panel::Document) {
        drawNotebook(s, w / 2);
    } else if (panel == Panel::Insert) {
        int c = w / 2;
        int y0 = cardBottom - 236;
        floatingCard(s, {c - 432, y0, c + 432, cardBottom});
        int sy = y0 + 58;
        const ShapeKind sks[6] = {
            ShapeKind::Line, ShapeKind::Arrow, ShapeKind::Rect,
            ShapeKind::Circle, ShapeKind::Triangle, ShapeKind::Axes
        };
        for (int i = 0; i < 6; ++i) {
            int bx = c - 340 + i * 136;
            bool sel = (tool == art::Line && activeShape == sks[i]);
            iconTarget(s, bx, sy, ShapeLine + i, sel);
            drawShapeGlyph(s, bx, sy, sks[i], sel);
        }
        fill(s, {c - 384, y0 + 114, c + 384, y0 + 116}, 215);
        int iy = y0 + 174;
        button(s, c - 178, iy, 316, AddText, "Add text");
        button(s, c + 178, iy, 316, AddImage, "Image / Import");

    } else if (panel == Panel::Images) {
        int c = w / 2, y = cardBottom - imagesDepth();
        floatingCard(s, {c - 500, y, c + 500, cardBottom});
        label(s, c, y + 52, "Import a file");
        label(s, c, y + 104, "PNG, JPG, BMP, INKC, INDB");
        if (files.empty()) label(s, c, y + 196, "No supported files found");
        for (int i = 0; i < pageSize; ++i) {
            int index = page * pageSize + i;
            if (index >= int(files.size())) break;
            field(s, c, y+196+i*104, 860, File+i, files[index].name);
        }
        if (files.size() > pageSize) {
            actionIcon(s, c-196, -64, ImagePrev, art::Previous, false, page > 0);
            actionIcon(s, c+196, -64, ImageNext, art::Next, false, page+1 < pageCountForScreen());
            addHit({c-144,-108,c+144,-20}, JumpPage);
            label(s, c, -64, std::to_string(page+1) + " / " + std::to_string(pageCountForScreen()));
        }

    } else if (panel == Panel::Scale) {
        int c = w / 2;
        int cy = cardBottom - 62;
        floatingCard(s, {c - 406, cardBottom - 124, c + 406, cardBottom});
        actionIcon(s, c-325, cy, Smaller, art::Minus);
        iconTarget(s, c-195, cy, Actual, false);
        label(s, c-195, cy, "100%");
        actionIcon(s, c-65, cy, Larger, art::Plus);
        actionIcon(s, c+65, cy, art::Fit, art::Fit);
        actionIcon(s, c+195, cy, art::Move, art::Move, tool == art::Move);
        actionIcon(s, c+325, cy, ZoomLock, zoomLocked ? art::Lock : art::Unlock, zoomLocked);

    } else if (panel == Panel::Settings) {
        int c = w / 2;
        int y0 = cardBottom - panelExtent(Panel::Settings).depth;
        floatingCard(s, {c - 500, y0, c + 500, cardBottom});

        const char* curves[] = {"Normal", "Light", "Firm"};
        button(s, c - 306, y0 + 60, 286, PressureCurve, std::string("Pen: ") + curves[pressureCurve]);
        button(s, c, y0 + 60, 266, TiltResponse, "Tilt", useTilt);
        button(s, c + 306, y0 + 60, 286, PredictPen, "Prediction", predictPen);
        y0 += 94;
        for (int i = 0; i < 5; ++i) {
            int cx = c + (i - 2) * 184;
            RectI tile{cx - 76, y0 + 28, cx + 76, y0 + 150};
            box(s, tile, false);
            RectI inside = tile.expanded(-10);
            Camera cam;
            cam.zoom = 0.52f * layout.scale;
            s.drawTemplate(TemplateType(i), cam, layout.rect(inside));
            if (int(paper) == i) fill(s, {cx - 56, y0 + 164, cx + 56, y0 + 171}, 0);
            addHit(tile, Paper + i);
        }

        fill(s, {c - 445, y0 + 194, c + 445, y0 + 196}, 215);
        int ty = y0 + 244;
        labelLeft(s, c - 420, ty, "Finger drawing");
        {
            RectI sw{c + 308, ty - 26, c + 420, ty + 26};
            box(s, sw, fingerDraws, 26);
            int kx = fingerDraws ? (sw.x1 - 26) : (sw.x0 + 26);
            s.fillCircle(float(layout.x(kx)), float(layout.y(ty)), float(layout.px(18)), fingerDraws ? 255 : 0);
            addHit({c - 430, ty - 42, c + 430, ty + 42}, FingerDrawsToggle);
        }

        fill(s, {c - 445, y0 + 292, c + 445, y0 + 294}, 215);
        int actions[] = {Guide, Refresh, Export, Leave};
        int symbols[] = {art::Help, art::Refresh, art::Export, art::Exit};
        for (int i = 0; i < 4; ++i)
            actionIcon(s, c - 300 + i * 200, y0 + 344, actions[i], symbols[i]);

    } else if (panel == Panel::ConfirmExit) {
        int c = w / 2;
        floatingCard(s, {c - 320, cardBottom - 204, c + 320, cardBottom});
        label(s, c, cardBottom - 146, "Save and exit?");
        button(s, c - 148, cardBottom - 62, 264, -1, "Cancel");
        button(s, c + 148, cardBottom - 62, 264, Leave, "Save and exit", true);
    }
}

void Controls::drawHint(Surface8& s) {
    drawTopBubble(s, hint, DismissHint, panel == Panel::Menu);
}

} // namespace inkcanvas
