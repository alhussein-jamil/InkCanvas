#pragma once

#include "../app/workspace.hpp"
#include "../input/finger_gesture.hpp"
#include "canvas.hpp"
#include "draft.hpp"
#include "navigation_preview.hpp"
#include "library.hpp"
#include "trash.hpp"
#include "export.hpp"
#include "notes_ui.hpp"
#include "rasterizer.hpp"
#include "shapes.hpp"
#include "storage.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace inkcanvas {

class NotesWorkspace final : public WorkspaceView {
public:
    explicit NotesWorkspace(bool homeOnLaunch = false) : homeOnLaunch_(homeOnLaunch) {}
    enum PromptId : int {
        PromptNoteTitle = 1,
        PromptCanvasLabel = 2,
        PromptSearch,
        PromptPage,
        PromptNewFolder,
        PromptRenameFolder,
        PromptDocumentPage, PromptPageName, PromptPDFRange, PromptLayerName, PromptLayerNumber,
    };

    Canvas canvas;
    Surface8 surface;
    Controls ui;

    void setNativeTextAvailable(bool available) override {
        ui.nativeText = available;
    }

    const Surface8& framebuffer() const override { return surface; }
    const std::vector<NativeLabel>& nativeLabels() const override { return ui.nativeLabels; }

    void onTextInput(int prompt_id, const std::string& value, bool accepted) override {
        if (prompt_id == PromptLayerName) {
            if (accepted && !canvas.renameLayer(canvas.activeLayerId, Storage::cleanName(value)))
                ui.hint = "Enter a layer name.";
            rebuildFull();
        } else if (prompt_id == PromptPDFRange) {
            if (accepted) {
                size_t first = 0, last = 0;
                auto end = value.data()+value.size();
                auto a = std::from_chars(value.data(), end, first);
                bool valid = a.ec == std::errc{};
                if (a.ptr == end) last = first;
                else if (*a.ptr == '-') {
                    auto b = std::from_chars(a.ptr+1, end, last);
                    valid = valid && b.ec == std::errc{} && b.ptr == end;
                } else valid = false;
                if (valid && first && last >= first && last <= document.pageCount()) {
                    ui.pdfFirst = first;
                    ui.pdfLast = last;
                    previewPDF();
                    ui.hint.clear();
                } else ui.hint = "Enter a page or range, for example 1-3.";
            }
            rebuildFull();
        } else if (prompt_id == PromptDocumentPage || prompt_id == PromptLayerNumber || prompt_id == PromptPageName) {
            if (accepted && prompt_id != PromptPageName) {
                bool layer = prompt_id == PromptLayerNumber;
                size_t count = layer ? canvas.layers.size() : document.pageCount();
                size_t page = 0;
                auto end = value.data() + value.size();
                auto parsed = std::from_chars(value.data(), end, page);
                if (parsed.ec == std::errc{} && parsed.ptr == end && page && page <= count) {
                    if (layer) canvas.setActiveLayer(canvas.layers[page-1].id);
                    else withDocument([&](auto& doc) { return doc.switchTo(page - 1); });
                } else ui.hint = std::string(layer ? "Enter a layer" : "Enter a page") +
                                 " number from 1 to " + std::to_string(count);
            } else if (accepted && !document.renameActive(Storage::cleanName(value))) {
                ui.hint = "Enter a page name.";
            }
            rebuildFull();
        } else if (prompt_id == PromptPage) {
            if (accepted) {
                int target = 0;
                auto end = value.data() + value.size();
                auto result = std::from_chars(value.data(), end, target);
                if (result.ec == std::errc{} && result.ptr == end && target > 0 && target <= ui.pageCountForScreen())
                    changePage(target - 1);
                else ui.hint = "Choose a page from 1 to " + std::to_string(ui.pageCountForScreen()) + ".";
            }
            rebuildFull();
        } else if (prompt_id == PromptSearch) {
            if (accepted) {
                ui.search = value;
                filterNotes();
            }
            rebuildFull();
        } else if (prompt_id == PromptCanvasLabel) {
            setLabel(accepted ? value : "");
        } else if (prompt_id == PromptNoteTitle) {
            if (accepted && !value.empty()) setTitle(value);
            else rebuildFull();
            renameTarget.clear();
        } else if (prompt_id == PromptNewFolder) {
            if (accepted) {
                std::string name = Storage::cleanName(value);
                if (name.empty()) {
                    ui.hint = "Folder name cannot be empty.";
                    expire = lastInput + 2200;
                } else {
                    auto folders = allFolderNames();
                    std::string key = NoteLibrary::fold(name);
                    bool exists = std::any_of(folders.begin(), folders.end(),
                                              [&](const auto& f) { return NoteLibrary::fold(f) == key; });
                    if (exists) {
                        ui.hint = "Folder already exists.";
                        expire = lastInput + 2200;
                    } else {
                        folders.push_back(name);
                        if (!Storage::saveFolders(data, folders)) {
                            ui.hint = "Could not create folder.";
                            expire = lastInput + 2200;
                        } else if (ui.screen == Controls::Screen::MoveFolder && !ui.selectedIds.empty()) {
                            bool ok = moveNotesToFolder(ui.selectedIds, name);
                            clearSelection();
                            ui.screen = Controls::Screen::Library;
                            listNotes();
                            if (ok) {
                                ui.hint = "Moved to " + name;
                                expire = lastInput + 2200;
                            }
                        } else {
                            listNotes();
                            ui.hint = "Created " + name;
                            expire = lastInput + 2200;
                        }
                    }
                }
            }
            rebuildFull();
        } else if (prompt_id == PromptRenameFolder) {
            std::string oldName = std::move(renameFolderTarget_);
            renameFolderTarget_.clear();
            if (accepted && !oldName.empty()) {
                std::string name = Storage::cleanName(value);
                if (name.empty()) {
                    ui.hint = "Folder name cannot be empty.";
                    expire = lastInput + 2200;
                } else if (name != oldName) {
                    auto folders = allFolderNames();
                    std::string oldKey = NoteLibrary::fold(oldName);
                    std::string newKey = NoteLibrary::fold(name);
                    bool collision = std::any_of(folders.begin(), folders.end(), [&](const auto& f) {
                        std::string fKey = NoteLibrary::fold(f);
                        return fKey == newKey && fKey != oldKey;
                    });
                    if (collision) {
                        ui.hint = "Folder already exists.";
                        expire = lastInput + 2200;
                    } else {
                        bool updated = false;
                        for (auto& f : folders) {
                            if (f == oldName) {
                                f = name;
                                updated = true;
                            }
                        }
                        if (!updated) folders.push_back(name);
                        if (!Storage::saveFolders(data, folders)) {
                            ui.hint = "Could not rename folder.";
                            expire = lastInput + 2200;
                        } else {
                            size_t failed = 0;
                            for (const auto& id : library.notesInFolder(oldName)) {
                                if (!Storage::writeTextAtomic(data + "/" + id + ".folder", name))
                                    ++failed;
                            }
                            if (ui.currentFolder == oldName) ui.currentFolder = name;
                            clearSelection();
                            listNotes();
                            ui.hint = failed ? "Renamed folder, but some notes could not be updated."
                                             : ("Renamed to " + name);
                            expire = lastInput + 2200;
                        }
                    }
                }
            }
            rebuildFull();
        }
    }

    void init(int w, int h, const std::string& dir, PlatformHost& host) override {
        host_ = &host;
        ui.nativeText = host.nativeTextAvailable;
        init(w, h, dir);
    }

    void setLabel(std::string value) {
        if (value.find_first_not_of(" ") == std::string::npos) {
            rebuildFull();
            return;
        }
        // Type math symbols with the PocketBook keyboard.
        for (auto [input, symbol] : std::initializer_list<std::pair<std::string_view, std::string_view>>{
                 {"^2", "²"}, {"^3", "³"}, {"+/-", "±"}, {"<=", "≤"}, {">=", "≥"}, {"!=", "≠"},
                 {"->", "→"}, {"\\pi", "π"}, {"\\sqrt", "√"}, {"\\theta", "θ"}, {"\\sum", "∑"}}) {
            for (size_t pos = 0; (pos = value.find(input, pos)) != std::string::npos; pos += symbol.size())
                value.replace(pos, input.size(), symbol);
        }
        auto img = labelBitmap(value);
        if (!img) {
            ui.hint = "Text is too long or contains an unsupported symbol.";
        } else if (placing()) {
            draft.item.text = value;
            draft.item.bitmap = img;
            ui.hint.clear();
        } else {
            startDraft({{}, 1.0f, value, img}, canvas.items.size());
        }
        rebuildFull();
    }

    static std::string cleanTitle(std::string value) {
        return Storage::cleanName(std::move(value));
    }

    void setTitle(std::string value) {
        value = cleanTitle(std::move(value));
        if (value.empty()) return rebuildFull();
        std::string targetId = renameTarget.empty() ? current : renameTarget;
        renameTarget.clear();
        std::string file = data + "/" + targetId + ".title";
        if (!Storage::writeTextAtomic(file, value)) {
            ui.hint = "Could not save title.";
        } else if (ui.panel == Controls::Panel::Menu) {
            listNotes();
        }
        rebuildFull();
    }

    void init(int w, int h, const std::string& dir) {
        data = dir;
        surface.resize(w, h, true);
        ui.layout.resize(w, h);
        std::error_code ec;
        std::filesystem::create_directories(data, ec);
        if (!Trash::recover(data)) ui.hint = "Could not finish a trash move. Check storage.";

        int profile = 0;
        if (std::ifstream(data + "/pen-profile") >> profile && profile >= 0 && profile < 12) {
            ui.pressureCurve = profile % 3;
            ui.useTilt = (profile / 3) & 1;
            ui.predictPen = profile >= 6;
        }
        for (int i = 0; i < 2; ++i) {
            int tool, width, shade;
            if (std::ifstream(data + "/preset-" + std::to_string(i)) >> tool >> width >> shade &&
                ((tool >= 0 && tool <= 2) || tool == 6 || tool == 7) &&
                width >= Controls::minWidth && width <= Controls::maxWidth && shade >= 0 && shade <= 255)
                ui.presets[i] = {ToolType(tool), width, shade};
        }
        int savedWidth = 6;
        if (std::ifstream(data + "/ink-width") >> savedWidth &&
            savedWidth >= Controls::minWidth && savedWidth <= Controls::maxWidth) {
            ui.halfPixels = savedWidth;
        }
        seenPen = std::filesystem::exists(data + "/digitizer", ec);
        // Let fingers draw by default until the reader sees a stylus.
        ui.fingerDraws = !seenPen;
        int fChoice = 0;
        if (std::ifstream(data + "/finger-draws") >> fChoice) {
            fingerPrefSet = true;
            ui.fingerDraws = (fChoice != 0);
        }
        bool bErase = false;
        if (std::ifstream(data + "/brush-eraser") >> bErase) ui.brushErase = bErase;
        std::string side;
        float badgeY = 0;
        if (std::ifstream(data + "/badge-pos") >> side >> badgeY && badgeY >= 0.0f && badgeY <= 1.0f) {
            ui.badgeLeft = (side == "left");
            ui.badgeY = badgeY;
        }

        std::ifstream(data + "/alphabetic") >> ui.alphabetic;
        std::ifstream(data + "/zoom-lock") >> ui.zoomLocked;
        int theme = 0;
        ui.inkTheme = (std::ifstream(data + "/home-theme") >> theme) && theme == 1;
        if (homeOnLaunch_) {
            current.clear();
            ui.hidden = false;
            ui.panel = Controls::Panel::Menu;
            if (std::filesystem::exists(data + "/welcomed", ec)) listNotes();
            else ui.screen = Controls::Screen::Welcome;
            rebuildFull(RefreshKind::Full);
            return;
        }
        auto names = Storage::listNotebooks(data);
        std::string last;
        std::getline(std::ifstream(data + "/last-board"), last);
        if (!names.empty()) {
            auto iter = std::find(names.begin(), names.end(), last);
            if (!loadBoard(iter == names.end() ? names.front() : last)) {
                current = unusedName();
                ui.hint = "Could not open the last note. Started a new one.";
            }
        }
        rebuildFull(RefreshKind::Full);
    }

    void resize(int w, int h) override {
        // Old touch coordinates cannot be carried across a rotation.
        if (homePress_ != -1 || fingers.peak || historyAction >= 0)
            onPointerCancel(homePress_ != -1 || fingers.peak != 0);
        else
            finish();
        clearAnchor();
        surface.resize(w, h, true);
        ui.layout.resize(w, h);
        rebuildFull(RefreshKind::Full);
    }

    bool idle() const override { return mode == Mode::Idle && homePress_ == -1; }
    bool activeStylus() const override { return penDown; }

    void reconcileDisplay() override {
        // Preserve uncommitted placement and the two-tap shape cursor.
        if (!idle() || placing() || awaitingEnd || atHome()) return;
        canvas.render(surface, {0, 0, surface.width, surface.height});
        overlay();
    }

    RefreshRequest consumeRefresh() override {
        paintPending(lastInput);
        auto result = pending;
        pending.clear();
        if (result.rect.empty() && !hintRefresh.empty()) {
            result.merge(RefreshKind::Partial, hintRefresh);
            hintRefresh = {};
        }
        if (result.rect.empty()) result = deferredUi.take(mode == Mode::Idle);
        if (result.rect.empty()) result = deferredPanel.take(mode == Mode::Idle);
        return result;
    }

    bool forceSave() {
        if (current.empty()) return true;
        saver.flush();
        if (saver.takeFailure()) canvas.dirty_flag = true;
        else if (saver.takeCommit()) saved = true;
        if (rememberPen && Storage::writeTextAtomic(data + "/digitizer", "1")) rememberPen = false;
        if (canvas.dirty_flag || document.dirty || !saved) {
            queueSave();
            saver.flush();
            if (saver.takeFailure()) {
                saveFailed();
                return false;
            }
            if (saver.takeCommit()) saved = true;
        }
        savePosition();
        return true;
    }

    void onTick(int64_t now) override {
        if (atHome()) {
            if (ui.screen == Controls::Screen::Working && fileJob.ready() && homePress_ == -1) {
                finishFileJob(now);
                return;
            }
            if (expire && now >= expire && !ui.hint.empty()) {
                ui.hint.clear();
                expire = 0;
                rebuildFull();
            }
            if (homePress_ >= 0 && !homePressTriggered_ && ui.screen == Controls::Screen::Library) {
                if (!ui.selecting && homePress_ >= Controls::Note && homePress_ < Controls::RenameRow &&
                    (now - homePressStart_) >= 400) {
                    int idx = homePress_ - Controls::Note;
                    if (idx >= 0 && idx < int(ui.notes.size())) {
                        ui.selecting = true;
                        ui.selectingFolders = false;
                        ui.selectedIds.clear();
                        ui.selectedIds.insert(ui.notes[idx].id);
                        homePressTriggered_ = true;
                        rebuildFull();
                    }
                } else if (!ui.selecting && homePress_ >= Controls::FolderCard && homePress_ < Controls::FolderPickRow &&
                           (now - homePressStart_) >= 400) {
                    int idx = ui.folderPage * Controls::folderPageSize + homePress_ - Controls::FolderCard;
                    if (idx >= 0 && idx < int(ui.folderCards.size())) {
                        ui.selecting = true;
                        ui.selectingFolders = true;
                        ui.selectedIds.clear();
                        ui.selectedIds.insert(ui.folderCards[idx].name);
                        homePressTriggered_ = true;
                        rebuildFull();
                    }
                } else if (homePress_ < Controls::FolderCard && homePress_ != Controls::DismissHint &&
                           (now - homePressStart_) >= 450) {
                    if (const char* tip = Controls::actionTooltip(homePress_)) {
                        ui.hint = tip;
                        expire = now + 2600;
                        homePressTriggered_ = true;
                        rebuildFull();
                    }
                }
            }
            return;
        }
        if (historyAction >= 0 && now >= historyDue) applyHistoryTap();
        if (now >= nextGrayFrame) flushGrayInk(now);
        paintPending(now);

        // Snap a freehand stroke after a 350 ms pause.
        if (mode == Mode::Ink && !snapped && stroke.points.size() >= 8 && (now - holdStart) >= 350) {
            auto res = ShapeSnapper::trySnap(stroke.points, canvas.camera.zoom);
            if (res.matched) {
                grayInk = {};
                snapped = true;
                stroke.recomputeBounds();
                RectI oldDirty = screenBounds(stroke.bounds).expanded(6).clipped(surface.width, surface.height);
                stroke.points = std::move(res.points);
                stroke.recomputeBounds();
                oldDirty.include(inkBounds(stroke, canvas.camera).clipped(surface.width, surface.height));
                renderCanvas(oldDirty);
                pending.merge(RefreshKind::Partial, oldDirty);
                showBubble(std::string("Snapped to ") + res.label, now, 2000);
            } else {
                holdStart = now + 60000; // Don't snap the same held stroke again.
            }
        }

        // A 300 ms hold picks up the tool button; any other 450 ms hold shows a tooltip.
        if (mode == Mode::TouchButton && touchAction == Controls::CornerToggle && ui.hidden &&
            (now - downTime) >= 300) {
            badgeLeftBeforeDrag = ui.badgeLeft;
            badgeYBeforeDrag = ui.badgeY;
            mode = Mode::BadgeDrag;
            badgeShown = ui.badgeRect().expanded(14);
            ui.badgeDragging = true;
            nextBadgeFrame = 0;
            moveBadge(origin);
            paintBadgeMove(now);
        }
        if (mode == Mode::TouchButton && !tooltipShown && touchAction >= 0 &&
            touchAction != Controls::DismissHint && (now - downTime) >= 450) {
            if (const char* tip = Controls::actionTooltip(touchAction)) {
                tooltipShown = true;
                showBubble(tip, now, 3000);
            }
        }

        if ((document.dirty || canvas.dirty_flag) && !saveDeadline) saveDeadline = now + 10000;
        if (mode != Mode::Idle && mode != Mode::Ignore)
            return;
        if (saver.takeFailure()) {
            lastInput = now;
            saveFailed();
            return;
        }
        if (saver.takeCommit()) saved = true;
        if (positionChanged && !canvas.dirty_flag && !document.dirty && !saver.busy() &&
            now - lastInput >= 2000 && now >= nextPositionAttempt) {
            savePosition();
            nextPositionAttempt = now + 10000;
        }
        if ((canvas.dirty_flag || document.dirty) && !saver.busy() &&
            (now - lastInput >= 2000 || (saveDeadline && now >= saveDeadline))) {
            lastInput = now;
            queueSave();
        } else if (canvas.dirty_flag && !document.dirty && saved && now >= nextCheckpoint &&
                   now - lastInput >= 450) {
            nextCheckpoint = now + 8000;
            saver.checkpoint(documentPath(), document.activePage()->id, canvas);
        }
        if (badgeShowAt && now >= badgeShowAt) {
            badgeShowAt = 0;
            setBadgeHidden(false);
        }
        if (expire && now >= expire) {
            clearBubble();
        }
    }

    void rebuildFull(RefreshKind kind = RefreshKind::Partial) {
        if (mode == Mode::Shape) directShape = false;
        if (mode == Mode::LassoDrag) {
            lasso.cached = false;
            lasso.painted = lasso.wireBox = {};
            lasso.nextPaint = 0;
            lasso.dirty = true;
        }
        awaitingEnd = false;
        navigationPending = false;
        miniMapVisible = false;
        deferredUi = {};
        deferredPanel = {};
        grayInk = {};
        hintRefresh = {};
        RectI full{0, 0, surface.width, surface.height};
        if (!atHome()) canvas.render(surface, full, activeStroke(),
                      placing() ? int(draft.index) : -1);
        if (placing()) {
            background = surface;
            draft.lastPainted = {};
            paintDraft(false);
        }
        overlay();
        pending.merge(kind, full);
    }

    void onKey(int key, int64_t now) override {
        if (atHome()) {
            if (homePress_ != -1) return;
            if (key == 27) execute(Controls::Back);
            else if (ui.screen == Controls::Screen::Trash) {
                if (key == 24) execute(Controls::Previous);
                if (key == 25) execute(Controls::Next);
            } else if (ui.screen == Controls::Screen::Library || ui.screen == Controls::Screen::MoveFolder) {
                if (key == 24 && ui.page > 0) execute(Controls::Previous);
                if (key == 25 && ui.page+1 < ui.pageCountForScreen()) execute(Controls::Next);
            }
            return;
        }
        if (mode != Mode::Idle) return;
        applyHistoryTap();
        lastInput = now;
        if (placing() || ui.panel == Controls::Panel::Pick) {
            if (key == 27) execute(Controls::Cancel);
            return;
        }
        if (key == 24) execute(art::Undo);
        if (key == 25) execute(art::Redo);
        if (key == 23) toggleTools();
        if (key == 27 && awaitingEnd) { clearAnchor(); return; }
        if (key == 27) execute(ui.panel == Controls::Panel::None ? int(Controls::Leave) : -1);
    }

    // Pointer input: stylus takes priority over capacitive touch.
    void onPointerFrame(const std::vector<PointerSample>& frame, int64_t now) override {
        if (cancelUntilClear) {
            cancelUntilClear = std::any_of(frame.begin(), frame.end(), validContact);
            return;
        }
        const auto contacts = partitionPointerFrame(frame, seenPen);
        const int touches = int(contacts.touchCount);
        const auto* pen = contacts.stylus;
        const auto* first = contacts.firstFinger;
        const auto* second = contacts.secondFinger;

        if (atHome()) {
            lastInput = now;
            auto p = pen ? pen : first;
            if (!p) {
                int action = std::exchange(homePress_, -1);
                bool triggered = std::exchange(homePressTriggered_, false);
                if (!triggered && action >= 0) execute(action);
            } else {
                int hit = ui.hit({p->x, p->y});
                if (touches > 1 || (pen && first) || hit < 0 ||
                    (homePress_ >= 0 && hit != homePress_) || homePress_ == -2) {
                    homePress_ = -2;
                } else if (homePress_ == -1) {
                    homePress_ = hit;
                    homePressStart_ = now;
                    homePressTriggered_ = false;
                }
            }
            return;
        }
        if (historyAction >= 0 && (pen || first || now >= historyDue)) {
            if (now < historyDue) historyAction = -1;
            else applyHistoryTap();
        }
        if (pen) {
            lastInput = now;
            if (!penDown) {
                if (mode != Mode::Idle || fingers.peak) {
                    // A pen arriving during a tentative pan takes priority.
                    if ((mode == Mode::Pinch || mode == Mode::Pan) && now - downTime >= 180)
                        finish();
                    else
                        onPointerCancel();
                    fingers = {};
                }
                clearMiniMap();
                penDown = true;
                if (!seenPen && StylusClassifier::explicitStylus(*pen)) {
                    rememberPen = seenPen = true;
                    if (!fingerPrefSet) ui.fingerDraws = false;
                }
            }
            contact(*pen, true);
            return;
        }

        if (penDown) {
            lastInput = now;
            penDown = false;
            rejectUntil = now + 220;
            waitForClear = (first != nullptr);
            if (mode == Mode::TouchButton)
                releaseButton(now);
            else {
                finish(true);
                saveAtStrokeBoundary(now);
            }
            return;
        }

        // A palm that was down at pen lift has to come all the way off.
        if (!first) waitForClear = false;
        if (waitForClear) return;

        if (!first) {
            bool tapCandidate = fingers.tap(now);
            int tapFingers = fingers.peak;
            fingers = {};
            if (mode == Mode::TouchButton) {
                releaseButton(now);
                return;
            }
            if (mode == Mode::TouchHold && tapCandidate && tapFingers >= 2) {
                mode = Mode::Idle;
                setBadgeHidden(false);
                // The hand can lift just before the digitizer reports pen-down.
                historyAction = tapFingers == 3 ? int(art::Redo) : int(art::Undo);
                historyDue = now + 75;
                if (host_ && !host_->periodicTicks) applyHistoryTap();
                return;
            }
            if (mode == Mode::TouchHold && tapCandidate && tapFingers == 1 &&
                (ui.panel != Controls::Panel::None || !ui.hidden)) {
                mode = Mode::Idle;
                execute(ui.panel != Controls::Panel::None ? -1 : int(Controls::Hide));
                return;
            }
            finish(true);
            saveAtStrokeBoundary(now);
            return;
        }

        if (mode == Mode::Ignore || mode == Mode::Button || mode == Mode::SystemEdge) return;

        // The reader owns top and bottom edge swipes; their first contact is never a tap or ink.
        if (mode == Mode::Idle && fingers.peak == 0) {
            const int edge = ui.layout.px(32);
            if (first->y < edge || first->y >= surface.height - edge) {
                mode = Mode::SystemEdge;
                return;
            }
        }

        // Ignore new touches during the 220 ms cooldown after pen lift.
        if (now < rejectUntil) {
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase) cancelPreview();
            else finish();
            fingers = {};
            mode = Mode::Ignore;
            return;
        }

        if (!fingers.update(frame, touches, now, surface.width, surface.height) ||
            (mode == Mode::Pinch && touches > 2)) {
            if (mode == Mode::Pinch || mode == Mode::Pan) finish();
            else onPointerCancel();
            mode = Mode::Ignore;
            return;
        }

        if (touches >= 2) {
            const bool modalPanel =
                ui.panel == Controls::Panel::ConfirmExit ||
                ui.panel == Controls::Panel::Menu ||
                ui.panel == Controls::Panel::Images ||
                ui.panel == Controls::Panel::Document;
            if (mode == Mode::Sliding || mode == Mode::BadgeDrag || modalPanel) {
                finish();
                fingers = {};
                mode = Mode::Ignore;
                return;
            }
            if (mode == Mode::LassoDraw || mode == Mode::LassoDrag) {
                RectI dirty = preview;
                dirty.include(lasso.swept);
                lassoWorld.clear();
                preview = {};
                lasso = {};
                mode = Mode::TouchHold;
                if (!dirty.empty()) {
                    canvas.render(surface, dirty);
                    overlay();
                    pending.merge(RefreshKind::Fast, dirty);
                }
            }
            if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase)
                cancelPreview();
            if (mode != Mode::Pinch) {
                const auto motion = fingers.motion(first->slot, second->slot, now, ui.zoomLocked);
                if (motion == FingerGesture::Motion::Waiting) {
                    if (mode != Mode::Pan) mode = Mode::TouchHold;
                    return;
                }
                if (ui.panel != Controls::Panel::None && !selecting())
                    dismissToolsForDrawing();
                Vec2 s0 = fingers.start(first->slot);
                Vec2 s1 = fingers.start(second->slot);
                lastInput = now;
                navigate((s0 + s1) * 0.5f, (s0 - s1).length(), Mode::Pinch);
                pinching = !ui.zoomLocked && motion == FingerGesture::Motion::Pinch;
            }
            float span = std::hypot(first->x - second->x, first->y - second->y);
            lastInput = now;
            navigate({(first->x + second->x) * 0.5f, (first->y + second->y) * 0.5f}, span, Mode::Pinch);
            return;
        }

        // Don't start a new gesture with the last finger still down.
        if (fingers.peak > 1 || mode == Mode::Pinch || mode == Mode::TouchHold) return;

        lastInput = now;
        contact(*first, false);
    }

    void onPointerCancel(bool awaitClear = false) override {
        homePress_ = -1;
        homePressTriggered_ = false;
        historyAction = -1;
        // Cancellation means the input stream was interrupted by the system
        // (for example, an edge gesture or control panel).  It is not a
        // pointer-up: committing the current mode here can create a partial
        // stroke or apply an unfinished lasso transform.
        if (mode == Mode::Ink || mode == Mode::Shape || mode == Mode::Erase) {
            cancelPreview();
        } else if (mode == Mode::Pan || mode == Mode::Pinch) {
            canvas.camera = gestureCamera;
            canvas.dirty_flag = gestureDirty;
            anchor = gestureAnchor;
            awaitingEnd = gestureAwaitingEnd;
            navigationPending = false;
            nextPan = 0;
            renderedCamera = canvas.camera;
            renderedFast = false;
            pending.clear();
            deferredUi = {};
            deferredPanel = {};
            ui.badgeHidden = navigationBadgeHiddenBefore;
            mode = Mode::Idle;
            clearMiniMap();
            rebuildFull();
        } else if (mode == Mode::LassoDraw || mode == Mode::LassoDrag ||
                   mode == Mode::DragItem || mode == Mode::ResizeItem) {
            const bool cancelItem = mode == Mode::DragItem || mode == Mode::ResizeItem;
            clearMiniMap();
            lassoWorld.clear();
            lasso = {};
            preview = {};
            draft.endInteraction();
            if (cancelItem) {
                if (interactionDraftValid) draft.item = interactionDraft;
                draft.dirty = false;
                draft.lastPainted = {};
                interactionDraftValid = false;
            }
            mode = Mode::Idle;
            rebuildFull();
        } else {
            mode = Mode::Idle;
            clearMiniMap();
            if (ui.badgeDragging) {
                ui.badgeDragging = false;
                ui.badgeLeft = badgeLeftBeforeDrag;
                ui.badgeY = badgeYBeforeDrag;
                badgeMovePending = false;
                badgeTrail = {};
                rebuildFull();
            }
        }
        navigationPending = false;
        nextPan = 0;
        badgeMovePending = false;
        eraserRingRect = {};
        eraseCenters.clear();
        fingers = {};
        penDown = waitForClear = false;
        cancelUntilClear = awaitClear;
    }

    void suspend(bool contactMayContinue = false) override {
        onPointerCancel(contactMayContinue);
        clearAnchor();
        forceSave();
    }

private:
    bool homeOnLaunch_;
    int homePress_ = -1;
    int64_t homePressStart_ = 0;
    bool homePressTriggered_ = false;
    std::string renameFolderTarget_;
    int savedNotePage_ = 0;
    bool atHome() const { return ui.panel == Controls::Panel::Menu; }
    PlatformHost* host_ = nullptr;

    bool askText(PromptId pid, const char* dialogTitle, const std::string& initial, int maxLen) {
        if (host_ && host_->requestTextInput) {
            host_->requestTextInput({int(pid), dialogTitle, initial, maxLen});
            return true;
        }
        return false;
    }

    void flushNow() {
        if (host_ && host_->presentImmediate) host_->presentImmediate();
    }

    void exitApp() {
        if (host_ && host_->requestExit) host_->requestExit();
    }
    enum class Mode { Idle, DragItem, ResizeItem, Sliding, Button, TouchButton, BadgeDrag, TouchHold, Ignore, SystemEdge, Ink, Shape, Erase, Pan, Pinch, LassoDraw, LassoDrag };
    Mode mode = Mode::Idle;

    std::string data, current = "notebook_1", renameTarget;
    NotebookDocument document;
    bool navigationPending = false, saved = false, penDown = false, seenPen = false;
    bool fingerPrefSet = false, waitForClear = false, rememberPen = false;
    bool cancelUntilClear = false;
    bool moved = false, awaitingEnd = false, shapePending = false, tooltipShown = false;
    bool snapped = false;
    bool pinching = false, miniMapVisible = false;
    int touchAction = -1;
    FingerGesture fingers;
    int historyAction = -1;
    int64_t historyDue = 0;

    void applyHistoryTap() {
        if (historyAction < 0) return;
        int action = historyAction;
        historyAction = -1;
        execute(action);
    }

    RectF navContentBounds;

    int64_t nextCheckpoint = 0;
    int64_t lastInput = 0, rejectUntil = 0, expire = 0, downTime = 0, holdStart = 0;
    int64_t nextPan = 0, nextErase = 0, nextPreview = 0, badgeShowAt = 0, nextBadgeFrame = 0;
    bool badgeMovePending = false;
    RectI badgeShown; // Badge area on screen during a drag, shadow included.
    RectI badgeTrail; // Everything the drag painted, for the grayscale repaint on drop.
    static constexpr int64_t kBadgeDelayMs = 900;

    Stroke stroke;
    Canvas::Erasure erasure;
    Surface8 background;
    AsyncSaver saver;
    Storage::InactivePages inactivePages;
    int64_t saveDeadline = 0;
    RefreshRequest pending;
    RectI hintRefresh, grayInk;
    int64_t nextGrayFrame = 0;

    // Submit the first dot immediately. Coalesce motion within a display
    // frame, always presenting the final pixels on lift.
    void flushGrayInk(int64_t now) {
        if (grayInk.empty()) return;
        pending.merge(RefreshKind::Handwrite, grayInk);
        pending.handwrite = HandwriteMode::Ink;
        grayInk = {};
        nextGrayFrame = now + 8;
    }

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
    DeferredRepaint deferredUi, deferredPanel;
    DraftController draft;
    Camera renderedCamera;
    bool renderedFast = false, fixedPaperPreview = false;
    Surface8 mapUnderlay;

    void paintNavigationMap() {
        const auto r = ui.miniMapRect().clipped(surface.width, surface.height);
        if (r.empty()) return;
        mapUnderlay.resize(r.width(), r.height());
        for (int y = 0; y < r.height(); ++y)
            std::memcpy(mapUnderlay.pixels.data() + y*r.width(),
                        surface.pixels.data() + (y+r.y0)*surface.width + r.x0, r.width());
        ui.drawMiniMap(surface, navContentBounds, canvas.camera);
        miniMapVisible = true;
    }

    void restoreNavigationMap() {
        if (!miniMapVisible) return;
        miniMapVisible = false;
        const auto r = ui.miniMapRect().clipped(surface.width, surface.height);
        for (int y = 0; y < r.height(); ++y)
            std::memcpy(surface.pixels.data() + (y+r.y0)*surface.width + r.x0,
                        mapUnderlay.pixels.data() + y*r.width(), r.width());
    }

    Vec2 origin, last, anchor, gestureStart, startPoint, holdAnchor;
    PanTiles panTiles;
    NavigationPreview navigationPreview;
    Camera gestureCamera;
    bool gestureDirty = false;
    Vec2 gestureAnchor{};
    bool gestureAwaitingEnd = false;
    bool navigationBadgeHiddenBefore = false;
    bool badgeLeftBeforeDrag = false;
    float badgeYBeforeDrag = 0.86f;
    BoardItem interactionDraft;
    bool interactionDraftValid = false;
    float initialSpan = 1.0f, initialZoom = 1.0f;
    RectI preview, eraserRingRect;
    ShapeUnderlay shapeUnderlay;
    bool directShape = false;
    std::vector<Vec2> eraseCenters;
    std::vector<Vec2> lassoWorld;
    struct {
        RectF bounds;
        Vec2 anchor, diagonal, delta;
        float scale = 1.0f;
        RectI painted, swept, wireBox;
        int64_t nextPaint = 0;
        bool cached = false, dirty = false;

        RectF transformed() const {
            if (scale == 1.0f)
                return {bounds.x0 + delta.x, bounds.y0 + delta.y, bounds.x1 + delta.x, bounds.y1 + delta.y};
            return {anchor.x + (bounds.x0 - anchor.x) * scale, anchor.y + (bounds.y0 - anchor.y) * scale,
                    anchor.x + (bounds.x1 - anchor.x) * scale, anchor.y + (bounds.y1 - anchor.y) * scale};
        }
    } lasso;

    std::string thumbPath() const { return data + "/" + current + ".thumb"; }
    std::string documentPath() const { return data + "/" + current + ".indb"; }
    bool placing() const { return ui.panel == Controls::Panel::Place && draft.active; }
    bool selecting() const { return ui.panel == Controls::Panel::Pick || ui.panel == Controls::Panel::Lasso; }

    std::string unusedName() const {
        std::error_code ec;
        for (size_t i = library.firstUnused;; ++i) {
            auto name = "notebook_" + std::to_string(i);
            if (name == current) continue;
            bool available = true;
            for (auto extension : {".inkc", ".indb", ".title", ".folder", ".pin", ".thumb", ".page", ".indb.journal"}) {
                if (std::filesystem::exists(data + "/" + name + extension, ec)) {
                    available = false;
                    break;
                }
                // A failed lookup must not trigger an unbounded search on a disconnected reader.
                if (ec) return {};
            }
            if (available) return name;
        }
    }

    // Retain a single validated payload during a visit. Reuse it only when
    // neither the page contents nor the saved camera have changed.
    std::shared_ptr<const std::string> originalPage;
    Camera originalCamera;

    // While editing, the workspace owns the active canvas. Return it to its
    // page for document operations, then take the selected page back.
    template<class Operation>
    bool withDocument(Operation operation) {
        const size_t oldCount = document.pageCount();
        size_t previous = document.active;
        const auto previousId = document.activePage()->id;
        if (canvas.dirty_flag) document.dirty = true;
        document.activePage()->canvas = std::move(canvas);
        auto result = operation(document);
        if (document.active != previous || document.canRestorePage()) {
            size_t budget = 32 * 1024 * 1024;
            for (size_t i = 0; i < document.pageCount(); ++i) {
                size_t index = (previous + document.pageCount() - i) % document.pageCount();
                if (index != document.active)
                    budget -= document.pages[index].canvas.trimHistory(budget);
            }
        }
        auto encoded = document.activePage()->encoded;
        if (!Storage::unpack(*document.activePage())) {
            if (document.pageCount() == oldCount) document.active = previous;
            else document.undo();
            result = false;
            ui.hint = "Could not read page.";
        }
        if (document.activePage()->id != previousId) {
            if (originalPage && previous < document.pageCount() && document.pages[previous].id == previousId) {
                auto& page = document.pages[previous];
                const auto& cam = page.canvas.camera;
                if (!page.canvas.dirty_flag && !page.canvas.revision &&
                    cam.x == originalCamera.x && cam.y == originalCamera.y && cam.zoom == originalCamera.zoom) {
                    page.encoded = std::move(originalPage);
                    page.canvas = {};
                }
            }
            originalPage = std::move(encoded);
            originalCamera = document.activePage()->canvas.camera;
        }
        if (oldCount != document.pageCount()) ui.tiles.clear();
        if (oldCount != document.pageCount() || previous != document.active) positionChanged = true;
        inactivePages.checkout(document.activePage()->id);
        canvas = std::move(document.activePage()->canvas);
        return result;
    }

    void saveAtStrokeBoundary(int64_t now) {
        if (atHome() || mode != Mode::Idle || !(canvas.dirty_flag || document.dirty)) return;
        if (!saveDeadline) saveDeadline = now + 10000;
        if (now >= saveDeadline && !saver.busy()) queueSave();
    }

    void queueSave() {
        AsyncSaver::TextFiles texts;
        if (!saved) texts.emplace_back(data + "/last-board", current);
        if (rememberPen) {
            texts.push_back({data + "/digitizer", "1"});
            rememberPen = false;
        }
        document.activePage()->canvas = std::move(canvas);
        auto snapshot = inactivePages.capture(document);
        for (auto& page : document.pages) page.canvas.dirty_flag = false;
        canvas = std::move(document.activePage()->canvas);
        saver.enqueue(documentPath(), std::move(snapshot), thumbPath(), std::move(texts));
        saveDeadline = 0;
        document.dirty = false;
    }

    void saveFailed() {
        canvas.dirty_flag = true;
        ui.hidden = false;
        ui.panel = Controls::Panel::Menu;
        ui.screen = Controls::Screen::SaveError;
        saveDeadline = 0;
        ui.hint = "Save failed";
        expire = 0;
        rebuildFull();
    }

    void activateBoard(std::string name, NotebookDocument next, bool persisted) {
        inactivePages.clear();
        originalPage.reset();
        ui.tiles.clear();
        positionChanged = false;
        nextPositionAttempt = 0;
        saveDeadline = nextCheckpoint = 0;
        current = std::move(name);
        document = std::move(next);
        canvas = std::move(document.activePage()->canvas);
        saved = persisted;
        saver.takeCommit();
        ui.tool = art::Pen;
        ui.confirmClear = false;
        navigationPreview.invalidate();
        panTiles.reset(canvas.camera);
        if (saved) {
            std::string last;
            if (!Storage::readFile(data + "/last-board", last, 256) || last != current)
                Storage::writeTextAtomic(data + "/last-board", current);
        }
    }

    static size_t readPosition(const std::string& base, size_t count, size_t fallback, uint32_t* id = nullptr) {
        size_t index;
        uint32_t pageId;
        if (std::ifstream(base + ".page") >> index >> pageId && index < count && pageId) {
            if (id) *id = pageId;
            return index;
        }
        return fallback;
    }

    void savePosition() {
        if (!positionChanged || current.empty()) return;
        auto value = std::to_string(document.active) + " " + std::to_string(document.activePage()->id);
        if (Storage::writeTextAtomic(data + "/" + current + ".page", value)) positionChanged = false;
    }

    bool positionChanged = false;
    int64_t nextPositionAttempt = 0;

    bool loadBoard(const std::string& name) {
        NotebookDocument next;
        if (!Storage::openBoard(data + "/" + name, next, true)) return false;
        bool recovered = Storage::recoverCheckpoint(data + "/" + name + ".indb", next);
        if (!recovered) {
            uint32_t id = 0;
            size_t index = readPosition(data + "/" + name, next.pageCount(), next.active, &id);
            if (next.pages[index].id == id && Storage::unpack(next.pages[index])) next.active = index;
        }
        activateBoard(name, std::move(next), true);
        if (recovered) ui.hint = "Recovered unsaved changes.";
        return true;
    }

    const Stroke* activeStroke() const {
        return mode == Mode::Ink || mode == Mode::Shape ? &stroke : nullptr;
    }

    RefreshKind renderCanvas(const RectI& clip) {
        return canvas.render(surface, clip, activeStroke());
    }

    void renderPagePreview(size_t index, Surface8& image) const {
        const auto& page = document.pages[index];
        if (page.encoded) {
            Canvas decoded;
            if (Storage::parseNotebook(*page.encoded, decoded, true)) Storage::renderFitted(decoded, image);
        } else Storage::renderFitted(index == document.active ? canvas : page.canvas, image);
    }

    void overlay() {
        ui.pageNumber = document.active + 1;
        ui.pageCount = document.pageCount();
        if (ui.panel == Controls::Panel::Document) {
            ui.pageTitle = document.activePage()->name;
            ui.canRestorePage = document.canRestorePage();
            ui.layerCount = canvas.layers.size();
            if (const auto* layer = canvas.findLayer(canvas.activeLayerId)) {
                ui.layerNumber = size_t(layer - canvas.layers.data()) + 1;
            }
            // Keep the active item in view and fill both ends of a three-item strip.
            auto firstVisible = [](size_t current, size_t count) -> size_t {
                return current < 2 || count <= 3 ? 0 : std::min(current - 2, count - 3);
            };
            ui.layerStart = firstVisible(ui.layerNumber, ui.layerCount);
            ui.gridStart = firstVisible(ui.pageNumber, ui.pageCount);
            ui.layerRows.clear();
            if (ui.showLayers) {
                for (size_t i = ui.layerStart; i < std::min(ui.layerStart + 3, canvas.layers.size()); ++i) {
                    const auto& layer = canvas.layers[i];
                    ui.layerRows.push_back({layer.name, layer.visible, layer.locked});
                }
            } else {
                // Reuse overlapping thumbnails, including a preview rendered before unpack.
                auto previous = std::move(ui.tiles);
                ui.tiles.clear();
                ui.tiles.reserve(3);
                const size_t end = std::min(document.pageCount(), ui.gridStart + 3);
                for (size_t i = ui.gridStart; i < end; ++i) {
                    const auto& page = document.pages[i];
                    const auto& source = i == document.active ? canvas : page.canvas;
                    auto& tile = ui.tiles.emplace_back();
                    tile.name = page.name;
                    tile.pageId = page.id;
                    tile.revision = source.revision;
                    auto found = std::find_if(previous.begin(), previous.end(), [&](const auto& old) {
                        return old.pageId == tile.pageId && old.revision == tile.revision;
                    });
                    if (found != previous.end()) tile.image = std::move(found->image);
                    else {
                        tile.image.resize(Storage::kThumbW, Storage::kThumbH);
                        renderPagePreview(i, tile.image);
                    }
                }
            }
        }
        ui.canUndo = canvas.canUndo();
        ui.canRedo = canvas.canRedo();
        if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection() && !lasso.cached)
            DraftController::drawHandles(surface, selectionBox(canvas.selectionBounds()), surface.height, false);
        ui.draw(surface, canvas.camera.zoom, canvas.bg_template, current);
    }

    void clearMiniMap() {
        if (!miniMapVisible) return;
        restoreNavigationMap();
        pending.merge(RefreshKind::Fast, ui.miniMapRect().clipped(surface.width, surface.height));
    }

    void setBadgeHidden(bool hide, bool deferRefresh = false) {
        if (!hide) badgeShowAt = 0;
        if (!ui.hidden || ui.badgeHidden == hide) return;
        RectI br = ui.badgeRect().expanded(14).clipped(surface.width, surface.height);
        ui.badgeHidden = hide;
        renderCanvas(br);
        if (!hide) overlay();
        // Use Handwrite (DU) for the 1-bit badge to stay out of A2.
        if (deferRefresh) deferredUi.include(br);
        else pending.merge(RefreshKind::Handwrite, br);
    }

    void dismissToolsForDrawing() {
        const auto dock = ui.dockRect();
        const auto panel = ui.panelRect(ui.panel);
        ui.panel = Controls::Panel::None;
        ui.hidden = true;
        ui.badgeHidden = true;
        renderCanvas(dock);
        deferredUi.include(dock);
        if (!panel.empty()) {
            renderCanvas(panel);
            deferredPanel.include(panel);
        }
        // Rebuild hit targets and native labels for the remaining overlay.
        overlay();
    }

    // The dragged button is black and white, so it moves with Handwrite (DU) updates,
    // the panel's quickest path and the one ink uses. Every sample moves the target;
    // the screen gets at most one frame per kBadgeFrameMs. The drop repaints the whole
    // trail in grayscale.
    static constexpr int64_t kBadgeFrameMs = 40;

    void moveBadge(Vec2 pos) {
        ui.badgeDragPos = pos;
        badgeMovePending = true;
    }

    void paintBadgeMove(int64_t now) {
        if (mode != Mode::BadgeDrag || !badgeMovePending || now < nextBadgeFrame) return;
        badgeMovePending = false;
        nextBadgeFrame = now + kBadgeFrameMs;
        RectI dirty = badgeShown;
        badgeShown = ui.badgeRect().expanded(14);
        dirty.include(badgeShown);
        dirty = dirty.clipped(surface.width, surface.height);
        badgeTrail.include(dirty);
        canvas.render(surface, dirty);
        overlay();
        pending.merge(RefreshKind::Handwrite, dirty);
    }

    void dropBadge() {
        badgeMovePending = false;
        RectI dirty = badgeTrail;
        dirty.include(badgeShown);
        badgeTrail = {};
        ui.dropBadge();
        dirty.include(ui.badgeRect().expanded(14));
        dirty = dirty.clipped(surface.width, surface.height);
        canvas.render(surface, dirty);
        overlay();
        pending.merge(RefreshKind::Partial, dirty);
        char pos[32];
        std::snprintf(pos, sizeof(pos), "%s %.4f", ui.badgeLeft ? "left" : "right", double(ui.badgeY));
        Storage::writeTextAtomic(data + "/badge-pos", pos);
    }

    void showBubble(std::string msg, int64_t now, int64_t durationMs = 2600) {
        ui.hint = std::move(msg);
        expire = (durationMs > 0) ? (now + durationMs) : 0;
        refreshHintBand();
    }

    void clearBubble() {
        expire = 0;
        if (ui.hint.empty()) return;
        ui.hint.clear();
        refreshHintBand();
    }

    void refreshHintBand() {
        RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
        renderCanvas(topBand);
        if (mode == Mode::Shape) directShape = false;
        overlay();
        hintRefresh.include(topBand);
    }

    void releaseButton(int64_t now) {
        mode = Mode::Idle;
        if (tooltipShown) {
            tooltipShown = false;
            expire = now + 2200; // Give the tooltip time to be read after lift.
            return;
        }
        if (now - downTime < 650) execute(touchAction);
    }

    void adjustWidth(float x) {
        int value = ui.widthAt(x);
        if (value == ui.halfPixels) return;
        ui.halfPixels = value;
        ui.drawWidthPreview(surface);
        pending.merge(RefreshKind::Fast, ui.widthArea());
    }

    void toggleTools() {
        execute(ui.hidden ? int(Controls::CornerToggle) : int(Controls::Hide));
    }

    void clearAnchor() {
        if (!awaitingEnd) return;
        canvas.render(surface, preview);
        pending.merge(RefreshKind::Fast, preview);
        preview = {};
        awaitingEnd = false;
    }

    NoteLibrary library;

    void clearSelection() {
        ui.selecting = false;
        ui.selectingFolders = false;
        ui.selectedIds.clear();
    }

    std::vector<std::string> allFolderNames() const {
        std::vector<std::string> names;
        names.reserve(ui.folderCards.size());
        for (const auto& f : ui.folderCards) names.push_back(f.name);
        return names;
    }

    bool moveNotesToFolder(const std::unordered_set<std::string>& ids, const std::string& dest) {
        size_t failed = 0;
        size_t moved = 0;
        std::error_code ec;
        for (const auto& id : ids) {
            const std::string path = data + "/" + id + ".folder";
            if (dest.empty()) {
                ec.clear();
                std::filesystem::remove(path, ec);
                if (ec && ec != std::errc::no_such_file_or_directory) ++failed;
                else ++moved;
            } else if (!Storage::writeTextAtomic(path, dest)) {
                ++failed;
            } else {
                ++moved;
            }
        }
        if (failed) {
            ui.hint = "Could not move " + std::to_string(failed) +
                      (failed == 1 ? " note." : " notes.");
        } else {
            ui.hint = "Moved " + std::to_string(moved) +
                      (moved == 1 ? " note" : " notes") +
                      (dest.empty() ? " to Home" : (" to " + dest));
        }
        expire = lastInput + 2200;
        return failed == 0;
    }

    void listNotes() {
        std::vector<NoteLibrary::FolderInfo> folders;
        if (!library.scan(data, folders)) ui.hint = "Some notes could not be listed.";
        ui.librarySize = library.size();
        ui.resumeId = current;
        if (current.empty()) Storage::readFile(data + "/last-board", ui.resumeId, 256);
        if (!library.contains(ui.resumeId)) ui.resumeId.clear();
        if (!ui.resumeId.empty()) {
            ui.resumeTitle = NoteLibrary::title(data, ui.resumeId);
            std::string folder;
            if (Storage::readFile(data + "/" + ui.resumeId + ".folder", folder, 48) && !folder.empty())
                ui.resumeTitle = folder + " / " + ui.resumeTitle;
            uint32_t header[4];
            std::ifstream input(data + "/" + ui.resumeId + ".indb", std::ios::binary);
            if (input.read(reinterpret_cast<char*>(header), sizeof header) &&
                header[0] == Storage::kDocumentMagic && header[1] == Storage::kDocumentVersion &&
                header[2] > 1 && header[2] <= 512 && header[3] < header[2])
                ui.resumeTitle += "    " + std::to_string(readPosition(data + "/" + ui.resumeId, header[2], header[3])+1) + "/" + std::to_string(header[2]);
        }
        ui.folderCards.clear();
        ui.folderCards.reserve(folders.size());
        bool currentFolderExists = ui.currentFolder.empty();
        for (auto& f : folders) {
            if (f.name == ui.currentFolder) currentFolderExists = true;
            ui.folderCards.push_back({std::move(f.name), f.count});
        }
        if (!currentFolderExists) ui.currentFolder.clear();
        ui.folderPage = std::clamp(ui.folderPage, 0, std::max(0, ui.folderPageCount() - 1));
        filterNotes(current);
    }

    void filterNotes(const std::string& focus = {}) {
        ui.notes.clear();
        ui.page = 0;
        thumbnailPage = -1;
        library.filter(ui.globalSearch && !ui.search.empty() ? "" : ui.currentFolder, ui.search, ui.alphabetic,
                       [&](const auto& id, const auto& title, const auto& folder) {
                           if (id == focus) ui.page = int(ui.notes.size()) / Controls::notesPageSize;
                           ui.notes.push_back({id, title, folder, {}});
                       });
        loadVisibleThumbnails();
    }

    int thumbnailPage = -1;

    void changePage(int target) {
        ui.page = std::clamp(target, 0, std::max(0, ui.pageCountForScreen()-1));
        if (atHome() && ui.screen == Controls::Screen::Library) loadVisibleThumbnails();
    }

    void loadVisibleThumbnails() {
        constexpr int count = Controls::notesPageSize;
        if (thumbnailPage == ui.page) return;
        if (thumbnailPage >= 0)
            for (int i = thumbnailPage*count; i < (thumbnailPage+1)*count && i < int(ui.notes.size()); ++i)
                ui.notes[i].thumb.reset();
        thumbnailPage = ui.page;
        for (int i = ui.page*count; i < (ui.page+1)*count && i < int(ui.notes.size()); ++i) {
            auto& row = ui.notes[i];
            row.thumb = Storage::loadThumbnail(data + "/" + row.id + ".thumb");
        }
    }

    bool switchBoard(const std::string& name, bool create) {
        if (name.empty()) {
            ui.hint = "Cannot access the note folder.";
            return false;
        }
        if (!forceSave()) return false;
        if (!create) {
            if (loadBoard(name)) return true;
            ui.hint = "Could not read note.";
            return false;
        }
        NotebookDocument next;
        auto& page = next.activePage()->canvas;
        page.bg_template = canvas.bg_template;
        if (!Storage::saveDocument(data + "/" + name + ".indb", next)) {
            ui.hint = "Could not create note.";
            return false;
        }
        activateBoard(name, std::move(next), true);
        ui.search.clear();
        return true;
    }

    void openNextValidNote() {
        for (const auto& name : Storage::listNotebooks(data))
            if (loadBoard(name)) return;
        // Stay on Home when every remaining file is unreadable.
        current.clear();
        originalPage.reset();
        inactivePages.clear();
        document = {};
        canvas = {};
        saved = false;
        ui.hint = "No readable notes. Tap + to start one.";
    }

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
                auto p = it->path();
                auto kind = classifyImport(p.native());
                if (kind == ImportKind::Unknown) continue;
                std::error_code err;
                if (it->is_regular_file(err))
                    ui.files.push_back({dir.filename().string() + " / " + p.filename().string(), p.string()});
            }
            std::sort(ui.files.begin() + start, ui.files.end(),
                      [](const auto& a, const auto& b) { return a.name < b.name; });
        }
        ui.panel = Controls::Panel::Images;
    }

    void startDraft(BoardItem item, size_t index) {
        int canvasH = surface.height;
        draft.begin(std::move(item), index, canvas.items.size(), surface.width, canvasH, canvas.camera);
        ui.existing = draft.existing;
        ui.textItem = !draft.item.text.empty();
        ui.panel = Controls::Panel::Place;
        ui.hidden = false;
        ui.hint.clear();
    }

    void paintDraft(bool wireframeMode = false) {
        bool useWire = wireframeMode && draft.item.text.empty();
        RectI changed = draft.paint(surface, background, canvas.camera, surface.height, useWire, lastInput);
        if (changed.empty()) return;
        if (ui.overChrome(changed)) overlay();
        pending.merge(useWire ? RefreshKind::Handwrite
                              : (wireframeMode ? RefreshKind::Fast : RefreshKind::Partial),
                      changed);
    }

    RectI selectionBox(const RectF& bounds) const {
        auto a = canvas.camera.worldToScreen(bounds.x0, bounds.y0);
        auto b = canvas.camera.worldToScreen(bounds.x1, bounds.y1);
        return {int(std::floor(a.x)), int(std::floor(a.y)), int(std::ceil(b.x)), int(std::ceil(b.y))};
    }

    bool startLassoTransform(Vec2 pos) {
        RectF bounds = canvas.selectionBounds();
        RectI box = selectionBox(bounds);
        RectI center{box.x0 + box.width() / 4, box.y0 + box.height() / 4,
                     box.x1 - box.width() / 4, box.y1 - box.height() / 4};
        auto corner = center.contains(int(pos.x), int(pos.y)) ? DraftController::Corner::None :
                      DraftController::hitCorner(pos, box);
        if (corner == DraftController::Corner::None && !box.expanded(20).contains(int(pos.x), int(pos.y)))
            return false;
        lasso = {};
        lasso.bounds = bounds;
        if (corner != DraftController::Corner::None) {
            lasso.anchor = DraftController::oppositeCorner(corner, bounds);
            lasso.diagonal = Vec2{int(corner) & 1 ? bounds.x1 : bounds.x0,
                                  int(corner) & 2 ? bounds.y1 : bounds.y0} - lasso.anchor;
        }
        origin = last = pos;
        mode = Mode::LassoDrag;
        return true;
    }

    void paintLasso(int64_t now) {
        if (mode != Mode::LassoDrag || !lasso.dirty || now < lasso.nextPaint) return;
        RectI changed;
        if (!lasso.cached) {
            // Erase the source selection once. Then only restore and draw the outline.
            changed = selectionBox(lasso.bounds).expanded(DraftController::kWireRefreshPad)
                          .clipped(surface.width, surface.height);
            canvas.render(surface, changed, nullptr, -1, false, true);
            lasso.cached = true;
            overlay();
            background = surface;
        }
        auto box = selectionBox(lasso.transformed());
        auto dirty = box.expanded(DraftController::kWireRefreshPad).clipped(surface.width, surface.height);
        DraftController::drawHandles(surface, lasso.wireBox, surface.height, true, &background);
        lasso.wireBox = box;
        DraftController::drawHandles(surface, box, surface.height, true);
        changed.include(lasso.painted);
        changed.include(dirty);
        lasso.swept.include(changed);
        lasso.painted = dirty;
        lasso.dirty = false;
        lasso.nextPaint = now + 24;
        pending.merge(RefreshKind::Handwrite, changed);
    }

    void itemAction(int action) {
        using C = Controls;
        if (action == C::EditText) {
            askText(PromptCanvasLabel, "Edit text", draft.item.text, 120);
            return;
        }
        if (action == C::Accept || (action == C::Remove && ui.existing)) {
            if (!canvas.changeItem(draft.index, action == C::Accept ? &draft.item : nullptr)) {
                ui.hint = "This note is full. Try a smaller image or a new note.";
                rebuildFull();
                return;
            }
        } else if (action != C::Cancel) {
            return;
        }
        draft.reset();
        ui.panel = C::Panel::None;
        ui.hint.clear();
        ui.tool = art::Pen;
        rebuildFull();
    }

    // Document, toolbar, and note actions.
    void editDocument(int action, RectI dirty) {
        using C = Controls;
        ui.panel = C::Panel::Document;
        bool repaintPage = false;
        const auto* layer = canvas.findLayer(canvas.activeLayerId);
        if (!layer) return;
        bool confirmed = ui.confirmRemoval;
        ui.confirmRemoval = false;
        switch (action) {
            case C::LayersTab:
                ui.showLayers = !ui.showLayers;
                break;
            case C::RenameLayer:
                if (!askText(PromptLayerName, "Layer name", layer->name, 48)) ui.hint = "Keyboard unavailable.";
                break;
            case C::LayerRow: case C::LayerRow+1: case C::LayerRow+2: {
                size_t index = ui.layerStart + action - C::LayerRow;
                if (index < canvas.layers.size()) canvas.setActiveLayer(canvas.layers[index].id);
                break;
            }
            case C::JumpLayer:
                if (!askText(PromptLayerNumber, "Go to layer", std::to_string(ui.layerNumber), 2))
                    ui.hint = "Keyboard unavailable.";
                break;
            case C::JumpDocument:
            case C::RenamePage: {
                bool jump = action == C::JumpDocument;
                if (!askText(jump ? PromptDocumentPage : PromptPageName, jump ? "Go to page" : "Page name",
                             jump ? std::to_string(document.active+1) : ui.pageTitle, jump ? 3 : 48))
                    ui.hint = "Keyboard unavailable.";
                break;
            }
            case C::GridPage: case C::GridPage+1: case C::GridPage+2:
                repaintPage = withDocument([&](auto& doc) { return doc.switchTo(ui.gridStart + action - C::GridPage); });
                ui.panel = C::Panel::None;
                break;
            case C::RemovePage: ui.confirmRemoval = !confirmed; break;
            case C::ConfirmRemove:
                if (confirmed) repaintPage = withDocument([](auto& doc) { return doc.removeActive(); });
                break;
            case C::RestorePage:
                if (document.canRestorePage()) repaintPage = withDocument([](auto& doc) { return doc.undo(); });
                break;
            case C::DocumentPagePrev:
            case C::DocumentPageNext: {
                bool next = action == C::DocumentPageNext;
                if (next ? document.active + 1 >= document.pageCount() : !document.active) {
                    ui.hint = next ? "At the last page" : "At the first page";
                    break;
                }
                size_t target = next ? document.active + 1 : document.active - 1;
                repaintPage = withDocument([&](auto& doc) { return doc.switchTo(target); });
                break;
            }
            case C::DocumentAddPage:
                repaintPage = withDocument([](auto& doc) { return doc.addPage() != nullptr; });
                if (!repaintPage) ui.hint = "Notebook has reached the page limit.";
                break;
            case C::DocumentLayerPrev:
            case C::DocumentLayerNext: {
                size_t i = size_t(layer - canvas.layers.data());
                bool next = action == C::DocumentLayerNext;
                if (next ? i + 1 >= canvas.layers.size() : !i)
                    ui.hint = next ? "At the last layer" : "At the first layer";
                else canvas.setActiveLayer(canvas.layers[next ? i+1 : i-1].id);
                break;
            }
            case C::DocumentAddLayer:
                if (!canvas.addLayer()) ui.hint = "Page has reached the layer limit.";
                break;
            case C::LayerEye: case C::LayerEye+1: case C::LayerEye+2:
            case C::LayerLock: case C::LayerLock+1: case C::LayerLock+2: {
                bool lock = action >= C::LayerLock;
                size_t index = ui.layerStart + action - (lock ? C::LayerLock : C::LayerEye);
                if (index >= canvas.layers.size()) break;
                const auto& row = canvas.layers[index];
                if (lock) canvas.setLayerLocked(row.id, !row.locked);
                else repaintPage = canvas.setLayerVisible(row.id, !row.visible);
                break;
            }
        }
        if (!ui.hint.empty()) expire = lastInput + 1800;
        if (repaintPage) {
            rebuildFull();
            return;
        }
        dirty.include(ui.chromeRect(ui.panel));
        renderCanvas(dirty);
        overlay();
        pending.merge(RefreshKind::Partial, dirty);
    }

    FileJob fileJob;

    void previewPDF() {
        ui.exportPreview.resize(180, 240);
        size_t index = ui.pdfFirst - 1;
        renderPagePreview(index, ui.exportPreview);
    }

    void chooseExport(int format) {
        ui.format = format;
        const char* extension = format == Controls::AsSVG ? ".svg" : format == Controls::AsPDF ? ".pdf"
                                : format == Controls::AsNotebook ? ".indb" : ".png";
        if (format == Controls::AsPDF) {
            ui.pdfFirst = 1;
            ui.pdfLast = document.pageCount();
            previewPDF();
        }
        std::error_code ec;
        for (int copy = 1; copy <= 9999; ++copy) {
            auto suffix = copy == 1 ? std::string{} : "-" + std::to_string(copy);
            auto filename = (format == Controls::AsNotebook ? "Images/" : "") + current + suffix + extension;
            if (std::filesystem::exists(data + "/" + filename, ec)) continue;
            if (ec) break;
            ui.exportName = std::move(filename);
            ui.screen = Controls::Screen::Confirm;
            return;
        }
        ui.hint = "Cannot create another copy.";
    }

    void finishFileJob(int64_t now) {
        fileJob.finish();
        ui.panel = Controls::Panel::None;
        ui.screen = Controls::Screen::Library;
        ui.hint.clear();
        if (ui.importing && fileJob.ok && !fileJob.cancelled()) {
            startDraft({{}, 1.0f, {}, std::move(fileJob.image)}, canvas.items.size());
        } else if (!ui.importing && fileJob.ok) {
            ui.hint = "Saved " + ui.exportName;
        } else if (!fileJob.cancelled()) {
            ui.hint = ui.importing ? "Could not open the image. Try a smaller PNG, JPG or BMP."
                                   : "Export failed. Check free space.";
        }
        fileJob.image.reset();
        expire = now + 2800;
        rebuildFull();
    }

    template<class Work>
    void startFileJob(bool importing, Work work) {
        ui.importing = importing;
        ui.panel = Controls::Panel::Menu;
        ui.screen = Controls::Screen::Working;
        ui.hint.clear();
        bool background = host_ && host_->periodicTicks;
        fileJob.start(std::move(work), background);
        if (!background) finishFileJob(lastInput);
        else rebuildFull();
    }

    void exportCopy() {
        const auto path = data + "/" + ui.exportName;
        std::error_code ec;
        if (std::filesystem::exists(path, ec) || ec) {
            ui.hint = "File already exists. Choose the format again.";
            return;
        }
        int format = ui.format;
        Storage::NotebookSnapshot snap;
        if (format == Controls::AsSVG || format == Controls::AsPNG) snap = Storage::snapshot(canvas);
        startFileJob(false, [path, format, snap = std::move(snap), source = documentPath(),
                             first = ui.pdfFirst, last = ui.pdfLast, w = surface.width, h = surface.height]
                             (const std::atomic<bool>& cancel) mutable {
            auto temp = path + ".exporting";
            bool ok = false;
            if (format == Controls::AsPDF) ok = exportPDF(temp, source, first, last, cancel);
            else if (format == Controls::AsNotebook) ok = copyNotebook(source, temp, cancel);
            else {
                Canvas page;
                if (!snap.valid || !Storage::parseNotebook(snap.head, page, false)) return false;
                page.items = std::move(snap.items);
                if (format == Controls::AsSVG) ok = Storage::exportSVG(temp, page);
                else {
                    Surface8 view;
                    view.resize(w, h);
                    page.render(view, {0,0,w,h});
                    ok = Storage::exportPNG(temp, view);
                }
            }
            if (!ok) return false;
            std::error_code ec;
            if (!cancel && !std::filesystem::exists(path, ec) && !ec && ::rename(temp.c_str(), path.c_str()) == 0)
                return true;
            ::unlink(temp.c_str());
            return false;
        });
    }

    std::vector<std::string> trashed;

    void browseTrash() {
        ui.screen = Controls::Screen::Trash;
        trashed = Trash::list(data);
        ui.trashCount = trashed.size();
        if (trashed.empty()) return;
        ui.trashIndex = std::min(ui.trashIndex, trashed.size() - 1);
        const auto& id = trashed[ui.trashIndex];
        if (!Storage::readFile(data + "/.trash/" + id + ".title", ui.trashTitle, 256))
            ui.trashTitle = id.substr(id.find('-') + 1);
        ui.trashBytes = Trash::bytes(data, id);
    }

    bool homeAction(int action) {
        using C = Controls;
        using S = C::Screen;
        ui.hint.clear();
        expire = 0;
        switch (action) {
        case C::ContinueNote:
            if (current == ui.resumeId || switchBoard(ui.resumeId, false)) ui.panel = C::Panel::None;
            break;
        case C::SearchScope:
            ui.globalSearch = !ui.globalSearch;
            filterNotes();
            break;
        case C::ShowTrash:
            ui.trashIndex = 0;
            browseTrash();
            break;
        case C::PurgeNote: ui.screen = S::Purge; break;
        case C::ConfirmPurge:
            if (ui.screen == S::Purge && ui.trashIndex < trashed.size()) {
                if (!Storage::deleteNotebook(data + "/.trash", trashed[ui.trashIndex]))
                    ui.hint = "Could not delete note.";
                browseTrash();
            }
            break;
        case C::RestoreNote:
            if (ui.screen == S::Trash && ui.trashIndex < trashed.size()) {
                if (Trash::restore(data, trashed[ui.trashIndex], unusedName())) {
                    ui.screen = S::Library;
                    ui.currentFolder.clear();
                    ui.search.clear();
                    listNotes();
                    ui.hint = "Note restored";
                    expire = lastInput + 2200;
                } else ui.hint = "Could not restore note.";
            }
            break;
        case C::DismissHint: break;
        case art::Menu:
            if (!current.empty()) ui.panel = C::Panel::None;
            break;
        case C::ExitHome: exitApp(); return true;
        case C::WelcomeDone:
            if (!Storage::writeTextAtomic(data+"/welcomed", "1")) ui.hint = "Could not save guide preference.";
            ui.screen = S::Library;
            listNotes();
            break;
        case C::RetrySave:
            if (forceSave()) {
                ui.panel = C::Panel::None;
                ui.hint = "Saved";
                expire = lastInput + 2000;
            }
            break;
        case C::RescueCopy: {
            auto name = unusedName();
            if (!name.empty() && withDocument([&](auto& doc) {
                    return Storage::saveDocument(data + "/" + name + ".indb", doc);
                })) {
                current = name;
                saved = true;
                canvas.dirty_flag = document.dirty = false;
                saveDeadline = 0;
                Storage::writeTextAtomic(data + "/last-board", current);
                ui.panel = C::Panel::None;
                ui.hint = "Saved as " + name;
                expire = lastInput + 2600;
            } else ui.hint = "Could not save a copy.";
            break;
        }
        case C::Back:
            if (ui.screen == S::Working) { fileJob.requestCancel(); break; }
            if (ui.screen == S::SaveError) {
                ui.panel = C::Panel::None;
                ui.hint = "Unsaved changes";
                break;
            }
            if (ui.screen == S::Purge) ui.screen = S::Trash;
            else if (ui.screen == S::Trash) ui.screen = S::Settings;
            else if (ui.screen == S::MoveFolder) {
                ui.screen = S::Library;
                changePage(savedNotePage_);
            } else if (ui.screen == S::Delete) {
                ui.deletingNote.clear();
                ui.deletingFolders = false;
                ui.deletingFolderNoteCount = 0;
                ui.canDeleteFolderContents = false;
                ui.screen = S::Library;
            } else if (ui.screen == S::Library && ui.selecting) {
                clearSelection();
            } else if (ui.screen == S::Library && !ui.currentFolder.empty()) {
                ui.search.clear();
                ui.currentFolder.clear();
                filterNotes(current);
            } else if (ui.screen == S::Confirm) ui.screen = S::Format;
            else if (ui.screen == S::Format) ui.panel = C::Panel::None;
            else if (ui.screen == S::Library || ui.screen == S::Welcome) {
                if (current.empty()) exitApp();
                else ui.panel = C::Panel::None;
            } else {
                ui.screen = S::Library;
            }
            break;
        case C::ExitFolder:
            clearSelection();
            ui.search.clear();
            ui.currentFolder.clear();
            filterNotes(current);
            break;
        case C::FolderPrev:
        case C::FolderNext:
            ui.folderPage = std::clamp(ui.folderPage + (action == C::FolderPrev ? -1 : 1),
                                       0, std::max(0, ui.folderPageCount() - 1));
            break;
        case C::NewFolder:
            if (!askText(PromptNewFolder, "New folder", "", 48))
                ui.hint = "Keyboard unavailable.";
            break;
        case C::RenameFolder: {
            std::string target;
            if (ui.selecting && ui.selectingFolders && ui.selectedIds.size() == 1)
                target = *ui.selectedIds.begin();
            else if (!ui.currentFolder.empty())
                target = ui.currentFolder;
            else
                break;
            renameFolderTarget_ = target;
            if (!askText(PromptRenameFolder, "Rename folder", renameFolderTarget_, 48)) {
                renameFolderTarget_.clear();
                ui.hint = "Keyboard unavailable.";
            }
            break;
        }
        case C::MoveSelected:
            if (ui.screen == S::Actions && ui.menuIndex < ui.notes.size()) {
                ui.selecting = true;
                ui.selectedIds = {ui.notes[ui.menuIndex].id};
            }
            if (ui.selecting && !ui.selectingFolders && !ui.selectedIds.empty()) {
                ui.pickerFolders.clear();
                for (const auto& f : ui.folderCards)
                    if (f.name != ui.currentFolder) ui.pickerFolders.push_back(f.name);
                savedNotePage_ = ui.page;
                ui.page = 0;
                ui.screen = S::MoveFolder;
            }
            break;
        case C::MoveToRoot:
            if (ui.screen == S::MoveFolder && !ui.selectedIds.empty()) {
                bool ok = moveNotesToFolder(ui.selectedIds, "");
                clearSelection();
                ui.screen = S::Library;
                ui.currentFolder.clear();
                listNotes();
                if (ok) {
                    ui.hint = "Moved to Home";
                    expire = lastInput + 2200;
                }
            }
            break;
        case C::DeleteSelected:
            if (ui.selectingFolders && !ui.selectedIds.empty()) {
                ui.deletingNote.clear();
                ui.deletingFolderNoteCount = library.notesInFolders(ui.selectedIds).size();
                ui.canDeleteFolderContents = (ui.librarySize > ui.deletingFolderNoteCount);
                ui.deletingFolders = true;
                ui.screen = S::Delete;
            } else if (!ui.selectingFolders && !ui.selectedIds.empty() &&
                       ui.selectedIds.size() < ui.librarySize) {
                ui.deletingNote.clear();
                ui.deletingFolders = false;
                ui.deletingFolderNoteCount = 0;
                ui.screen = S::Delete;
            }
            break;
        case C::ConfirmDeleteKeepNotes:
            if (ui.screen == S::Delete && ui.deletingFolders && !ui.selectedIds.empty()) {
                const size_t folderCount = ui.selectedIds.size();
                const size_t noteCount = ui.deletingFolderNoteCount;
                auto ids = library.notesInFolders(ui.selectedIds);
                size_t failures = 0;
                for (const auto& id : ids) {
                    std::error_code ec;
                    std::filesystem::remove(data + "/" + id + ".folder", ec);
                    if (ec) ++failures;
                }
                std::vector<std::string> remaining;
                for (auto& name : allFolderNames())
                    if (!ui.selectedIds.contains(name)) remaining.push_back(std::move(name));
                bool savedOk = !failures && Storage::saveFolders(data, remaining);
                if (ui.selectedIds.contains(ui.currentFolder)) ui.currentFolder.clear();
                clearSelection();
                ui.deletingFolders = false;
                ui.deletingFolderNoteCount = 0;
                ui.canDeleteFolderContents = false;
                ui.screen = S::Library;
                listNotes();
                if (failures) {
                    ui.hint = "Could not move " + std::to_string(failures) + " to Home. Folders kept.";
                } else if (!savedOk) {
                    ui.hint = "Could not update folders.";
                } else {
                    ui.hint = folderCount > 1
                        ? (noteCount > 0 ? "Deleted folders (notes kept)" : "Deleted folders")
                        : (noteCount > 0 ? "Deleted folder (notes kept)" : "Deleted folder");
                }
                expire = lastInput + 2200;
            }
            break;
        case C::ConfirmDeleteWithNotes:
            if (ui.screen == S::Delete && ui.deletingFolders && !ui.selectedIds.empty() &&
                ui.canDeleteFolderContents) {
                const size_t folderCount = ui.selectedIds.size();
                auto ids = library.notesInFolders(ui.selectedIds);
                if (ids.size() >= ui.librarySize) {
                    ui.hint = "Cannot delete all notes.";
                    expire = lastInput + 2200;
                    break;
                }
                saver.flush();
                bool deletedCurrent = false;
                size_t failed = 0;
                std::unordered_set<std::string> failedFolders;
                for (const auto& folder : ui.selectedIds) {
                    for (const auto& id : library.notesInFolder(folder)) {
                        if (!Trash::put(data, id)) {
                            ++failed;
                            failedFolders.insert(folder);
                        } else if (id == current) {
                            deletedCurrent = true;
                        }
                    }
                }
                std::vector<std::string> remaining;
                for (auto& name : allFolderNames()) {
                    if (!ui.selectedIds.contains(name) || failedFolders.contains(name))
                        remaining.push_back(std::move(name));
                }
                bool savedOk = Storage::saveFolders(data, remaining);
                if (ui.selectedIds.contains(ui.currentFolder) && !failedFolders.contains(ui.currentFolder))
                    ui.currentFolder.clear();
                if (deletedCurrent) openNextValidNote();
                clearSelection();
                ui.deletingFolders = false;
                ui.deletingFolderNoteCount = 0;
                ui.canDeleteFolderContents = false;
                ui.screen = S::Library;
                listNotes();
                if (failed)
                    ui.hint = "Could not delete some notes.";
                else if (!savedOk)
                    ui.hint = "Could not update folders.";
                else
                    ui.hint = folderCount > 1 ? "Deleted folders and notes" : "Deleted folder and notes";
                expire = lastInput + 2200;
            }
            break;
        case C::Preferences: ui.screen = S::Settings; break;
        case C::ShowGuide: ui.screen = S::Welcome; break;
        case C::ThemePaper:
        case C::ThemeInk:
            ui.inkTheme = action == C::ThemeInk;
            if (!Storage::writeTextAtomic(data+"/home-theme", ui.inkTheme ? "1" : "0"))
                ui.hint = "Could not save theme.";
            break;
        case C::SortNotes:
            ui.alphabetic = !ui.alphabetic;
            if (!Storage::writeTextAtomic(data + "/alphabetic", ui.alphabetic ? "1" : "0"))
                ui.hint = "Could not save sort order.";
            else
                ui.hint = ui.alphabetic ? "Sorted A to Z" : "Sorted by recent";
            expire = lastInput + 2200;
            filterNotes(current);
            break;
        case C::SearchNotes:
            ui.globalSearch = false;
            if (!ui.search.empty()) {
                ui.search.clear();
                filterNotes(current);
            } else if (!askText(PromptSearch, "Search note titles", "", 48))
                ui.hint = "Keyboard unavailable.";
            break;
        case C::ConfirmDelete:
            if (ui.screen == S::Delete) {
                if (!ui.deletingNote.empty() && ui.librarySize > 1) {
                    auto id = std::move(ui.deletingNote);
                    ui.deletingNote.clear();
                    saver.flush();
                    if (!Trash::put(data, id)) ui.hint = "Could not delete note.";
                    else if (id == current) openNextValidNote();
                    clearSelection();
                    ui.deletingFolders = false;
                    ui.deletingFolderNoteCount = 0;
                    ui.screen = S::Library;
                    listNotes();
                } else if (!ui.deletingFolders && ui.selecting && !ui.selectingFolders &&
                           !ui.selectedIds.empty() && ui.selectedIds.size() < ui.librarySize) {
                    saver.flush();
                    bool deletedCurrent = false;
                    size_t failed = 0;
                    for (const auto& id : ui.selectedIds) {
                        if (!Trash::put(data, id)) ++failed;
                        else if (id == current) deletedCurrent = true;
                    }
                    if (deletedCurrent) openNextValidNote();
                    clearSelection();
                    ui.deletingNote.clear();
                    ui.deletingFolders = false;
                    ui.deletingFolderNoteCount = 0;
                    ui.screen = S::Library;
                    listNotes();
                    if (failed) {
                        ui.hint = "Could not delete some notes.";
                        expire = lastInput + 2200;
                    }
                }
            }
            break;
        case C::Previous:
        case C::Next:
            if (ui.screen == S::Trash) {
                if (action == C::Previous && ui.trashIndex) --ui.trashIndex;
                if (action == C::Next) ++ui.trashIndex;
                browseTrash();
                break;
            }
            changePage(ui.page + (action == C::Previous ? -1 : 1));
            break;
        case C::New:
            clearSelection();
            if (switchBoard(unusedName(), true)) {
                if (!ui.currentFolder.empty() &&
                    !Storage::writeTextAtomic(data + "/" + current + ".folder", ui.currentFolder)) {
                    ui.hint = "Created note, but could not assign folder.";
                    expire = lastInput + 2200;
                }
                ui.panel = C::Panel::None;
                ui.screen = S::Library;
            }
            break;
        case C::PDFRange:
            if (!askText(PromptPDFRange, "Page or range", std::to_string(ui.pdfFirst) + "-" +
                         std::to_string(ui.pdfLast), 12)) ui.hint = "Keyboard unavailable.";
            break;
        case C::AsSVG: case C::AsPNG: case C::AsPDF: case C::AsNotebook:
            chooseExport(action);
            break;
        case C::WriteExport: exportCopy(); break;
        default:
            if (ui.screen == S::MoveFolder && action >= C::FolderPickRow && action < C::Note) {
                int idx = ui.page * C::pageSize + (action - C::FolderPickRow);
                if (idx >= 0 && idx < int(ui.pickerFolders.size()) && !ui.selectedIds.empty()) {
                    std::string folder = ui.pickerFolders[idx];
                    bool ok = moveNotesToFolder(ui.selectedIds, folder);
                    clearSelection();
                    ui.screen = S::Library;
                    listNotes();
                    if (ok) {
                        ui.hint = "Moved to " + folder;
                        expire = lastInput + 2200;
                    }
                }
                break;
            }
            if (ui.screen == S::Library && action >= C::FolderCard && action < C::FolderPickRow) {
                int idx = ui.folderPage * C::folderPageSize + action - C::FolderCard;
                if (idx >= 0 && idx < int(ui.folderCards.size())) {
                    if (ui.selecting && ui.selectingFolders) {
                        const auto& name = ui.folderCards[idx].name;
                        if (!ui.selectedIds.erase(name)) ui.selectedIds.insert(name);
                        if (ui.selectedIds.empty()) clearSelection();
                    } else if (!ui.selecting) {
                        ui.currentFolder = ui.folderCards[idx].name;
                        ui.search.clear();
                        filterNotes(current);
                    }
                }
                break;
            }
            return false;
        }
        rebuildFull();
        return true;
    }

    void execute(int action) {
        if (action == Controls::JumpPage) {
            ui.hint.clear();
            if (!askText(PromptPage, "Go to page", std::to_string(ui.page+1), 8)) {
                ui.hint = "Keyboard unavailable.";
                rebuildFull();
            }
            return;
        }
        if (atHome() && homeAction(action)) return;
        if (action == Controls::DismissHint) {
            clearBubble();
            return;
        }
        if (placing() || ui.panel == Controls::Panel::Pick) {
            itemAction(action);
            return;
        }
        if (awaitingEnd) {
            clearAnchor();
            if (action == art::Undo || action == ui.tool) return;
        }
        using Panel = Controls::Panel;
        bool hadHint = !ui.hint.empty();
        Panel old = ui.panel;
        RectI oldChrome = ui.chromeRect(old);
        ui.panel = Panel::None;
        ui.hint.clear();
        expire = 0;

        if (hadHint) {
            RectI band{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
            renderCanvas(band);
            hintRefresh.include(band);
        }
        if (old == Panel::Lasso) {
            if (action == Controls::RotateInk || action == Controls::ApplyWidth) {
                auto bounds = canvas.selectionBounds();
                Vec2 center{(bounds.x0 + bounds.x1) / 2, (bounds.y0 + bounds.y1) / 2};
                bool rotate = action == Controls::RotateInk;
                if (!canvas.transformSelection(center, {}, 1, rotate, rotate ? 0.f : ui.inkWidth())) {
                    ui.hint = "Select only ink for this edit.";
                    expire = lastInput + 1800;
                }
                ui.panel = Panel::Lasso;
                rebuildFull();
                return;
            }
            if (action != Controls::LassoDup && action != Controls::LassoDelete) {
                // Clear the selection box before switching tools.
                canvas.clearSelection();
                rebuildFull();
                if (action == Controls::LassoDone || action == Controls::Cancel || action < 0) return;
            }
            if (action == Controls::LassoDup) {
                bool duplicated = canvas.duplicateSelection({36.0f / canvas.camera.zoom, 36.0f / canvas.camera.zoom});
                ui.panel = Controls::Panel::Lasso;
                ui.hint = duplicated ? "Selection duplicated" : "Too many items or image pixels to duplicate.";
                expire = lastInput + 1800;
                rebuildFull();
                return;
            }
            if (action == Controls::LassoDelete) {
                canvas.deleteSelection();
                ui.panel = Controls::Panel::None;
                ui.hint = "Selection deleted";
                expire = lastInput + 1800;
                rebuildFull();
                return;
            }
        }

        if (ui.hidden && (action == Controls::CornerToggle || action == art::Menu)) {
            ui.hidden = false;
            ui.badgeHidden = false;
            RectI dirty = oldChrome;
            dirty.include(ui.chromeRect(ui.panel));
            canvas.render(surface, dirty);
            overlay();
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }

        if (action >= Controls::File && action < Controls::File + Controls::pageSize) {
            size_t idx = size_t(ui.page * Controls::pageSize + action - Controls::File);
            if (idx < ui.files.size()) {
                ui.panel = old;
                if (host_ && host_->presentImmediate) {
                    ui.hint = "Opening file...";
                    rebuildFull(RefreshKind::Fast);
                    flushNow();
                }
                ui.panel = Panel::None;
                const auto kind = classifyImport(ui.files[idx].path);
                if (kind == ImportKind::Image) {
                    startFileJob(true, [job = &fileJob, path = ui.files[idx].path](const auto& cancel) {
                        if (cancel) return false;
                        job->image = importImage(path);
                        return bool(job->image);
                    });
                    return;
                } else if (kind == ImportKind::Page) {
                    Canvas imported;
                    if (Storage::loadNotebook(ui.files[idx].path, imported)) {
                        std::string name = ui.files[idx].name;
                        if (name.rfind(" / ") != std::string::npos)
                            name = name.substr(name.rfind(" / ") + 3);
                        bool added = withDocument([&](auto& doc) {
                            return doc.addPage(std::move(imported), name) != nullptr;
                        });
                        ui.hint = added ? "Imported " + name + " as a page." : "Could not add a page.";
                    } else {
                        ui.hint = "Could not read the .inkc note.";
                    }
                } else if (kind == ImportKind::Notebook) {
                    if (!forceSave()) return;
                    NotebookDocument imported;
                    const auto& path = ui.files[idx].path;
                    bool loaded = Storage::loadDocument(path, imported, true);
                    auto nextName = loaded ? unusedName() : std::string{};
                    if (loaded && nextName.empty()) {
                        ui.panel = old;
                        ui.hint = "Cannot access the note folder.";
                    } else if (loaded) {
                        activateBoard(nextName, std::move(imported), false);
                        if (!forceSave()) return;
                        auto title = cleanTitle(std::filesystem::path(path).stem().string());
                        ui.hint = Storage::writeTextAtomic(data + "/" + current + ".title", title)
                            ? "Imported as a new notebook." : "Opened, but could not save title.";
                    } else {
                        ui.panel = old;
                        ui.hint = "Could not read the notebook.";
                    }
                } else {
                    ui.hint = "Unsupported import format.";
                }
            }
            rebuildFull();
            return;
        }

        if (action != Controls::ClearCanvas) ui.confirmClear = false;

        if (action >= Controls::MoreRow) {
            ui.menuIndex = action - Controls::MoreRow;
            ui.panel = Panel::Menu;
            ui.screen = Controls::Screen::Actions;
            rebuildFull();
            return;
        }
        if (action >= Controls::DeleteRow) {
            int idx = action - Controls::DeleteRow;
            if (idx >= 0 && idx < int(ui.notes.size()) && ui.librarySize > 1) {
                ui.deletingNote = ui.notes[idx].id;
                ui.panel = Panel::Menu;
                ui.screen = Controls::Screen::Delete;
                rebuildFull();
            }
            return;
        }

        if (action >= Controls::RenameRow) {
            int idx = action - Controls::RenameRow;
            if (idx >= 0 && idx < int(ui.notes.size())) {
                ui.screen = Controls::Screen::Library;
                renameTarget = ui.notes[idx].id;
                ui.panel = Panel::Menu;
                if (!askText(PromptNoteTitle, "Rename note", NoteLibrary::title(data, renameTarget), 48)) {
                    renameTarget.clear();
                    ui.hint = "Keyboard unavailable.";
                    rebuildFull();
                }
            }
            return;
        }

        if (action >= Controls::Note) {
            int idx = action - Controls::Note;
            if (ui.selecting) {
                if (!ui.selectingFolders && idx >= 0 && idx < int(ui.notes.size())) {
                    const auto& id = ui.notes[idx].id;
                    if (!ui.selectedIds.erase(id)) ui.selectedIds.insert(id);
                    if (ui.selectedIds.empty()) clearSelection();
                }
                ui.panel = Panel::Menu;
                rebuildFull();
                return;
            }
            if (idx >= 0 && idx < int(ui.notes.size()) && ui.notes[idx].id != current &&
                switchBoard(ui.notes[idx].id, false)) {
                if (ui.hint.empty()) ui.hint = "Opened " + NoteLibrary::title(data, current);
                expire = lastInput + 2200;
            } else if (!ui.hint.empty()) ui.panel = Panel::Menu;
            rebuildFull();
            return;
        }

        if (action >= Controls::Paper && action < Controls::Paper + 5) {
            canvas.bg_template = TemplateType(action - Controls::Paper);
            canvas.markChanged();
            if (const char* pName = Controls::actionTooltip(action)) {
                ui.hint = pName;
                expire = lastInput + 2200;
            }
            rebuildFull();
            return;
        }

        // Keep the brush panel open so the new stroke preview is visible.
        if (action >= Controls::BrushFineliner && action <= Controls::Shade5) {
            if (action == Controls::BrushFineliner)   ui.activeBrush = ToolType::Fineliner;
            if (action == Controls::BrushFountain)    ui.activeBrush = ToolType::Fountain;
            if (action == Controls::BrushPencil)      ui.activeBrush = ToolType::Pencil;
            if (action == Controls::BrushMarker)      ui.activeBrush = ToolType::Marker;
            if (action == Controls::BrushHighlighter) ui.activeBrush = ToolType::Highlighter;
            if (ui.activeBrush != ToolType::Highlighter &&
                action >= Controls::Shade0 && action <= Controls::Shade5)
                ui.inkShade = Controls::kShades[action - Controls::Shade0];
            ui.tool = art::Pen;
            ui.panel = Panel::Brushes;
            if (action >= Controls::BrushFineliner && action <= Controls::BrushHighlighter) {
                if (const char* bName = Controls::actionTooltip(action))
                    showBubble(bName, lastInput, 2200);
            }
            overlay();
            pending.merge(RefreshKind::Fast, ui.chromeRect(Panel::Brushes));
            return;
        }

        if (action >= Controls::ShapeLine && action <= Controls::ShapeAxes) {
            ui.activeShape = static_cast<ShapeKind>(action - Controls::ShapeLine);
            ui.tool = art::Line;
            if (const char* sName = Controls::actionTooltip(action)) {
                ui.hint = std::string(sName) + ": drag or tap two points";
                expire = lastInput + 2400;
            }
            canvas.render(surface, oldChrome);
            if (!ui.hint.empty()) {
                RectI topBand{0, 0, surface.width, std::min(surface.height, ui.hintBandHeight())};
                renderCanvas(topBand);
                hintRefresh.include(topBand);
            }
            overlay();
            pending.merge(RefreshKind::Fast, oldChrome);
            return;
        }

        switch (action) {
            case art::Pen:
                if (ui.tool == art::Pen && old != Panel::Brushes) ui.panel = Panel::Brushes;
                ui.tool = art::Pen;
                break;
            case art::Erase:
                if (ui.tool == art::Erase && old != Panel::Eraser) ui.panel = Panel::Eraser;
                ui.tool = art::Erase;
                break;
            case art::Circle:
                if (old != Panel::Shapes) ui.panel = Panel::Shapes;
                break;
            case art::Plus:
                if (old != Panel::Insert && old != Panel::Images) ui.panel = Panel::Insert;
                break;
            case art::Zoom:
                if (old != Panel::Scale) ui.panel = Panel::Scale;
                break;
            case art::Move:
                ui.tool = (ui.tool == art::Move) ? art::Pen : art::Move;
                break;
            case art::Gear:
                if (old != Panel::Settings) ui.panel = Panel::Settings;
                break;
            case Controls::PresetA:
            case Controls::PresetB: {
                auto preset = ui.presets[action - Controls::PresetA];
                ui.tool = art::Pen;
                ui.activeBrush = preset.brush;
                ui.halfPixels = preset.width;
                if (preset.brush != ToolType::Highlighter) ui.inkShade = preset.shade;
                break;
            }
            case Controls::StoreA:
            case Controls::StoreB: {
                int i = action - Controls::StoreA;
                auto value = std::to_string(int(ui.activeBrush)) + " " + std::to_string(ui.halfPixels)
                           + " " + std::to_string(ui.inkShade);
                if (Storage::writeTextAtomic(data + "/preset-" + std::to_string(i), value)) {
                    ui.presets[i] = {ui.activeBrush, ui.halfPixels, ui.inkShade};
                    ui.hint = i ? "Pen B saved" : "Pen A saved";
                } else ui.hint = "Could not save pen.";
                expire = lastInput + 1800;
                ui.panel = Panel::Brushes;
                break;
            }
            case Controls::DocumentOpen:
                ui.showLayers = false;
                ui.confirmRemoval = false;
                if (old != Panel::Document) ui.panel = Panel::Document;
                break;
            case Controls::LayersTab: case Controls::RenameLayer:
            case Controls::LayerRow: case Controls::LayerRow+1: case Controls::LayerRow+2:
            case Controls::GridPage: case Controls::GridPage + 1:
            case Controls::GridPage + 2:
            case Controls::JumpDocument: case Controls::JumpLayer: case Controls::RenamePage:
            case Controls::RemovePage: case Controls::ConfirmRemove: case Controls::RestorePage:
            case Controls::DocumentPagePrev:
            case Controls::DocumentPageNext:
            case Controls::DocumentAddPage:
            case Controls::DocumentLayerPrev:
            case Controls::DocumentLayerNext:
            case Controls::DocumentAddLayer:
            case Controls::LayerEye: case Controls::LayerEye+1: case Controls::LayerEye+2:
            case Controls::LayerLock: case Controls::LayerLock+1: case Controls::LayerLock+2:
                editDocument(action, oldChrome);
                return;
            case art::Menu:
                if (forceSave()) {
                    ui.screen = Controls::Screen::Library;
                    listNotes();
                    ui.panel = Panel::Menu;
                    rebuildFull();
                    return;
                }
                break;
            case Controls::WholeErase:
            case Controls::BrushErase:
                ui.brushErase = (action == Controls::BrushErase);
                Storage::writeTextAtomic(data + "/brush-eraser", ui.brushErase ? "1" : "0");
                ui.tool = art::Erase;
                ui.hint = ui.brushErase ? "Brush eraser" : "Stroke eraser";
                expire = lastInput + 2200;
                break;
            case Controls::PressureCurve:
            case Controls::TiltResponse:
            case Controls::PredictPen: {
                if (action == Controls::PressureCurve) ui.pressureCurve = (ui.pressureCurve + 1) % 3;
                if (action == Controls::TiltResponse) ui.useTilt = !ui.useTilt;
                if (action == Controls::PredictPen) ui.predictPen = !ui.predictPen;
                int profile = ui.pressureCurve + 3 * ui.useTilt + 6 * ui.predictPen;
                if (!Storage::writeTextAtomic(data + "/pen-profile", std::to_string(profile)))
                    ui.hint = "Pen settings could not be saved.";
                ui.panel = Panel::Settings;
                break;
            }
            case Controls::FingerDrawsToggle:
                fingerPrefSet = true;
                ui.fingerDraws = !ui.fingerDraws;
                Storage::writeTextAtomic(data + "/finger-draws", ui.fingerDraws ? "1" : "0");
                ui.panel = Panel::Settings;
                ui.hint = ui.fingerDraws ? "Finger drawing on" : "Finger drawing off";
                expire = lastInput + 2400;
                break;
            case Controls::AddText:
                if (!askText(PromptCanvasLabel, "Add text", "", 120))
                    ui.hint = "Keyboard unavailable.";
                break;
            case Controls::AddImage:
                listImages();
                break;
            case Controls::ImagePrev:
            case Controls::ImageNext:
                ui.panel = Panel::Images;
                changePage(ui.page + (action == Controls::ImagePrev ? -1 : 1));
                break;
            case Controls::SelectItem:
                ui.panel = Panel::Pick;
                ui.hint = "Tap to edit, or loop around ink, text or images.";
                expire = lastInput + 2600;
                break;
            case Controls::CancelClear:
                ui.panel = Panel::Eraser;
                break;
            case Controls::ClearCanvas:
                if (canvas.layerLocked(canvas.activeLayerId) ||
                    !canvas.layerVisible(canvas.activeLayerId)) {
                    ui.confirmClear = false;
                    ui.panel = Controls::Panel::Eraser;
                    ui.hint = canvas.layerLocked(canvas.activeLayerId)
                        ? "Unlock the active layer before clearing it."
                        : "Show the active layer before clearing it.";
                    expire = lastInput + 2400;
                    break;
                }
                if (!canvas.layerHasContent(canvas.activeLayerId)) {
                    ui.panel = Panel::Eraser;
                    ui.hint = "Active layer is already empty";
                    expire = lastInput + 1600;
                    break;
                }
                if (!ui.confirmClear) {
                    ui.confirmClear = true;
                    ui.panel = Panel::Eraser;
                    overlay();
                    pending.merge(RefreshKind::Fast, ui.chromeRect(Panel::Eraser));
                    if (hadHint) refreshHintBand();
                    return;
                }
                ui.confirmClear = false;
                canvas.clearLayer(canvas.activeLayerId);
                ui.panel = Panel::None;
                ui.hint = "Layer cleared. Tap with two fingers to undo.";
                expire = lastInput + 2600;
                rebuildFull();
                return;
            case art::Undo:
            case art::Redo: {
                bool redo = (action == art::Redo);
                auto bounds = canvas.historyBounds(redo);
                bool changed = redo ? canvas.redo() : canvas.undo();
                if (changed && bounds.empty()) {
                    rebuildFull();
                    return;
                }
                if (old != Panel::None || hadHint) {
                    if (changed) {
                        ui.hint = redo ? "Redone" : "Undone";
                        expire = lastInput + 1400;
                    }
                    break;
                }
                if (changed) {
                    auto dirty = screenBounds(bounds);
                    canvas.render(surface, dirty);
                    if (!ui.hidden) {
                        RectI dockStrip = ui.dockRect();
                        canvas.render(surface, dockStrip);
                        overlay();
                        dirty.include(dockStrip);
                    }
                    pending.merge(RefreshKind::Fast, dirty);
                    showBubble(redo ? "Redone" : "Undone", lastInput, 1400);
                }
                return;
            }
            case art::Fit: {
                canvas.fitContent(surface.width, surface.height, 70);
                canvas.dirty_flag = true;
                break;
            }
            case Controls::ZoomLock:
                ui.zoomLocked = !ui.zoomLocked;
                ui.panel = Panel::Scale;
                if (!Storage::writeTextAtomic(data + "/zoom-lock", ui.zoomLocked ? "1" : "0"))
                    ui.hint = "Could not save zoom lock.";
                else {
                    ui.hint = ui.zoomLocked ? "Zoom locked" : "Zoom unlocked";
                    expire = lastInput + 1800;
                }
                break;
            case Controls::Smaller:
            case Controls::Actual:
            case Controls::Larger:
                canvas.camera.zoomAt(surface.width * 0.5f, surface.height * 0.5f,
                                     action == Controls::Actual  ? (1.0f / canvas.camera.zoom)
                                     : action == Controls::Smaller ? 0.8f : 1.25f);
                canvas.camera.constrainToWorld(surface.width, surface.height);
                canvas.dirty_flag = true;
                if (action != Controls::Actual) ui.panel = Panel::Scale;
                break;
            case Controls::Refresh:
                rebuildFull(RefreshKind::Full);
                return;
            case Controls::Guide:
                ui.hint = "Two-finger tap to undo. Three to redo.";
                expire = lastInput + 4000;
                break;
            case Controls::Hide:
                ui.hidden = true;
                ui.badgeHidden = false;
                break;

            case Controls::Export: {
                std::error_code ec;
                if (!std::filesystem::exists(documentPath(), ec)) saved = false;
                if (!forceSave()) return;
                ui.panel = Panel::Menu;
                ui.screen = Controls::Screen::Format;
                rebuildFull();
                return;
            }
            case Controls::Leave:
                if (old != Panel::ConfirmExit) {
                    ui.panel = Panel::ConfirmExit;
                    break;
                }
                if (forceSave()) exitApp();
                return;
            default:
                break;
        }

        // Redraw just the dock and panel, leaving distant strokes alone.
        if (!hadHint && ui.hint.empty() &&
            action != art::Fit &&
            action != Controls::Smaller && action != Controls::Actual && action != Controls::Larger) {
            RectI dirty = oldChrome;
            dirty.include(ui.chromeRect(ui.panel));
            canvas.render(surface, dirty);
            overlay();
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }
        rebuildFull();
    }

    void contact(const PointerSample& p, bool pen) {
        Vec2 pos{p.x, p.y};
        if (mode == Mode::DragItem) {
            draft.updateMove(pos, surface.width, surface.height, canvas.camera);
            return;
        }
        if (mode == Mode::ResizeItem) {
            draft.updateResize(pos, surface.width, surface.height, canvas.camera);
            return;
        }
        if (mode == Mode::LassoDraw) {
            if ((pos - last).lengthSq() < 16.0f) return;
            Vec2 wp = canvas.camera.screenToWorld(pos.x, pos.y);
            lassoWorld.push_back(wp);
            RectI dirty = surface.drawCapsule(last.x, last.y, 1.5f, pos.x, pos.y, 1.5f, 80).expanded(2).clipped(surface.width, surface.height);
            preview.include(dirty);
            pending.merge(RefreshKind::Handwrite, dirty);
            last = pos;
            return;
        }
        if (mode == Mode::LassoDrag) {
            if ((pos - last).lengthSq() < (lasso.cached || lasso.dirty ? 1.0f : 4.0f)) return;
            last = pos;
            Vec2 delta = (pos - origin) / canvas.camera.zoom;
            if (float lenSq = lasso.diagonal.lengthSq(); lenSq > 0) {
                float span = std::max(lasso.bounds.width(), lasso.bounds.height()) * canvas.camera.zoom;
                float minScale = std::min(1.0f, DraftController::kMinScreenDim / span);
                float maxScale = std::max(1.0f, 3.0f * std::max(surface.width, surface.height) / span);
                auto d = lasso.diagonal;
                lasso.scale = std::clamp(1.0f + (delta.x * d.x + delta.y * d.y) / lenSq, minScale, maxScale);
            } else {
                lasso.delta = delta;
            }
            lasso.dirty = true;
            return;
        }
        if (mode == Mode::Button || mode == Mode::Ignore) return;
        if (mode == Mode::Sliding) { adjustWidth(pos.x); return; }
        if (mode == Mode::TouchButton) {
            if ((pos - origin).lengthSq() > 625) mode = Mode::Ignore;
            return;
        }
        if (mode == Mode::BadgeDrag) {
            moveBadge(pos);
            return;
        }

        if (mode == Mode::Idle) {
            downTime = lastInput;
            int action = ui.hit(pos);
            // The badge reappears shortly after a stroke; keep its target live meanwhile.
            if (action < 0 && badgeShowAt && ui.hidden && ui.badgeHidden && ui.panel == Controls::Panel::None &&
                ui.badgeRect().expanded(12).contains(int(pos.x), int(pos.y)))
                action = Controls::CornerToggle;

            const bool onDock = ui.dockRect().contains(int(pos.x), int(pos.y));
            if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection() && !onDock) {
                if (startLassoTransform(pos)) return;
                if (!pen) {
                    mode = Mode::TouchHold;
                    return;
                }
                canvas.clearSelection();
                ui.panel = Controls::Panel::None;
                rebuildFull();
                mode = Mode::Ignore;
                return;
            }

            if ((placing() || ui.panel == Controls::Panel::Pick) && !onDock) {
                if (!placing()) {
                    origin = last = pos;
                    lassoWorld.clear();
                    lassoWorld.push_back(canvas.camera.screenToWorld(pos.x, pos.y));
                    preview = {};
                    mode = Mode::LassoDraw;
                    return;
                }
                if (!ui.hint.empty()) {
                    ui.hint.clear();
                    rebuildFull(RefreshKind::Fast);
                }
                if (draft.startInteraction(pos, canvas.camera, pen)) {
                    interactionDraft = draft.item;
                    interactionDraftValid = true;
                    if (draft.activeCorner != DraftController::Corner::None) {
                        mode = Mode::ResizeItem;
                        draft.updateResize(pos, surface.width, surface.height, canvas.camera);
                    } else {
                        mode = Mode::DragItem;
                        draft.updateMove(pos, surface.width, surface.height, canvas.camera);
                    }
                } else {
                    mode = Mode::Ignore;
                }
                return;
            }

            bool onPanel = ui.panelRect(ui.panel).contains(int(pos.x), int(pos.y));
            bool modalPanel = (ui.panel == Controls::Panel::ConfirmExit ||
                               ui.panel == Controls::Panel::Menu ||
                               ui.panel == Controls::Panel::Images);
            if (action >= 0 || onDock || onPanel || modalPanel) {
                if (action == Controls::Slider) {
                    mode = Mode::Sliding;
                    adjustWidth(pos.x);
                } else {
                    origin = pos;
                    mode = Mode::TouchButton;
                    touchAction = action;
                    tooltipShown = false;
                }
                return;
            }

            // A finger that doesn't draw holds until lift: a quick tap dismisses the open
            // panel or toolbar, a second finger pans, and anything else is a resting palm.
            if (!pen && !ui.fingerDraws && ui.tool != art::Move) {
                mode = Mode::TouchHold;
                return;
            }

            if (ui.panel != Controls::Panel::None || !ui.hidden)
                dismissToolsForDrawing();

            badgeShowAt = 0;
            setBadgeHidden(true, true);

            if (ui.tool != art::Move && ui.tool != art::Erase && !StylusClassifier::isEraserOverride(p) &&
                (!canvas.layerVisible(canvas.activeLayerId) || canvas.layerLocked(canvas.activeLayerId))) {
                mode = Mode::Ignore;
                showBubble(canvas.layerLocked(canvas.activeLayerId) ? "Layer locked" : "Layer hidden", lastInput);
                return;
            }
            // A second tap sets the shape's endpoint.
            if (awaitingEnd && !StylusClassifier::isEraserOverride(p)) {
                clearAnchor();
                origin = startPoint;
                last = pos;
                mode = Mode::Shape;
                shapePending = true;
                nextPreview = lastInput + 32;
                return;
            }
            clearAnchor();
            origin = last = pos;

            if (ui.tool == art::Move) {
                navigate(pos, 1.0f, Mode::Pan);
                return;
            }

            if (ui.tool == art::Erase || StylusClassifier::isEraserOverride(p)) {
                mode = Mode::Erase;
                nextErase = 0;
                eraserRingRect = {};
            } else {
                stroke = Stroke{};
                stroke.layer_id = canvas.activeLayerId;
                stroke.tool = (ui.tool == art::Line) ? ToolType::Fineliner : ui.activeBrush;
                stroke.base_width = ui.inkWidth();
                stroke.gray = (stroke.tool == ToolType::Highlighter) ? 195 : ui.inkShade;
                stroke.points.reserve(256);
                if (ui.tool == art::Line) {
                    mode = Mode::Shape;
                    shapeUnderlay.clear();
                    directShape = ui.hidden && ui.hint.empty() && !canvas.layers.empty() &&
                                  stroke.layer_id == canvas.layers.back().id;
                    preview = {};
                    shapePending = false;
                    nextPreview = 0;
                    return;
                }
                mode = Mode::Ink;
                holdAnchor = pos;
                holdStart = lastInput;
                snapped = false;
            }
        }

        if (mode == Mode::Pan) { navigate(pos, 1.0f, Mode::Pan); return; }
        if (mode == Mode::Erase) { erase(pos); return; }

        if (mode == Mode::Ink && snapped) return; // Keep the snapped shape fixed until lift.
        // Ignore subpixel pen jitter while retaining one-pixel reversals.
        float threshold = mode == Mode::Shape ? 1.5f : 1.0f;
        if ((mode == Mode::Shape || !stroke.points.empty()) && (pos - last).lengthSq() < threshold)
            return;
        if (mode == Mode::Ink && (pos - holdAnchor).lengthSq() > 100.0f) {
            holdAnchor = pos;
            holdStart = lastInput;
        }
        if (mode == Mode::Shape) shapePending = true;
        else ink(pos, p.pressure, p.tilt_x, p.tilt_y,
                 p.hardware_time_us > 0 ? p.hardware_time_us : pointerMonotonicUs(p, 0));
        last = pos;
    }

    PenLead predictLead() const {
        const auto n = stroke.points.size();
        if (!penDown || !ui.predictPen || n < 3 || stroke.gray || stroke.tool != ToolType::Fineliner)
            return {};
        const auto& a = stroke.points[n - 3];
        const auto& b = stroke.points[n - 2];
        const auto& c = stroke.points.back();
        auto dt = c.timestamp_us - b.timestamp_us;
        if (dt < 1000 || dt > 20000 || b.timestamp_us <= a.timestamp_us ||
            b.timestamp_us - a.timestamp_us > 20000) return {};
        auto& cam = canvas.camera;
        Vec2 p = cam.worldToScreen(c.x, c.y);
        Vec2 v = p - cam.worldToScreen(b.x, b.y);
        Vec2 prev = cam.worldToScreen(b.x, b.y) - cam.worldToScreen(a.x, a.y);
        float speed = v.length();
        if (speed < 2 || speed > 72 || v.x * prev.x + v.y * prev.y <= .94f * speed * prev.length())
            return {};
        float r = strokePointRadius(stroke, c, cam.zoom);
        if (r > 8) return {};
        return {p, p + v * std::min({1.f, 5000.f / dt, 8.f / speed}), r};
    }

    void ink(Vec2 pos, int pressure, int tiltX = 0, int tiltY = 0, int64_t timestampUs = 0) {
        auto& cam = canvas.camera;
        auto wp = cam.screenToWorld(pos.x, pos.y);
        StrokePoint pt{wp.x, wp.y, uint16_t(std::clamp(pressure, 0, 4095)), 0,
                       int16_t(std::clamp(tiltX, -9000, 9000)),
                       int16_t(std::clamp(tiltY, -9000, 9000)),
                       std::max<int64_t>(0, timestampUs)};
        if (!Storage::saneCoord(wp.x) || !Storage::saneCoord(wp.y)) return;
        if (penDown && pt.pressure && (ui.pressureCurve || ui.useTilt)) {
            float force = pt.pressure / 4095.f;
            if (ui.pressureCurve == 1) force = std::sqrt(force);
            if (ui.pressureCurve == 2) force *= force;
            if (ui.useTilt && stroke.tool == ToolType::Pencil)
                force += std::min(.35f, Vec2{float(pt.tilt_x), float(pt.tilt_y)}.length() / 18000.f);
            pt.pressure = uint16_t(std::clamp(std::lround(4095 * force), 1L, 4095L));
        }
        auto update = canvas.appendInk(surface, stroke, pt, ui.hidden && ui.badgeHidden && ui.hint.empty());
        if (ui.overChrome(update.rect)) overlay();
        if (update.kind == RefreshKind::Partial) {
            grayInk.include(update.rect);
            if (stroke.points.size() == 1 || lastInput >= nextGrayFrame) flushGrayInk(lastInput);
        } else {
            flushGrayInk(lastInput);
            pending.merge(update.kind, update.rect);
            pending.handwrite = HandwriteMode::Ink;
            pending.lead = predictLead();
        }
    }

    void paintPending(int64_t now) {
        if (placing() && draft.dirty && now >= draft.nextPaintMs)
            paintDraft(draft.interacting);
        paintLasso(now);
        previewShape(now);
        if (mode == Mode::Erase && !eraseCenters.empty() && now >= nextErase)
            paintErasure();
        previewNavigation(now);
        paintBadgeMove(now);
    }

    void previewShape(int64_t now) {
        if (mode != Mode::Shape || !shapePending || now < nextPreview) return;
        if (preview.empty() && (last - origin).lengthSq() < 9.0f) return;
        shape(last, true);
        shapePending = false;
        int area = preview.width() * preview.height();
        nextPreview = now + (area > 500000 ? 60 : area > 100000 ? 45 : 32);
    }

    void drawCursor(Vec2 pos) {
        RectI dirty = preview;
        int x = int(std::lround(pos.x)), y = int(std::lround(pos.y));
        preview = RectI{x - 15, y - 15, x + 16, y + 16}.clipped(surface.width, surface.height);
        surface.fillRect(x - 12, y - 1, x + 13, y + 2, 0);
        surface.fillRect(x - 1, y - 12, x + 2, y + 13, 0);
        dirty.include(preview);
        if (ui.overChrome(dirty)) overlay();
        pending.merge(RefreshKind::Fast, dirty);
    }

    void shape(Vec2 pos, bool livePreview = false) {
        ShapeBuilder::build(ui.activeShape, origin, pos, canvas.camera, livePreview, stroke.points);
        const RectI previous = preview;
        RectI dirty = previous;
        preview = inkBounds(stroke, canvas.camera).clipped(surface.width, surface.height);
        dirty.include(preview);
        RefreshKind kind;
        directShape = directShape && ui.hidden && ui.hint.empty() && !ui.overChrome(dirty);
        if (directShape) {
            shapeUnderlay.restore(surface);
            if (livePreview) shapeUnderlay.capture(surface, stroke, canvas.camera);
            rasterizeStrokeBounded(surface, stroke, canvas.camera, &preview);
            kind = inkRefresh(stroke);
        } else {
            shapeUnderlay.clear();
            kind = canvas.render(surface, dirty, &stroke);
        }
        if (ui.overChrome(dirty)) overlay();
        pending.merge(livePreview ? kind : RefreshKind::Partial, dirty);
    }

    RectI screenBounds(const RectF& bounds) const { return screenBounds(bounds, canvas.camera); }

    RectI screenBounds(const RectF& bounds, const Camera& view) const {
        if (bounds.empty()) return {};
        auto a = view.worldToScreen(bounds.x0, bounds.y0);
        auto b = view.worldToScreen(bounds.x1, bounds.y1);
        return RectI{int(a.x) - 4, int(a.y) - 4, int(b.x) + 5, int(b.y) + 5}
            .clipped(surface.width, surface.height);
    }

    void erase(Vec2 pos) {
        auto& cam = canvas.camera;
        int steps = std::max(1, int(std::ceil((pos - last).length() / (ui.brushErase ? 6.0f : 12.0f))));
        for (int i = 1; i <= steps; ++i) {
            Vec2 p = last + (pos - last) * (float(i) / float(steps));
            auto world = cam.screenToWorld(p.x, p.y);
            if (eraseCenters.empty() || (world - eraseCenters.back()).lengthSq() > 0)
                eraseCenters.push_back(world);
        }
        last = pos;
    }

    void paintErasure() {
        if (eraseCenters.empty() && eraserRingRect.empty()) return;
        nextErase = lastInput + 12;
        RectI dirty = eraserRingRect;
        if (!eraseCenters.empty()) {
            dirty.include(screenBounds(canvas.eraseBatch(erasure, eraseCenters, 16.0f / canvas.camera.zoom, ui.brushErase)));
            eraseCenters.clear();
        }
        auto kind = dirty.empty() ? RefreshKind::Handwrite : renderCanvas(dirty);

        if (mode == Mode::Erase) {
            int cx = int(std::lround(last.x)), cy = int(std::lround(last.y));
            const int r = 16;
            eraserRingRect = RectI{cx - r - 2, cy - r - 2, cx + r + 3, cy + r + 3}.clipped(surface.width, surface.height);
            constexpr int kN = 16;
            for (int i = 0; i < kN; ++i) {
                float a0 = i * 6.2831853f / kN, a1 = (i + 1) * 6.2831853f / kN;
                surface.drawLineBresenham(cx + int(std::round(std::cos(a0) * r)), cy + int(std::round(std::sin(a0) * r)),
                                          cx + int(std::round(std::cos(a1) * r)), cy + int(std::round(std::sin(a1) * r)), 60);
            }
            dirty.include(eraserRingRect);
        } else {
            eraserRingRect = {};
        }
        if (dirty.empty()) return;
        if (ui.overChrome(dirty)) overlay();
        pending.merge(kind, dirty);
    }

    // Camera navigation and preview updates.
    void previewNavigation(int64_t now) {
        if (!navigationPending || now < nextPan) return;
        if (host_ && host_->navigationReady && !host_->navigationReady()) return;
        presentNavigation(now);
    }

    void presentNavigation(int64_t now) {
        auto& cam = canvas.camera;
        int w = surface.width, h = surface.height;
        // The platform separately checks for queued input after a slow update.
        nextPan = now + 20;
        int dx = int(std::lround((renderedCamera.x - cam.x) * cam.zoom));
        int dy = int(std::lround((renderedCamera.y - cam.y) * cam.zoom));
        // Moving the grid changes every screen row even for a single mark.
        // On sparse pages keep the paper fixed until the final grayscale pass.
        if (fixedPaperPreview && (navContentBounds.empty() ||
                (navContentBounds.width() * cam.zoom < w * 0.65f &&
                 navContentBounds.height() * cam.zoom < h * 0.65f))) {
            restoreNavigationMap();
            navigationPending = false;
            RectI dirty = screenBounds(navContentBounds, renderedCamera);
            dirty.include(screenBounds(navContentBounds, cam));
            // The map paints its own background. Don't redraw the gap between
            // it and the marks on every pan frame.
            canvas.renderAt(surface, dirty, cam, nullptr, -1, false, false, &gestureCamera);
            dirty.include(ui.miniMapRect().clipped(w, h));
            paintNavigationMap();
            renderedCamera = cam;
            panTiles.reset(cam);
            pending.merge(RefreshKind::Fast, dirty);
            return;
        }
        fixedPaperPreview = false;
        if (renderedFast || (ui.panel != Controls::Panel::None && !selecting()) || !ui.hint.empty() || renderedCamera.zoom != cam.zoom ||
            std::abs(dx) >= w / 2 || std::abs(dy) >= h / 2) {
            navigationPending = false;
            // Skip curves and the dot grid during pinch. Draw both again on lift.
            restoreNavigationMap();
            navigationPreview.draw(canvas, surface, navContentBounds, ui.hidden && ui.hint.empty());
            paintNavigationMap();
            if (!ui.hidden) overlay();
            pending.merge(RefreshKind::Fast, {0, 0, w, h});
            renderedCamera = cam;
            renderedFast = true;
            return;
        }
        navigationPending = false;
        if (!dx && !dy) return;
        const Camera target = cam;
        cam = renderedCamera;
        restoreNavigationMap();
        // Remove the badge and toolbar before shifting pixels so they stay in place.
        if (ui.hidden && !ui.badgeHidden) {
            ui.badgeHidden = true;
            RectI br = ui.badgeRect().expanded(14).clipped(w, h);
            if (!br.empty()) canvas.render(surface, br);
        }
        if (!ui.hidden) canvas.render(surface, ui.dockRect());
        if (ui.panel == Controls::Panel::Lasso && canvas.hasSelection())
            canvas.render(surface, selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad));
        surface.pixels.shift(ptrdiff_t(dy) * w + dx);
        int left = std::max(0, dx);
        // Exposed strips must use the same pixel-aligned camera as the shifted pixels.
        cam = panTiles.shift(dx, dy);
        if (dx) panTiles.draw(canvas, surface, dx > 0 ? RectI{0, 0, dx, h} : RectI{w + dx, 0, w, h});
        if (dy) {
            int right = w + std::min(dx, 0);
            panTiles.draw(canvas, surface, dy > 0 ? RectI{left, 0, right, dy} : RectI{left, h + dy, right, h});
        }
        renderedCamera = cam;
        cam = target;
        paintNavigationMap();
        if (!ui.hidden) overlay();
        pending.merge(RefreshKind::Fast, {0, 0, w, h});
    }

    void navigate(Vec2 center, float distance, Mode type) {
        auto& cam = canvas.camera;
        if (mode != type) {
            const bool continuingNavigation =
                (mode == Mode::Pan || mode == Mode::Pinch) &&
                (type == Mode::Pan || type == Mode::Pinch);
            mode = type;
            if (!continuingNavigation) {
                panTiles.reset(cam);
                navigationPreview.invalidate();
                gestureCamera = cam;
                gestureDirty = canvas.dirty_flag;
                gestureAnchor = anchor;
                gestureAwaitingEnd = awaitingEnd;
                navigationBadgeHiddenBefore = ui.badgeHidden;
            }
            setBadgeHidden(true);
            navContentBounds = canvas.contentBounds();
            if (!continuingNavigation) {
                fixedPaperPreview = ui.hidden && ui.hint.empty() &&
                    (navContentBounds.empty() || (navContentBounds.width() * cam.zoom < surface.width / 2 &&
                                                  navContentBounds.height() * cam.zoom < surface.height / 2));
            }
            pinching = false;
            // Preserve the actual preview camera and pending work on pan → pinch.
            if (!continuingNavigation) {
                renderedCamera = cam;
                renderedFast = false;
                nextPan = 0;
                moved = false;
            }
            gestureStart = center;
            downTime = lastInput;
            initialSpan = std::max(1.0f, distance);
            initialZoom = cam.zoom;
            anchor = cam.screenToWorld(center.x, center.y);
            return;
        }
        float change = ui.zoomLocked ? 0.f : std::abs(distance - initialSpan);
        if (!moved && !pinching && (center - gestureStart).lengthSq() < 81.0f && change < 26.0f) return;
        // A 42 px dead zone keeps ordinary two-finger pans on the memmove path.
        if (!pinching && change >= 42.0f) pinching = true;
        Camera next;
        next.zoom = pinching ? std::clamp(initialZoom * distance / initialSpan,
                                         Camera::kMinZoom, Camera::kMaxZoom) : initialZoom;
        next.x = anchor.x - center.x / next.zoom;
        next.y = anchor.y - center.y / next.zoom;
        next.constrainToWorld(surface.width, surface.height);
        if (next.x == cam.x && next.y == cam.y && next.zoom == cam.zoom) return;
        moved = true;
        clearAnchor();
        cam = next;
        canvas.dirty_flag = true;
        navigationPending = true;
    }

    void cancelPreview() {
        grayInk = {};
        clearMiniMap();
        RectI dirty;
        if (mode == Mode::Ink) {
            stroke.recomputeBounds();
            dirty = screenBounds(stroke.bounds);
        } else if (mode == Mode::Shape) {
            dirty = preview;
            shapeUnderlay.clear();
        } else {
            dirty = {0, 0, surface.width, surface.height};
        }
        eraseCenters.clear();
        shapePending = false;
        canvas.cancelErasure(erasure);
        mode = Mode::Idle;
        stroke = {};
        if (!dirty.empty()) {
            canvas.render(surface, dirty);
            if (!ui.hidden || !ui.hint.empty()) overlay();
            pending.merge(RefreshKind::Partial, dirty);
        }
        setBadgeHidden(false);
    }

    void finish(bool released = false) {
        Mode done = mode;
        if (done == Mode::Ink) flushGrayInk(lastInput);
        mode = Mode::Idle;
        clearMiniMap();
        if (done == Mode::DragItem || done == Mode::ResizeItem) {
            draft.endInteraction();
            paintDraft(false);
            return;
        }
        if (done == Mode::Sliding) {
            Storage::writeTextAtomic(data + "/ink-width", std::to_string(ui.halfPixels));
            return;
        }
        if (done == Mode::BadgeDrag) {
            dropBadge();
            return;
        }
        if (done == Mode::Idle || done == Mode::SystemEdge) return;
        if (done == Mode::TouchButton || done == Mode::TouchHold || done == Mode::Button || done == Mode::Ignore) {
            setBadgeHidden(false);
            return;
        }
        if ((done == Mode::Pinch || done == Mode::Pan) && !moved) {
            setBadgeHidden(false);
            return;
        }
        if (done == Mode::Shape && !shapePending && stroke.points.empty() && preview.empty()) {
            startPoint = origin;
            awaitingEnd = true;
            drawCursor(origin);
            return;
        }
        if (done == Mode::Shape && (shapePending || !stroke.points.empty())) {
            shape(last, false);
            shapePending = false;
        }
        if (done == Mode::LassoDraw) {
            if (released && lassoWorld.size() == 1) {
                for (size_t i = canvas.items.size(); i-- > 0;) {
                    const auto& item = canvas.items[i];
                    if (!canvas.layerVisible(item.layer_id) || canvas.layerLocked(item.layer_id)) continue;
                    if (!item.screen(canvas.camera).expanded(16).contains(int(origin.x), int(origin.y))) continue;
                    lassoWorld.clear();
                    startDraft(item, i);
                    rebuildFull();
                    return;
                }
            }
            RectI oldBox = canvas.hasSelection()
                ? selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad) : RectI{};
            size_t count = canvas.selectByLasso(lassoWorld);
            lassoWorld.clear();
            if (count > 0) {
                ui.panel = Controls::Panel::Lasso;
                ui.hint = "Drag to move. Drag a corner to resize.";
                expire = lastInput + 2200;
            } else {
                ui.panel = Controls::Panel::None;
                ui.hint = "Nothing selected.";
                expire = lastInput + 1600;
            }
            // Clear only the dashed loop, the hint band and the panel strip; a full-screen
            // re-render here cost ~70 ms with dense notes.
            const int w = surface.width, h = surface.height;
            RectI chrome = ui.dockRect(Controls::Panel::Pick);
            chrome.include(ui.chromeRect(ui.panel));
            RectI parts[] = {preview.expanded(4).clipped(w, h), oldBox.clipped(w, h),
                             RectI{0, 0, w, std::min(h, ui.hintBandHeight())}, chrome};
            preview = {};
            for (const RectI& r : parts) {
                if (r.empty()) continue;
                canvas.render(surface, r);
                pending.merge(RefreshKind::Partial, r);
            }
            overlay();
            if (count > 0) pending.merge(RefreshKind::Partial,
                selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad).clipped(w, h));
            return;
        }
        if (done == Mode::LassoDrag) {
            if (!lasso.cached && !lasso.dirty) return;
            auto bounds = lasso.transformed();
            bool valid = Storage::saneCoord(bounds.x0) && Storage::saneCoord(bounds.y0) &&
                         Storage::saneCoord(bounds.x1) && Storage::saneCoord(bounds.y1);
            // The cached preview already erased the source. Restore only the
            // wire handles before painting the destination, even for long moves.
            RectI dirty;
            if (lasso.cached)
                DraftController::drawHandles(surface, lasso.wireBox, surface.height, true, &background);
            else dirty = selectionBox(lasso.bounds).expanded(DraftController::kWireRefreshPad);
            RectI settle = lasso.swept;
            valid = valid && canvas.transformSelection(lasso.anchor, lasso.delta, lasso.scale);
            lasso = {};
            dirty.include(selectionBox(canvas.selectionBounds()).expanded(DraftController::kWireRefreshPad));
            dirty = dirty.clipped(surface.width, surface.height);
            canvas.render(surface, dirty);
            overlay();
            settle.include(dirty);
            pending.merge(RefreshKind::Partial, settle);
            if (!valid) showBubble("Selection is outside the note's limits.", lastInput);
            return;
        }
        if (done == Mode::Erase) {
            paintErasure();
            canvas.finishErasure(erasure);
        }
        if (done == Mode::Ink || done == Mode::Shape) {
            if (!stroke.points.empty()) {
                if (!canvas.commitInk(std::move(stroke))) {
                    rebuildFull();
                    showBubble("Page full. Add a new page to keep writing.", lastInput);
                }
            }
            snapped = false;
            if (done == Mode::Shape) ui.tool = art::Pen;
        }

        bool settle = (done == Mode::Pan || done == Mode::Pinch);
        if (settle) {
            ui.badgeHidden = false;
            rebuildFull();
            return;
        }
        if (done == Mode::Shape && !ui.hidden) {
            overlay();
            pending.merge(RefreshKind::Fast, ui.dockRect());
        }
        // Showing the badge between strokes would add an A2 refresh to every pen lift.
        if (ui.hidden && ui.badgeHidden) badgeShowAt = lastInput + kBadgeDelayMs;
    }
};

using InkCanvasApp = NotesWorkspace;

} // namespace inkcanvas
