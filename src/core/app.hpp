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
        if (k == RefreshKind::None || r.empty())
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

    std::function<void(const std::string &)> requestTitle;
    void setTitle(std::string value) {
        for (char &c : value)
            if (static_cast<unsigned char>(c) < 32)
                c = ' ';
        auto start = value.find_first_not_of(' ');
        if (start == std::string::npos)
            return;
        value = value.substr(start, value.find_last_not_of(' ') - start + 1);
        std::string file = data + "/" + current + ".title";
        std::ofstream out(file + ".tmp");
        out << value;
        out.close();
        std::error_code ec;
        if (out)
            std::filesystem::rename(file + ".tmp", file, ec);
        if (!out || ec) {
            ui.panel = Controls::Panel::None;
            ui.hint = "Could not save title.";
        } else if (ui.panel == Controls::Panel::Menu)
            listNotes();
        rebuildFull();
    }

    void init(int w, int h, const std::string &dir) {
        data = dir;
        int savedWidth;
        if (std::ifstream(data + "/ink-width") >> savedWidth && savedWidth >= Controls::minWidth &&
            savedWidth <= Controls::maxWidth)
            ui.halfPixels = savedWidth;
        surface.resize(w, h);
        std::error_code ec;
        std::filesystem::create_directories(data, ec);
        seenPen = std::filesystem::exists(data + "/digitizer", ec);
        ui.fingers = !seenPen;
        bool enabled;
        if (std::ifstream(data + "/finger-drawing") >> enabled) {
            fingerPreference = true;
            ui.fingers = enabled;
        }
        if (std::ifstream(data + "/brush-eraser") >> enabled)
            ui.brushErase = enabled;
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
        if (ui.hint.empty() && !std::filesystem::exists(data + "/dock-guide", ec))
            ui.hint = guide;
        rebuildFull(RefreshKind::Full);
    }

    void resize(int w, int h) {
        finish();
        clearAnchor();
        surface.resize(w, h);
        rebuildFull(RefreshKind::Full);
    }

    bool idle() const { return mode == Mode::Idle; }
    RefreshRequest consumeRefresh() {
        // InkView sends multiple positions per event. Only the newest shape
        // preview can reach the display. Never skip freehand samples.
        previewShape(lastInput);
        if (mode == Mode::Erase)
            paintErasure();
        if (navigationPending && lastInput >= nextPan)
            presentNavigation();
        auto result = pending;
        pending.clear();
        return result;
    }

    bool forceSave() {
        if (rememberPen) {
            std::ofstream(data + "/digitizer") << "1";
            rememberPen = false;
        }
        if (guideRead) {
            std::ofstream(data + "/dock-guide") << "1";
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
        previewShape(now);
        if (navigationPending && now >= nextPan)
            presentNavigation();
        if ((mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase || mode == Mode::Pan) &&
            ui.hidden && cornerHold && now - downTime >= 650) {
            cancelPreview();
            mode = Mode::Button;
            execute(art::Menu);
            return;
        }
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
        awaitingEnd = false;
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
            toggleTools();
        if (key == 27 && awaitingEnd) {
            clearAnchor();
            return;
        }
        if (key == 27)
            execute(ui.panel == Controls::Panel::None ? int(Controls::Leave) : -1);
    }

    void onPointerFrame(const std::vector<PointerSample> &frame, int64_t now) {
        int touches = 0;
        const PointerSample *pen = nullptr, *first = nullptr, *second = nullptr;
        for (auto &p : frame) {
            if (!p.active)
                continue;
            if (WristGuard::isHardwareStylus(p)) {
                pen = &p;
                break;
            }
            ++touches;
            if (!first)
                first = &p;
            else
                second = &p;
        }
        if (pen) {
            lastInput = now;
            if (!penDown) {
                if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                    cancelPreview();
                else if (mode == Mode::Pinch && !moved)
                    mode = Mode::Idle;
                else
                    finish();
                penDown = true;
                if (!seenPen && pen->dev == InputDevKind::Digitizer)
                    rememberPen = true;
                seenPen = true;
                if (!fingerPreference)
                    ui.fingers = false;
            }
            contact(*pen, true);
            return;
        }
        if (penDown) {
            lastInput = now;
            penDown = false;
            rejectUntil = now + 180;
            if (mode == Mode::TouchButton && !first)
                releaseButton(now);
            else
                finish();
            if (first)
                mode = Mode::Ignore;
            return;
        }
        if (!first) {
            if (mode == Mode::IgnorePalm && now - downTime <= 220 && (last - origin).lengthSq() < 100 &&
                ui.hidden) {
                mode = Mode::Idle;
                toggleTools();
                return;
            }
            if (mode == Mode::TouchButton) {
                releaseButton(now);
                return;
            }
            if (mode == Mode::Pinch && !moved && now - downTime <= 320) {
                mode = Mode::Idle;
                toggleTools();
            } else
                finish();
            return;
        }
        if (mode == Mode::Ignore || mode == Mode::Button)
            return;
        // A palm that landed during writing cannot become a gesture by waiting.
        if (now < rejectUntil || touches > 2) {
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                cancelPreview();
            else
                finish();
            mode = Mode::Ignore;
            return;
        }
        if (second) {
            if (mode == Mode::Sliding) {
                finish();
                mode = Mode::Ignore;
                return;
            }
            clearAnchor();
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                cancelPreview();
            float span = std::hypot(first->x - second->x, first->y - second->y);
            if (mode != Mode::Pinch && (span < 28 || (mode == Mode::IgnorePalm && now - downTime > 420))) {
                finish();
                mode = Mode::Ignore;
                return;
            }
            lastInput = now;
            navigate({(first->x + second->x) * .5f, (first->y + second->y) * .5f}, span, Mode::Pinch);
            return;
        }

        // A one-finger alternative works even on single-pointer firmware.
        // Never intercept freehand ink, a pen, or a settings interaction.
        if (mode == Mode::IgnorePalm || mode == Mode::DockSwipe ||
            (mode == Mode::TouchButton && ui.panel == Controls::Panel::None)) {
            last = {first->x, first->y};
            auto d = last - origin;
            if (inHistoryBand(origin.y) && now - downTime <= 650) {
                if (std::abs(d.y) > 85) {
                    mode = Mode::Ignore;
                    return;
                }
                if (std::abs(d.x) >= 104 && std::abs(d.x) > std::abs(d.y) * 2) {
                    historyStep(d.x);
                    return;
                }
                if (mode == Mode::TouchButton && std::abs(d.x) > 25)
                    mode = Mode::DockSwipe;
            }
            if (mode == Mode::DockSwipe)
                return;
        }
        if (mode == Mode::Pinch || mode == Mode::IgnorePalm)
            return;
        lastInput = now;
        contact(*first, false);
    }

    void suspend() {
        finish();
        clearAnchor();
        penDown = false;
        forceSave();
    }

private:
    enum class Mode { Idle, Sliding, Button, TouchButton, DockSwipe, IgnorePalm, Ignore, Ink, Shape, Erase, Pan, Pinch };
    Mode mode = Mode::Idle;
    static constexpr auto guide = "Tap bottom center for tools. Use the gear for width and paper.";
    std::string data, current = "notebook_1";
    bool navigationPending = false, guideRead = false, saved = false, penDown = false, seenPen = false;
    int64_t lastInput = 0, rejectUntil = 0, expire = 0;
    Stroke stroke;
    bool fingerPreference = false;
    Canvas::Erasure erasure;
    Surface8 background;
    RefreshRequest pending;
    Vec2 origin, last, anchor, gestureStart;
    int64_t downTime = 0;
    bool historySwipe = false;
    bool moved = false, cornerHold = false, rememberPen = false;
    int touchAction = -1;
    int64_t nextPan = 0;
    void releaseButton(int64_t now) {
        mode = Mode::Idle;
        if (now - downTime < 650)
            execute(touchAction);
    }
    void adjustWidth(float x) {
        int value = ui.widthAt(x, surface.width);
        if (value == ui.halfPixels)
            return;
        ui.halfPixels = value;
        ui.drawWidth(surface);
        pending.merge(RefreshKind::Fast, ui.widthArea(surface));
    }
    void toggleTools() { execute(ui.hidden ? int(art::Menu) : int(Controls::Hide)); }
    float initialSpan = 1, initialZoom = 1;
    RectI preview, eraseDirty;
    bool shapePending = false;
    int64_t nextPreview = 0;

    bool awaitingEnd = false;
    Vec2 startPoint;
    void clearAnchor() {
        if (!awaitingEnd)
            return;
        restorePreview();
        pending.merge(RefreshKind::Fast, preview);
        preview = {};
        awaitingEnd = false;
    }
    std::string path() const { return data + "/" + current + ".inkc"; }
    std::string unusedName() const {
        std::error_code ec;
        for (int i = 1;; ++i) {
            auto name = "notebook_" + std::to_string(i);
            if (name != current && !std::filesystem::exists(data + "/" + name + ".inkc", ec))
                return name;
        }
    }

    void overlay() { ui.draw(surface, canvas.camera.zoom, canvas.bg_template, current); }

    std::string title(const std::string &id) const {
        std::string text;
        std::getline(std::ifstream(data + "/" + id + ".title"), text);
        if (!text.empty())
            return text;
        return id.starts_with("notebook_") ? "Note " + id.substr(9) : id;
    }

    void listNotes() {
        ui.notes.clear();
        ui.page = 0;
        for (auto &id : Storage::listNotebooks(data)) {
            if (id == current)
                ui.page = ui.notes.size() / Controls::pageSize;
            ui.notes.push_back({id, title(id)});
        }
    }

    void switchBoard(const std::string &name, bool create) {
        if (!forceSave())
            return;
        Canvas next;
        std::string target = data + "/" + name + ".inkc";
        bool ok = create ? Storage::saveNotebook(target, next) : Storage::loadNotebook(target, next);
        if (!ok) {
            ui.hint = create ? "Could not create note." : "Could not read note.";
            return;
        }
        canvas = std::move(next);
        current = name;
        saved = true;
        ui.tool = art::Pen;
        std::ofstream(data + "/last-board") << current;
        if (create && requestTitle)
            requestTitle("");
        else if (create)
            ui.hint = "Saved as " + title(current) + ". Keyboard unavailable.";
    }

    void execute(int action) {
        if (awaitingEnd) {
            clearAnchor();
            if (action == art::Undo || action == ui.tool)
                return;
        }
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
        if (action >= Controls::Note) {
            int index = action - Controls::Note;
            if (index < int(ui.notes.size()) && ui.notes[index].id != current)
                switchBoard(ui.notes[index].id, false);
        } else if (action == art::Gear) {
            if (old != Panel::Settings)
                ui.panel = Panel::Settings;
        } else if (action >= Controls::Paper && action < Controls::Paper + 5) {
            canvas.bg_template = TemplateType(action - Controls::Paper);
            canvas.dirty_flag = true;
        } else if (action >= 0 && action <= art::Move) {
            ui.tool = action;
            if (action == art::Brush)
                ui.hint = "Brush follows pen pressure.";
            if (old == Panel::None && ui.hint.empty() && !hadHint) {
                overlay();
                pending.merge(RefreshKind::Fast,
                              {0, surface.height - Controls::height, surface.width, surface.height});
                return;
            }
        } else
            switch (action) {
            case art::Menu:
                if (old != Panel::Menu && forceSave()) {
                    listNotes();
                    ui.panel = Panel::Menu;
                }
                break;
            case art::Zoom:
                if (old != Panel::Scale)
                    ui.panel = Panel::Scale;
                break;
            case Controls::Fingers:
            case Controls::WholeErase:
            case Controls::BrushErase:
                if (action == Controls::Fingers) {
                    fingerPreference = true;
                    ui.fingers = !ui.fingers;
                    std::ofstream(data + "/finger-drawing") << ui.fingers;
                } else {
                    ui.brushErase = action == Controls::BrushErase;
                    std::ofstream(data + "/brush-eraser") << ui.brushErase;
                }
                ui.panel = Panel::Settings;
                overlay();
                pending.merge(RefreshKind::Fast, {surface.width / 2 - 500, surface.height - Controls::height - 890,
                                                 surface.width / 2 + 500, surface.height - Controls::height - 710});
                return;
            case art::Undo:
            case art::Redo: {
                bool redo = action == art::Redo;
                auto bounds = canvas.historyBounds(redo);
                bool changed = redo ? canvas.redo() : canvas.undo();
                if (old != Panel::None || hadHint || (changed && bounds.empty()))
                    break;
                if (changed) {
                    auto dirty = screenBounds(bounds);
                    canvas.render(surface, dirty);
                    if (!ui.hidden && dirty.y1 > surface.height - Controls::height)
                        overlay();
                    pending.merge(RefreshKind::Fast, dirty);
                }
                return;
            }
            case art::Fit: {
                int dock = ui.hidden ? 0 : Controls::height;
                canvas.fitContent(surface.width, surface.height - dock, 70);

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
            case Controls::Rename:
                ui.panel = Panel::Menu;
                if (requestTitle)
                    requestTitle(title(current));
                else {
                    ui.panel = Panel::None;
                    ui.hint = "Keyboard unavailable.";
                }
                break;
            case Controls::Refresh:
                rebuildFull(RefreshKind::Full);
                return;
            case Controls::Guide:
                ui.hint = "Two fingers: tap for tools. Swipe top or bottom: left undo, right redo.";
                break;
            case Controls::Hide:
                ui.hidden = true;
                break;
            case Controls::Previous:
            case Controls::Next:
                ui.page += action == Controls::Previous ? -1 : 1;
                ui.panel = Panel::Menu;
                break;
            case Controls::New:
                switchBoard(unusedName(), true);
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
                if (old != Panel::ConfirmExit) {
                    ui.panel = Panel::ConfirmExit;
                    break;
                }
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
        if (mode == Mode::Sliding) {
            adjustWidth(pos.x);
            return;
        }
        if (mode == Mode::TouchButton) {
            if ((pos - origin).lengthSq() > 625)
                mode = Mode::Ignore;
            return;
        }
        if (mode == Mode::Idle) {
            downTime = lastInput;
            int action = ui.hit(pos);
            if (action >= 0 || ui.panel != Controls::Panel::None ||
                (!ui.hidden && p.y >= surface.height - Controls::height)) {
                if (action == Controls::Slider) {
                    mode = Mode::Sliding;
                    adjustWidth(pos.x);
                } else {
                    origin = pos;
                    mode = Mode::TouchButton;
                    touchAction = action;
                }
                return;
            }
            if (!pen && !ui.fingers && ui.tool != art::Move) {
                origin = last = pos;
                mode = Mode::IgnorePalm;
                return;
            }
            if (awaitingEnd && !(p.tools & (kToolRubber | kBtnStylus))) {
                clearAnchor();
                origin = startPoint;
                last = pos;
                mode = Mode::Shape;
                shapePending = true;
                cornerHold = false;
                nextPreview = lastInput + 50;
                return;
            }
            clearAnchor();
            origin = last = pos;
            cornerHold = ui.hidden && pos.x < 100 && pos.y > surface.height - 100;
            if (ui.tool == art::Move) {
                navigate(pos, 1, Mode::Pan);
                return;
            }

            if (ui.tool == art::Erase || (p.tools & (kToolRubber | kBtnStylus)))
                mode = Mode::Erase;
            else {
                stroke = Stroke{};
                stroke.tool = ui.tool == art::Brush ? ToolType::Fountain : ToolType::Fineliner;
                stroke.base_width = ui.inkWidth();
                stroke.gray = 0;
                stroke.points.reserve(256);
                if (ui.tool == art::Line || ui.tool == art::Circle) {
                    mode = Mode::Shape;
                    background = surface;
                    preview = {};
                    shapePending = false;
                    nextPreview = 0;
                    return;
                }
                mode = Mode::Ink;
            }
        }
        if (cornerHold && (pos - origin).lengthSq() > 64)
            cornerHold = false;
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
        if (mode == Mode::Shape) {
            shapePending = true;
        } else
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
        if (!ui.hidden && dirty.y1 > surface.height - Controls::height)
            overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    void restorePreview() {
        if (!preview.empty())
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height, surface.width,
                                         8, preview);
    }

    // Keep a complete outline on screen. Cap large refreshes so a backlog
    // of obsolete waveforms cannot delay the final pen position.
    void previewShape(int64_t now) {
        if (mode != Mode::Shape || !shapePending || now < nextPreview)
            return;
        if (preview.empty() && (last - origin).lengthSq() < 9)
            return;
        shape(last);
        shapePending = false;
        int area = preview.width() * preview.height();
        nextPreview = now + (area > 500000 ? 110 : area > 100000 ? 75 : 50);
    }

    void drawCursor(Vec2 pos) {
        restorePreview();
        RectI dirty = preview;
        int x = std::lround(pos.x), y = std::lround(pos.y);
        preview = RectI{x - 15, y - 15, x + 16, y + 16}.clipped(surface.width, surface.height);
        surface.fillRect(x - 12, y - 1, x + 13, y + 2, 0);
        surface.fillRect(x - 1, y - 12, x + 2, y + 13, 0);
        dirty.include(preview);
        if (!ui.hidden && dirty.y1 > surface.height - Controls::height)
            overlay();
        pending.merge(RefreshKind::Fast, dirty);
    }

    void shape(Vec2 pos) {
        restorePreview();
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
        if (!ui.hidden && dirty.y1 > surface.height - Controls::height)
            overlay();
        pending.merge(RefreshKind::Fast, dirty);
    }

    RectI screenBounds(const RectF &bounds) const {
        if (bounds.empty())
            return {};
        auto a = canvas.camera.worldToScreen(bounds.x0, bounds.y0);
        auto b = canvas.camera.worldToScreen(bounds.x1, bounds.y1);
        return RectI{int(a.x) - 4, int(a.y) - 4, int(b.x) + 5, int(b.y) + 5}
            .clipped(surface.width, surface.height);
    }

    void erase(Vec2 pos) {
        auto &cam = canvas.camera;
        int steps = std::max(1, int(std::ceil((pos - last).length() / (ui.brushErase ? 6 : 12))));
        for (int i = 1; i <= steps; ++i) {
            Vec2 p = last + (pos - last) * (float(i) / steps);
            auto bounds = canvas.eraseSample(erasure, cam.screenToWorld(p.x, p.y), 16 / cam.zoom, ui.brushErase);
            eraseDirty.include(screenBounds(bounds));
        }
        last = pos;
    }

    void paintErasure() {
        if (eraseDirty.empty())
            return;
        canvas.render(surface, eraseDirty);
        if (!ui.hidden && eraseDirty.y1 > surface.height - Controls::height)
            overlay();
        pending.merge(RefreshKind::Fast, eraseDirty);
        eraseDirty = {};
    }

    Camera renderedCamera;

    // Reuse the overlapping pixels above the toolbar. Render only exposed
    // strips from the spatial index. Correct fractional offsets on release.
    void presentNavigation() {
        auto &cam = canvas.camera;
        int w = surface.width, h = surface.height - (ui.hidden ? 0 : Controls::height);
        nextPan = lastInput + 35;
        int dx = std::lround((renderedCamera.x - cam.x) * cam.zoom);
        int dy = std::lround((renderedCamera.y - cam.y) * cam.zoom);
        if (ui.panel != Controls::Panel::None || !ui.hint.empty() || renderedCamera.zoom != cam.zoom ||
            std::abs(dx) >= w / 2 || std::abs(dy) >= h / 2) {
            rebuildFull(RefreshKind::Fast);
            renderedCamera = cam;
            return;
        }
        navigationPending = false;
        if (!dx && !dy)
            return;
        auto *pixels = surface.pixels.data();
        int left = std::max(0, dx), top = std::max(0, dy);
        for (int i = 0; i < h - std::abs(dy); ++i) {
            int y = dy > 0 ? h - 1 - i : top + i;
            auto *dst = pixels + y * w + left;
            std::memmove(dst, dst - dy * w - dx, w - std::abs(dx));
        }
        if (dx)
            canvas.render(surface, dx > 0 ? RectI{0, 0, dx, h} : RectI{w + dx, 0, w, h});
        if (dy)
            canvas.render(surface, dy > 0 ? RectI{0, 0, w, dy} : RectI{0, h + dy, w, h});
        if (!ui.hidden)
            overlay();
        renderedCamera.x -= dx / cam.zoom;
        renderedCamera.y -= dy / cam.zoom;
        pending.merge(RefreshKind::Fast, {0, 0, w, h});
    }

    bool inHistoryBand(float y) const {
        int band = std::min(400, surface.height / 4);
        return y < band || y >= surface.height - band;
    }

    void historyStep(float dx) {
        mode = Mode::Ignore; // Consume the remainder, including a staggered lift.
        execute(dx < 0 ? art::Undo : art::Redo);
    }

    void navigate(Vec2 center, float distance, Mode type) {
        auto &cam = canvas.camera;
        if (mode != type) {
            mode = type;
            if (navigationPending)
                presentNavigation();
            renderedCamera = cam;
            nextPan = 0;
            historySwipe = type == Mode::Pinch && inHistoryBand(center.y) && ui.panel == Controls::Panel::None;
            gestureStart = center;
            moved = false;
            downTime = lastInput;
            initialSpan = std::max(1.f, distance);
            initialZoom = cam.zoom;
            anchor = cam.screenToWorld(center.x, center.y);
            return;
        }
        if (type == Mode::Pinch && historySwipe) {
            auto d = center - gestureStart;
            // The controller can report one finger moving before the other.
            // Allow transient span changes until the direction is clear.
            float x = std::abs(d.x), y = std::abs(d.y);
            float spread = std::abs(distance - initialSpan);
            if (y <= 100 && (y < 42 || x > y * 1.25f) && spread <= std::max(72.f, x * 2.2f)) {
                if (x >= 76 && x > y * 1.35f && spread < x * 1.3f)
                    historyStep(d.x);
                if (x > 14 || y > 14 || spread > 20)
                    moved = true;
                return;
            }
        }
        historySwipe = false;
        float change = std::abs(distance - initialSpan);
        if (!moved && (center - gestureStart).lengthSq() < 81 && change < 12)
            return;
        moved = true;
        if (change < 10)
            distance = initialSpan;
        cam.zoom = std::clamp(initialZoom * distance / initialSpan, Camera::kMinZoom, Camera::kMaxZoom);
        cam.x = anchor.x - center.x / cam.zoom;
        cam.y = anchor.y - center.y / cam.zoom;
        canvas.dirty_flag = true;
        // InkView can batch many samples per event. Present only the final camera.
        navigationPending = true;
    }

    void cancelPreview() {
        RectI dirty;
        if (mode == Mode::Ink) {
            stroke.recomputeBounds();
            dirty = screenBounds(stroke.bounds);
        } else if (mode == Mode::Shape)
            dirty = preview;
        else
            dirty = {0, 0, surface.width, surface.height};
        eraseDirty = {};
        shapePending = false;
        canvas.cancelErasure(erasure);
        mode = Mode::Idle;
        stroke = {};
        if (!dirty.empty()) {
            canvas.render(surface, dirty);
            if (!ui.hidden || !ui.hint.empty())
                overlay();
            pending.merge(RefreshKind::Fast, dirty);
        }
    }

    void finish() {
        Mode done = mode;
        mode = Mode::Idle;
        if (done == Mode::Sliding) {
            std::ofstream(data + "/ink-width") << ui.halfPixels;
            return;
        }
        if (done == Mode::TouchButton || done == Mode::DockSwipe || done == Mode::IgnorePalm || done == Mode::Idle ||
            done == Mode::Button || done == Mode::Ignore)
            return;
        if (ui.hidden && origin.y > surface.height - 64 && origin.x > 100 && origin.x < surface.width - 100 &&
            lastInput - downTime < 300 && (last - origin).lengthSq() < 25 &&
            ((done == Mode::Ink && stroke.points.size() == 1) || (done == Mode::Pan && !moved) ||
             (done == Mode::Shape && !shapePending && stroke.points.empty()) || done == Mode::Erase)) {
            if (done == Mode::Erase)
                cancelPreview();
            stroke = {};
            toggleTools();
            return;
        }
        if ((done == Mode::Pinch || done == Mode::Pan) && !moved)
            return;
        if (done == Mode::Shape && !shapePending && stroke.points.empty() && preview.empty()) {
            // A tap selects the first endpoint without creating an undo entry.
            startPoint = origin;
            awaitingEnd = true;
            drawCursor(origin);
            return;
        }
        if (done == Mode::Shape && shapePending) {
            shape(last);
            shapePending = false;
        }
        if (done == Mode::Erase) {
            paintErasure();
            canvas.finishErasure(erasure);
        }

        if (done == Mode::Ink || done == Mode::Shape) {
            if (!stroke.points.empty())
                canvas.addStroke(std::move(stroke));
            if (done == Mode::Shape)
                ui.tool = art::Pen;
        }
        if (ui.hint == guide)
            guideRead = true;
        // Dismiss onboarding without replaying the whole board after the first stroke.
        bool settle = done == Mode::Pan || done == Mode::Pinch;
        if (settle && navigationPending && renderedCamera.zoom == canvas.camera.zoom)
            presentNavigation();
        if (settle && !navigationPending && ui.hint.empty() && renderedCamera.zoom == canvas.camera.zoom &&
            renderedCamera.x == canvas.camera.x && renderedCamera.y == canvas.camera.y) {
            pending.merge(RefreshKind::Partial,
                          {0, 0, surface.width, surface.height - (ui.hidden ? 0 : Controls::height)});
            return;
        }
        bool dismissHint = !settle && !ui.hint.empty();
        ui.hint.clear();
        expire = 0;
        if (done == Mode::Shape && !ui.hidden) {
            overlay();
            pending.merge(RefreshKind::Fast,
                          {0, surface.height - Controls::height, surface.width, surface.height});
        }
        if (settle)
            rebuildFull();
        else if (dismissHint) {
            int bottom = surface.height - (ui.hidden ? 0 : Controls::height);
            RectI strip{0, bottom - 140, surface.width, bottom};
            canvas.render(surface, strip);
            if (!ui.hidden)
                overlay();
            pending.merge(RefreshKind::Partial, strip);
        }
    }
};
} // namespace inkcanvas
