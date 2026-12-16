#pragma once

#include "canvas.hpp"
#include "controls.hpp"
#include "rasterizer.hpp"
#include "storage.hpp"
#include "wrist_guard.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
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
    std::function<void(const std::string &)> requestLabel;
    std::function<void()> presentLoading;
    void setLabel(std::string value) {
        if (value.find_first_not_of(" ") == std::string::npos) {
            rebuildFull();
            return;
        }
        // The reader keyboard lacks dedicated mathematical keys.
        for (auto [input, symbol] : std::initializer_list<std::pair<std::string_view,std::string_view>>{
                 {"^2","²"}, {"^3","³"}, {"+/-","±"}, {"<=","≤"}, {">=","≥"}, {"!=","≠"},
                 {"->","→"}, {"\\pi","π"}, {"\\sqrt","√"}, {"\\theta","θ"}, {"\\sum","∑"}}) {
            for (size_t pos = 0; (pos = value.find(input, pos)) != std::string::npos; pos += symbol.size())
                value.replace(pos, input.size(), symbol);
        }
        auto img = labelBitmap(value);
        if (!img) {
            ui.hint = "Unsupported symbol or label too long.";
        } else if (placing()) {
            draft.text = value;
            draft.bitmap = img;
            ui.hint.clear();
        } else {
            startDraft({{}, 1, value, img}, canvas.items.size());
        }
        rebuildFull();
    }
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

    using Input = Controls::Input;

    void init(int w, int h, const std::string &dir) {
        data = dir;
        int savedWidth;
        if (std::ifstream(data + "/ink-width") >> savedWidth && savedWidth >= Controls::minWidth &&
            savedWidth <= Controls::maxWidth)
            ui.halfPixels = savedWidth;
        surface.resize(w, h);
        ui.layout.resize(w,h);
        std::error_code ec;
        std::filesystem::create_directories(data, ec);
        seenPen = std::filesystem::exists(data + "/digitizer", ec);
        ui.input = seenPen ? Input::Gestures : Input::Draw;
        int choice;
        if (std::ifstream(data + "/finger-drawing") >> choice && choice >= 0 && choice <= 2) {
            fingerPreference = true;
            ui.input = static_cast<Input>(choice);
            // Do not lock out readers which supply only a generic pointer.
            if (!seenPen && ui.input == Input::Pen) {
                ui.input = Input::Gestures;
                fingerPreference = false;
            }
        }
        bool enabled;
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
        ui.layout.resize(w,h);
        rebuildFull(RefreshKind::Full);
    }

    bool idle() const { return mode == Mode::Idle; }
    RefreshRequest consumeRefresh() {
        // InkView sends multiple positions per event. Only the newest shape
        // preview can reach the display. Never skip freehand samples.
        if (placing() && draftMoved && lastInput >= nextDraft) paintDraft();
        previewShape(lastInput);
        if (mode == Mode::Erase && lastInput >= nextErase)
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
        if (placing() && draftMoved && now >= nextDraft) paintDraft();
        previewShape(now);
        if (mode == Mode::Erase && now >= nextErase)
            paintErasure();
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
        canvas.render(surface, full, mode == Mode::Ink || mode == Mode::Shape ? &stroke : nullptr,
                      placing() ? int(draftIndex) : -1);
        if (placing()) {
            background = surface;
            lastDraft = {};
            paintDraft();
        }
        overlay();
        pending.merge(kind, full);
    }

    void onKey(int key, int64_t now) {
        if (mode != Mode::Idle)
            return;
        lastInput = now;
        if (placing() || ui.panel == Controls::Panel::Pick) {
            if (key == 27) execute(Controls::Cancel);
            return;
        }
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
            // Prefer a real digitizer regardless of slot order. Pressure
            // alone is ambiguous on a device with a known pen channel.
            if (p.dev == InputDevKind::Digitizer) {
                pen = &p;
                break;
            }
            if (WristGuard::explicitStylus(p) || (!seenPen && WristGuard::isHardwareStylus(p))) {
                if (!pen || WristGuard::explicitStylus(p)) pen = &p;
                continue;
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
                if (!seenPen && WristGuard::explicitStylus(*pen)) {
                    rememberPen = seenPen = true;
                    if (!fingerPreference)
                        ui.input = Input::Gestures;
                }
            }
            contact(*pen, true);
            return;
        }
        if (penDown) {
            lastInput = now;
            penDown = false;
            rejectUntil = now + 180;
            // The pen owns its entire interaction, including release.
            // A resting hand must not cancel a deliberate toolbar tap.
            waitForClear = first != nullptr;
            if (mode == Mode::TouchButton)
                releaseButton(now);
            else
                finish();
            return;
        }

        if (!first)
            waitForClear = false;
        if (waitForClear)
            return;

        // A single, stationary tap at the bottom center reveals the dock.
        // Never reinterpret a split palm or a tap elsewhere as this shortcut.
        if (mode == Mode::Reveal) {
            if (!first) {
                mode = Mode::Idle;
                if (now - downTime <= 450)
                    toggleTools();
            } else if (second || (Vec2{first->x, first->y} - origin).lengthSq() > 625) {
                mode = Mode::Ignore;
            }
            return;
        }
        if (first && !second && mode == Mode::Idle && ui.hidden && now >= rejectUntil &&
            first->y >= surface.height - ui.dockHeight() &&
            std::abs(first->x - surface.width * .5f) <= surface.width * .13f) {
            origin = {first->x, first->y};
            downTime = now;
            mode = Mode::Reveal;
            return;
        }
        // Keep a finger route to Settings even if Pen only was selected.
        // All other canvas and toolbar contacts stay blocked in this mode.
        if (first && ui.input == Input::Pen && mode == Mode::Idle) {
            int hit = ui.hit({first->x, first->y});
            if (second || (hit != art::Gear && ui.panel != Controls::Panel::Settings)) {
                waitForClear = true;
                return;
            }
        }
        if (!first) {
            if (mode == Mode::TouchButton) {
                releaseButton(now);
                return;
            }
            if (ui.input == Input::Draw && mode == Mode::Pinch && !moved && now - downTime <= 320) {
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
            if (mode == Mode::Sliding || ui.input == Input::Pen || ui.panel != Controls::Panel::None) {
                finish();
                mode = Mode::Ignore;
                return;
            }
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                cancelPreview();
            float span = std::hypot(first->x - second->x, first->y - second->y);
            float minimumSpan = ui.input == Input::Gestures ? std::clamp(surface.width * .075f, 68.f, 110.f) : 28.f;
            if (mode != Mode::Pinch && (span < minimumSpan || (mode == Mode::IgnorePalm && now - downTime > 420))) {
                finish();
                mode = Mode::Ignore;
                return;
            }
            if (mode != Mode::Pinch) {
                firstStart = {first->x, first->y};
                secondStart = {second->x, second->y};
            } else if (ui.input == Input::Gestures && !moved && !historySwipe) {
                // A fixed contact and a jumping second point often come from
                // one resting hand. Require motion at both initial locations
                // or sustained motion for a pinch with one anchored finger.
                Vec2 a{first->x, first->y}, b{second->x, second->y};
                float still = std::min({(a-firstStart).lengthSq(), (b-firstStart).lengthSq(),
                                        (a-secondStart).lengthSq(), (b-secondStart).lengthSq()});
                if (still < 36 && now - downTime < 90)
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
        penDown = waitForClear = false;
        forceSave();
    }

private:
    enum class Mode { Idle, Reveal, DragItem, Sliding, Button, TouchButton, DockSwipe, IgnorePalm, Ignore, Ink, Shape, Erase, Pan, Pinch };
    Mode mode = Mode::Idle;
    static constexpr auto guide = "Tap bottom center for tools. Use the gear for width and paper.";
    std::string data, current = "notebook_1";
    bool navigationPending = false, guideRead = false, saved = false, penDown = false, seenPen = false;
    int64_t lastInput = 0, rejectUntil = 0, expire = 0;
    Stroke stroke;
    bool fingerPreference = false, waitForClear = false;
    Canvas::Erasure erasure;
    Surface8 background;
    RefreshRequest pending;
    Vec2 origin, last, anchor, gestureStart, firstStart, secondStart;
    int64_t downTime = 0;
    bool historySwipe = false;
    bool moved = false, cornerHold = false, rememberPen = false;
    int touchAction = -1;
    int64_t nextPan = 0, nextErase = 0;
    void releaseButton(int64_t now) {
        mode = Mode::Idle;
        if (now - downTime < 650)
            execute(touchAction);
    }
    void adjustWidth(float x) {
        int value = ui.widthAt(x);
        if (value == ui.halfPixels)
            return;
        ui.halfPixels = value;
        ui.drawWidth(surface);
        pending.merge(RefreshKind::Fast, ui.widthArea());
    }
    void toggleTools() { execute(ui.hidden ? int(art::Menu) : int(Controls::Hide)); }
    float initialSpan = 1, initialZoom = 1;
    RectI preview;
    std::vector<Vec2> eraseCenters;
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

    BoardItem draft;
    size_t draftIndex = 0;
    Vec2 dragOffset;
    RectI lastDraft;
    int64_t nextDraft = 0;
    bool draftMoved = false;

    bool placing() const { return ui.panel == Controls::Panel::Place; }

    void listImages() {
        namespace fs = std::filesystem;
        ui.files.clear();
        ui.page = 0;
        fs::path home(data);
        std::error_code ec;
        fs::create_directories(home / "Images", ec);
        std::vector<fs::path> folders{home / "Images", home};
        if (home.filename() == "InkCanvas")
            for (auto name : {"Downloads", "My pictures", "Photo"})
                folders.push_back(home.parent_path() / name);
        for (auto& dir : folders) {
            size_t start = ui.files.size();
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                if (ui.files.size() >= 1000) break;
                auto path = it->path();
                auto ext = path.extension().string();
                for (auto& ch : ext) ch = std::tolower(static_cast<unsigned char>(ch));
                if (ext != ".png" && ext != ".bmp" && ext != ".jpg" && ext != ".jpeg") continue;
                std::error_code error;
                if (it->is_regular_file(error))
                    ui.files.push_back({dir.filename().string() + " / " + path.filename().string(), path.string()});
            }
            std::sort(ui.files.begin()+start, ui.files.end(), [](const auto& a, const auto& b) {
                return a.name < b.name;
            });
        }
        ui.panel = Controls::Panel::Images;
    }

    void centerDraft(Vec2 center) {
        draft.origin = center - Vec2{draft.bounds().width(), draft.bounds().height()} * .5f;
    }

    void startDraft(BoardItem item, size_t index) {
        draftIndex = index;
        draft = std::move(item);
        ui.existing = index < canvas.items.size();
        ui.textItem = !draft.text.empty();
        if (!ui.existing) {
            float fit = std::min(surface.width * .78f / draft.bitmap->width,
                (surface.height - ui.dockHeight()) * .68f / draft.bitmap->height);
            draft.scale = std::min(fit, ui.textItem ? 1.6f : 1.f) / canvas.camera.zoom;
            centerDraft(canvas.camera.screenToWorld(surface.width/2, (surface.height-ui.dockHeight())/2));
        }
        ui.panel = Controls::Panel::Place;
        ui.hint.clear();
    }

    void paintDraft() {
        auto box = draft.screen(canvas.camera);
        auto dirty = box.expanded(10).clipped(surface.width, surface.height-ui.dockHeight());
        if (!lastDraft.empty())
            background.blitToFramebuffer(surface.pixels.data(), surface.width, surface.height, surface.width, 8, lastDraft);
        draft.draw(surface, canvas.camera, {0,0,surface.width,surface.height-ui.dockHeight()});
        auto border = box.expanded(7);
        surface.strokeRect(border.x0, border.y0, border.x1, border.y1, 5, 255);
        surface.strokeRect(border.x0+1, border.y0+1, border.x1-1, border.y1-1, 3, 0);
        if (border.y1 > surface.height - ui.dockHeight()) overlay();
        auto changed = dirty;
        changed.include(lastDraft);
        pending.merge(RefreshKind::Fast, changed);
        lastDraft = dirty;
        nextDraft = lastInput + 40;
        draftMoved = false;
    }

    void moveDraft(Vec2 point) {
        auto box = draft.screen(canvas.camera);
        auto p = point - dragOffset;
        p.x = std::clamp(p.x, float(std::min(0,surface.width-box.width())), float(std::max(0,surface.width-box.width())));
        int h = surface.height-ui.dockHeight();
        p.y = std::clamp(p.y, float(std::min(0,h-box.height())), float(std::max(0,h-box.height())));
        draft.origin = canvas.camera.screenToWorld(p.x,p.y);
        draftMoved = true;
    }

    void itemAction(int action) {
        using C = Controls;
        if (action == C::Shrink || action == C::Grow) {
            auto b = draft.bounds();
            float limit = 3.f * std::max(surface.width, surface.height) / canvas.camera.zoom;
            float dim = std::max(draft.bitmap->width, draft.bitmap->height);
            draft.scale = std::clamp(draft.scale * (action == C::Grow ? 1.25f : .8f),
                                     20.f / (dim * canvas.camera.zoom), std::min(512.f,limit/dim));
            centerDraft({(b.x0+b.x1)*.5f,(b.y0+b.y1)*.5f});
            paintDraft();
            return;
        }
        if (action == C::EditText && requestLabel) {
            requestLabel(draft.text);
            return;
        }
        if (action == C::Accept || (action == C::Remove && ui.existing)) {
            if (!canvas.changeItem(draftIndex, action == C::Accept ? &draft : nullptr)) {
                ui.hint = "Note limit reached. Try a smaller picture or a new note.";
                rebuildFull();
                return;
            }
        } else if (action != C::Cancel) return;
        draft = {};
        ui.panel = C::Panel::None;
        ui.hint.clear();
        ui.tool = art::Pen;
        rebuildFull();
    }

    void execute(int action) {
        if (placing() || ui.panel == Controls::Panel::Pick) {
            itemAction(action);
            return;
        }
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
            if (hadHint) rebuildFull();
            else {
                overlay();
                pending.merge(RefreshKind::Fast, {0, surface.height - ui.dockHeight(), surface.width, surface.height});
            }
            return;
        }
        if (action >= Controls::File && action < Controls::File + Controls::pageSize) {
            size_t index = ui.page * Controls::pageSize + action - Controls::File;
            if (index < ui.files.size()) {
                if (presentLoading) {
                    ui.hint = "Opening image...";
                    rebuildFull(RefreshKind::Fast);
                    presentLoading();
                }
                auto img = importImage(ui.files[index].path);
                if (img) startDraft({{}, 1, {}, img}, canvas.items.size());
                else ui.hint = "Cannot open image. Try a smaller PNG, JPG or BMP.";
            }
        } else if (action == art::Plus) {
            if (old != Panel::Insert && old != Panel::Images) ui.panel = Panel::Insert;
        } else if (action == Controls::AddText) {
            if (requestLabel) requestLabel("");
            else ui.hint = "Keyboard unavailable.";
        } else if (action == Controls::AddImage) {
            listImages();
        } else if (action == Controls::ImagePrev || action == Controls::ImageNext) {
            ui.page += action == Controls::ImagePrev ? -1 : 1;
            ui.panel = Panel::Images;
        } else if (action == Controls::SelectItem) {
            if (canvas.items.empty()) ui.hint = "Add text or an image first.";
            else ui.panel = Panel::Pick;
        } else if (action >= Controls::Note) {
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
                              {0, surface.height - ui.dockHeight(), surface.width, surface.height});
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
            case Controls::PenOnly:
            case Controls::Gestures:
            case Controls::Fingers:
            case Controls::WholeErase:
            case Controls::BrushErase:
                if (action == Controls::PenOnly || action == Controls::Gestures || action == Controls::Fingers) {
                    if (action == Controls::PenOnly && !seenPen) {
                        ui.hint = "Touch the screen with a pen first.";
                        break;
                    }
                    fingerPreference = true;
                    ui.input = action == Controls::PenOnly ? Input::Pen :
                               action == Controls::Gestures ? Input::Gestures : Input::Draw;
                    std::ofstream(data + "/finger-drawing") << static_cast<int>(ui.input);
                } else {
                    ui.brushErase = action == Controls::BrushErase;
                    std::ofstream(data + "/brush-eraser") << ui.brushErase;
                }
                ui.panel = Panel::Settings;
                overlay();
                pending.merge(RefreshKind::Fast, ui.preferencesArea());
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
                    if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight())
                        overlay();
                    pending.merge(RefreshKind::Fast, dirty);
                }
                return;
            }
            case art::Fit: {
                int dock = ui.hidden ? 0 : ui.dockHeight();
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
                ui.hint = ui.input == Input::Pen
                    ? "Pen only: tap bottom center for tools. Use Move to pan and % to zoom."
                    : "Tap bottom center for tools. Two fingers to pan or pinch. Swipe edges for undo.";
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
        // Toolbar and popup changes never need to replay distant ink.
        if (!hadHint && ui.hint.empty() &&
            (action == art::Plus || action == art::Gear || action == art::Zoom || action == art::Menu ||
             action == Controls::AddImage || action == Controls::AddText || action == Controls::SelectItem ||
             action == Controls::ImagePrev || action == Controls::ImageNext || action == Controls::Hide ||
             action == Controls::Previous || action == Controls::Next || action == -1)) {
            int dock = surface.height - ui.dockHeight();
            int y = std::min(ui.panelTop(old), ui.panelTop(ui.panel));
            if (ui.hidden || old != Panel::None)
                canvas.render(surface, {0, ui.panelTop(old), surface.width, ui.hidden ? surface.height : dock});
            overlay();
            pending.merge(RefreshKind::Fast, {0, y, surface.width, surface.height});
            return;
        }
        rebuildFull();
    }

    void contact(const PointerSample &p, bool pen) {
        Vec2 pos{p.x, p.y};
        if (mode == Mode::DragItem) {
            moveDraft(pos);
            return;
        }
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
            if ((placing() || ui.panel == Controls::Panel::Pick) && pos.y < surface.height - ui.dockHeight()) {
                if (!pen && ui.input != Input::Draw) {
                    mode = Mode::Ignore;
                    return;
                }
                if (!placing()) {
                    for (size_t i = canvas.items.size(); i > 0; --i) {
                        if (canvas.items[i-1].screen(canvas.camera).expanded(12).contains(pos.x,pos.y)) {
                            startDraft(canvas.items[i-1], i-1);
                            rebuildFull();
                            break;
                        }
                    }
                    mode = Mode::Button;
                    return;
                }
                mode = Mode::DragItem;
                auto b = draft.screen(canvas.camera);
                dragOffset = b.contains(pos.x,pos.y) ? pos - Vec2{float(b.x0),float(b.y0)}
                                                     : Vec2{b.width()*.5f,b.height()*.5f};
                if (!ui.hint.empty()) {
                    ui.hint.clear();
                    rebuildFull(RefreshKind::Fast);
                }
                moveDraft(pos);
                return;
            }
            if (action >= 0 || ui.panel != Controls::Panel::None ||
                (!ui.hidden && p.y >= surface.height - ui.dockHeight())) {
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
            if (!pen && ui.input != Input::Draw && ui.tool != art::Move) {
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

            if (ui.tool == art::Erase || (p.tools & (kToolRubber | kBtnStylus))) {
                mode = Mode::Erase;
                nextErase = 0;
            } else {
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
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight())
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
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight())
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
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight())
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
            auto world = cam.screenToWorld(p.x, p.y);
            if (eraseCenters.empty() || (world - eraseCenters.back()).lengthSq() > 0)
                eraseCenters.push_back(world);
        }
        last = pos;
    }

    void paintErasure() {
        if (eraseCenters.empty())
            return;
        // Keep the first contact immediate, merge high-rate bursts and
        // always drain the last samples synchronously on lift.
        nextErase = lastInput + 12;
        auto dirty = screenBounds(canvas.eraseBatch(erasure, eraseCenters, 16 / canvas.camera.zoom, ui.brushErase));
        eraseCenters.clear();
        if (dirty.empty())
            return;
        canvas.render(surface, dirty);
        if (!ui.hidden && dirty.y1 > surface.height - ui.dockHeight())
            overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    Camera renderedCamera;

    // Reuse the overlapping pixels above the toolbar. Render only exposed
    // strips from the spatial index. Correct fractional offsets on release.
    void presentNavigation() {
        auto &cam = canvas.camera;
        int w = surface.width, h = surface.height - (ui.hidden ? 0 : ui.dockHeight());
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
        if (dy) {
            int right = w + std::min(dx, 0);
            canvas.render(surface, dy > 0 ? RectI{left, 0, right, dy} : RectI{left, h + dy, right, h});
        }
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
        clearAnchor();
        if (change < (ui.input == Input::Gestures ? 20 : 10))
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
        eraseCenters.clear();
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
        if (done == Mode::DragItem) {
            if (draftMoved) paintDraft();
            return;
        }
        if (done == Mode::Sliding) {
            std::ofstream(data + "/ink-width") << ui.halfPixels;
            return;
        }
        if (done == Mode::Reveal || done == Mode::TouchButton || done == Mode::DockSwipe || done == Mode::IgnorePalm || done == Mode::Idle ||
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
                          {0, 0, surface.width, surface.height - (ui.hidden ? 0 : ui.dockHeight())});
            return;
        }
        bool dismissHint = !settle && !ui.hint.empty();
        ui.hint.clear();
        expire = 0;
        if (done == Mode::Shape && !ui.hidden) {
            overlay();
            pending.merge(RefreshKind::Fast,
                          {0, surface.height - ui.dockHeight(), surface.width, surface.height});
        }
        if (settle)
            rebuildFull();
        else if (dismissHint) {
            int bottom = surface.height - (ui.hidden ? 0 : ui.dockHeight());
            RectI strip{0, bottom - 140, surface.width, bottom};
            canvas.render(surface, strip);
            if (!ui.hidden)
                overlay();
            pending.merge(RefreshKind::Partial, strip);
        }
    }
};
} // namespace inkcanvas
