#pragma once

#include "canvas.hpp"
#include "controls.hpp"
#include "rasterizer.hpp"
#include "storage.hpp"
#include "wrist_guard.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace inkcanvas {

enum class RefreshKind : uint8_t {
    None = 0,
    Handwrite = 1, // PartialUpdateHandwrite / DynamicUpdateA2 (lowest latency)
    Fast = 2,      // DynamicUpdateA2 / DynamicUpdateBW (pan/zoom/UI)
    Partial = 3,   // PartialUpdate (crisp settle)
    Full = 4,      // FullUpdate (ghost clear)
};

struct RefreshRequest {
    RefreshKind kind = RefreshKind::None;
    RectI rect;

    void merge(RefreshKind k, const RectI &r) {
        if (k == RefreshKind::None)
            return;
        if (static_cast<uint8_t>(k) > static_cast<uint8_t>(kind))
            kind = k;
        rect.include(r);
    }

    void clear() {
        kind = RefreshKind::None;
        rect = RectI{};
    }
};

class InkCanvasApp {
public:
    Canvas canvas;
    Surface8 surface;
    Controls ui;
    std::function<void()> on_exit_requested;

    void init(int w, int h, const std::string &dir) {
        data = dir;
        surface.resize(w, h);
        std::error_code ec;
        std::filesystem::create_directories(data, ec);
        auto names = Storage::listNotebooks(data);
        std::string last;
        std::getline(std::ifstream(data + "/last-board"), last);
        if (!names.empty()) {
            auto iter = std::find(names.begin(), names.end(), last);
            current = iter == names.end() ? names.front() : last;
            saved = Storage::loadNotebook(path(), canvas);
            if (!saved) {
                canvas = Canvas{};
                current = unusedName();
                ui.hint = "Could not read board. Opened a new board.";
            }
        }
        if (ui.hint.empty() && !std::filesystem::exists(data + "/guided", ec))
            ui.hint = guide;
        rebuildFull(RefreshKind::Full);
    }

    void resize(int w, int h) {
        finish();
        surface.resize(w, h);
        rebuildFull(RefreshKind::Full);
    }

    RefreshRequest consumeRefresh() {
        if (navigationPending)
            rebuildFull(RefreshKind::Fast);
        auto result = pending;
        pending.clear();
        return result;
    }

    bool forceSave() {
        if (guideRead) {
            std::ofstream(data + "/guided") << "1";
            guideRead = false;
        }
        if (canvas.dirty_flag || !saved) {
            if (!Storage::saveNotebook(path(), canvas)) {
                ui.panel = Controls::Panel::None;
                ui.hidden = false;
                ui.hint = "Save failed. Check free space and try again.";
                rebuildFull();
                return false;
            }
            saved = true;
            canvas.dirty_flag = false;
            std::ofstream(data + "/last-board") << current;
        }
        return true;
    }

    void onTick(int64_t now) {
        if (mode != Mode::Idle && mode != Mode::Ignore && mode != Mode::IgnorePalm)
            return;
        if (canvas.dirty_flag && now - lastInput >= 2000) {
            lastInput = now;
            forceSave();
        }
        if (expire && now >= expire) {
            expire = 0;
            ui.hint.clear();
            rebuildFull();
        }
    }

    void rebuildFull(RefreshKind kind = RefreshKind::Partial) {
        navigationPending = false;
        RectI full{0, 0, surface.width, surface.height};
        canvas.render(surface, full, mode == Mode::Ink || mode == Mode::Shape ? &stroke : nullptr);
        overlay();
        pending.merge(kind, full);
    }

    void onKey(int key, int64_t now) {
        if (mode != Mode::Idle)
            return;
        lastInput = now;
        if (key == 24)
            execute(art::Undo);
        if (key == 25)
            execute(art::Redo);
        if (key == 23)
            execute(art::Menu);
        if (key == 27)
            execute(ui.panel == Controls::Panel::None ? int(Controls::Leave) : -1);
    }

    void onPointerFrame(const std::vector<PointerSample> &frame, int64_t now) {
        const PointerSample *pen = nullptr, *first = nullptr, *second = nullptr;
        for (auto &p : frame) {
            if (!p.active)
                continue;
            if (WristGuard::isHardwareStylus(p)) {
                pen = &p;
                break;
            }
            if (!first)
                first = &p;
            else
                second = &p;
        }
        if (pen) {
            lastInput = now;
            if (!penDown) {
                if (mode == Mode::Ink || mode == Mode::Shape)
                    cancelPreview();
                else
                    finish();
                penDown = true;
                seenPen = true;
            }
            contact(*pen, true);
            return;
        }
        if (penDown) {
            lastInput = now;
            penDown = false;
            rejectUntil = now + 500;
            finish();
            if (first)
                mode = Mode::Ignore;
            return;
        }
        if (!first) {
            finish();
            return;
        }
        if (mode == Mode::Ignore || mode == Mode::Button)
            return;
        if (second) {
            if (now < rejectUntil)
                return;
            if (mode == Mode::Ink || mode == Mode::Shape)
                cancelPreview();
            if (mode == Mode::Erase) {
                for (auto &s : erased)
                    canvas.addStroke(std::move(s), false);
                erased.clear();
                cancelPreview();
            }
            lastInput = now;
            navigate({(first->x + second->x) * .5f, (first->y + second->y) * .5f},
                     std::hypot(first->x - second->x, first->y - second->y), Mode::Pinch);
            return;
        }
        if (mode == Mode::Pinch || mode == Mode::IgnorePalm)
            return;
        if (now < rejectUntil && ui.hit({first->x, first->y}) < 0)
            return;
        lastInput = now;
        contact(*first, false);
    }

    void suspend() {
        finish();
        penDown = false;
        forceSave();
    }

private:
    enum class Mode { Idle, Button, IgnorePalm, Ignore, Ink, Shape, Erase, Pan, Pinch };
    Mode mode = Mode::Idle;
    static constexpr auto guide =
        "Draw with the pen.  Drag two fingers to move.  Pinch to zoom.  Tap Fit to see all.";
    std::string data, current = "notebook_1";
    bool navigationPending = false, guideRead = false, saved = false, penDown = false, seenPen = false;
    int64_t lastInput = 0, rejectUntil = 0, expire = 0;
    Stroke stroke;
    std::vector<Stroke> erased;
    Surface8 background;
    RefreshRequest pending;
    Vec2 origin, last, anchor;
    float initialSpan = 1, initialZoom = 1;
    RectI preview;
    std::string path() const { return data + "/" + current + ".inkc"; }
    std::string unusedName() const {
        std::error_code ec;
        for (int i = 1;; ++i) {
            auto name = "notebook_" + std::to_string(i);
            if (name != current && !std::filesystem::exists(data + "/" + name + ".inkc", ec))
                return name;
        }
    }

    void overlay() {
        ui.draw(surface, canvas.camera.zoom, canvas.bg_template == TemplateType::DotGrid,
                current.starts_with("notebook_") ? "Board " + current.substr(9) : current.substr(0, 30));
    }

    void switchBoard(int action) {
        if (!forceSave())
            return;
        auto names = Storage::listNotebooks(data);
        Canvas next;
        std::string name;
        if (action == Controls::New)
            name = unusedName();
        else {
            auto it = std::find(names.begin(), names.end(), current);
            if (it == names.end() || names.size() < 2) {
                ui.hint = "Only one board. Choose New board to start another.";
                return;
            }
            int index = it - names.begin(), n = names.size();
            name = names[(index + n + (action == Controls::Next ? 1 : -1)) % n];
            if (!Storage::loadNotebook(data + "/" + name + ".inkc", next)) {
                ui.hint = "Could not open board.";
                return;
            }
        }
        canvas = std::move(next);
        current = name;
        saved = action != Controls::New;
        if (saved)
            std::ofstream(data + "/last-board") << current;
        else
            forceSave();
    }

    void execute(int action) {
        using Panel = Controls::Panel;
        if (ui.hint == guide)
            guideRead = true;
        bool hadHint = !ui.hint.empty();
        auto old = ui.panel;
        ui.panel = Panel::None;
        ui.hint.clear();
        expire = 0;
        if (ui.hidden && action == art::Menu) {
            ui.hidden = false;
            rebuildFull();
            return;
        }
        if (action >= 0 && action <= art::Move) {
            ui.tool = action;
            if (action == art::Line)
                ui.hint = "Drag from one end to the other.";
            if (action == art::Circle)
                ui.hint = "Drag from the center to the edge.";
            if (action == art::Move)
                ui.hint = "Drag to move. Tap Pen to draw again.";
            if (action == art::Erase)
                ui.hint = "Touch a stroke to erase it.";
            if (action == art::Brush)
                ui.hint = "Brush follows pen pressure.";
            if (old == Panel::None && ui.hint.empty() && !hadHint) {
                overlay();
                pending.merge(RefreshKind::Fast, {0, 0, surface.width, Controls::height});
                return;
            }
        } else
            switch (action) {
            case art::Menu:
                if (old != Panel::Menu)
                    ui.panel = Panel::Menu;
                break;
            case art::Zoom:
                if (old != Panel::Scale)
                    ui.panel = Panel::Scale;
                break;
            case art::Undo:
                canvas.undo();
                break;
            case art::Redo:
                canvas.redo();
                break;
            case art::Fit: {
                int top = ui.hidden ? 0 : Controls::height;
                canvas.fitContent(surface.width, surface.height - top, 70);
                canvas.camera.y -= top * .5f / canvas.camera.zoom;
                canvas.dirty_flag = true;
                break;
            }
            case Controls::Smaller:
            case Controls::Actual:
            case Controls::Larger:
                canvas.camera.zoomAt(surface.width * .5f, surface.height * .5f,
                                     action == Controls::Actual    ? 1 / canvas.camera.zoom
                                     : action == Controls::Smaller ? .8f
                                                                   : 1.25f);
                canvas.dirty_flag = true;
                if (action != Controls::Actual)
                    ui.panel = Panel::Scale;
                break;
            case Controls::Paper:
                canvas.bg_template =
                    canvas.bg_template == TemplateType::DotGrid ? TemplateType::Blank : TemplateType::DotGrid;
                canvas.dirty_flag = true;
                break;
            case Controls::Refresh:
                rebuildFull(RefreshKind::Full);
                return;
            case Controls::Guide:
                ui.hint = guide;
                break;
            case Controls::Hide:
                ui.hidden = true;
                break;
            case Controls::Previous:
            case Controls::New:
            case Controls::Next:
                switchBoard(action);
                break;
            case Controls::Export: {
                canvas.render(surface, {0, 0, surface.width, surface.height});
                auto base = data + "/" + current;
                bool ok =
                    Storage::exportSVG(base + ".svg", canvas) && Storage::exportPNG(base + ".png", surface);
                ui.hint = ok ? "Saved SVG and PNG in InkCanvas." : "Export failed.";
                expire = lastInput + 3000;
                break;
            }
            case Controls::Leave:
                if (forceSave() && on_exit_requested)
                    on_exit_requested();
                return;
            default:
                break;
            }
        rebuildFull();
    }

    void contact(const PointerSample &p, bool pen) {
        Vec2 pos{p.x, p.y};
        if (mode == Mode::Button || mode == Mode::Ignore)
            return;
        if (mode == Mode::Idle) {
            int action = ui.hit(pos);
            if (action >= 0 || ui.panel != Controls::Panel::None || (!ui.hidden && p.y < Controls::height)) {
                mode = Mode::Button;
                execute(action);
                return;
            }
            if (!pen && seenPen && ui.tool != art::Move) {
                mode = Mode::IgnorePalm;
                return;
            }
            if (ui.tool == art::Move) {
                navigate(pos, 1, Mode::Pan);
                return;
            }
            origin = last = pos;
            if (ui.tool == art::Erase || (p.tools & (kToolRubber | kBtnStylus)))
                mode = Mode::Erase;
            else {
                stroke = Stroke{};
                stroke.tool = ui.tool == art::Brush ? ToolType::Fountain : ToolType::Fineliner;
                stroke.base_width = ui.tool == art::Brush ? 6.f : 3.f;
                stroke.gray = 0;
                stroke.points.reserve(256);
                if (ui.tool == art::Line || ui.tool == art::Circle) {
                    mode = Mode::Shape;
                    background = surface;
                    preview = {};
                    return;
                }
                mode = Mode::Ink;
            }
        }
        if (mode == Mode::Pan) {
            navigate(pos, 1, Mode::Pan);
            return;
        }
        if (mode == Mode::Erase) {
            erase(pos);
            return;
        }
        if ((pos - last).lengthSq() < 1.5f && (mode == Mode::Shape || !stroke.points.empty()))
            return;
        if (mode == Mode::Shape)
            shape(pos);
        else
            ink(pos, p.pressure);
        last = pos;
    }

    void ink(Vec2 pos, int pressure) {
        auto &cam = canvas.camera;
        auto wp = cam.screenToWorld(pos.x, pos.y);
        StrokePoint pt{wp.x, wp.y, uint16_t(std::clamp(pressure, 0, 4095)), 0};
        float radius = strokePointRadius(stroke, pt, cam.zoom);
        float previous =
            stroke.points.empty() ? radius : strokePointRadius(stroke, stroke.points.back(), cam.zoom);
        stroke.points.push_back(pt);
        auto dirty = surface.drawCapsule(last.x, last.y, previous, pos.x, pos.y, radius, 0)
                         .expanded(2)
                         .clipped(surface.width, surface.height);
        if (dirty.y0 < Controls::height)
            overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    void shape(Vec2 pos) {
        if (!preview.empty())
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height, surface.width,
                                         8, preview);
        stroke.points.clear();
        auto append = [&](Vec2 s) {
            auto w = canvas.camera.screenToWorld(s.x, s.y);
            stroke.points.push_back({w.x, w.y, 2048, 0});
        };
        float radius = (pos - origin).length();
        if (radius >= 3) {
            if (ui.tool == art::Line) {
                append(origin);
                append(pos);
            } else {
                // Limit chord error even when the board is later magnified.
                int n = std::clamp(
                    int(std::ceil(5 * std::sqrt(radius * Camera::kMaxZoom / canvas.camera.zoom))), 32, 2048);
                for (int i = 0; i < n; ++i) {
                    float angle = 6.283185307f * i / n;
                    append(origin + Vec2{std::cos(angle), std::sin(angle)} * radius);
                }
                stroke.points.push_back(stroke.points.front());
            }
        }
        auto dirty = preview;
        preview = rasterizeStroke(surface, stroke, canvas.camera)
                      .expanded(2)
                      .clipped(surface.width, surface.height);
        dirty.include(preview);
        if (dirty.y0 < Controls::height)
            overlay();
        pending.merge(RefreshKind::Fast, dirty);
    }

    void erase(Vec2 pos) {
        auto &cam = canvas.camera;
        int steps = std::max(1, int(std::ceil((pos - last).length() / 12)));
        size_t count = erased.size();
        for (int i = 1; i <= steps; ++i) {
            Vec2 p = last + (pos - last) * (float(i) / steps);
            auto removed = canvas.eraseAt(cam.screenToWorld(p.x, p.y), 16 / cam.zoom, false);
            for (auto &s : removed)
                erased.push_back(std::move(s));
        }
        last = pos;
        if (count != erased.size())
            rebuildFull(RefreshKind::Fast);
    }

    void navigate(Vec2 center, float distance, Mode type) {
        auto &cam = canvas.camera;
        if (mode != type) {
            mode = type;
            initialSpan = std::max(1.f, distance);
            initialZoom = cam.zoom;
            anchor = cam.screenToWorld(center.x, center.y);
            return;
        }
        cam.zoom = std::clamp(initialZoom * distance / initialSpan, Camera::kMinZoom, Camera::kMaxZoom);
        cam.x = anchor.x - center.x / cam.zoom;
        cam.y = anchor.y - center.y / cam.zoom;
        canvas.dirty_flag = true;
        // InkView can batch many samples per event. Present only the final camera.
        navigationPending = true;
    }

    void cancelPreview() {
        mode = Mode::Idle;
        stroke = {};
        rebuildFull(RefreshKind::Fast);
    }

    void finish() {
        Mode done = mode;
        mode = Mode::Idle;
        if (done == Mode::IgnorePalm || done == Mode::Idle || done == Mode::Button || done == Mode::Ignore)
            return;
        if (done == Mode::Erase) {
            canvas.recordErasure(std::move(erased));
            erased.clear();
        }
        if (done == Mode::Ink || done == Mode::Shape) {
            if (!stroke.points.empty())
                canvas.addStroke(std::move(stroke));
            if (done == Mode::Shape)
                ui.tool = art::Pen;
        }
        if (ui.hint == guide)
            guideRead = true;
        bool settle = done != Mode::Ink || !ui.hint.empty();
        ui.hint.clear();
        expire = 0;
        if (settle)
            rebuildFull();
    }
};
} // namespace inkcanvas
