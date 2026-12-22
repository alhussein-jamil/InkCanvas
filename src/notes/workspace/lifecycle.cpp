#include "../notes_workspace.hpp"

#include <fstream>

namespace inkcanvas {

void NotesWorkspace::setNativeTextAvailable(bool available) {
    ui.nativeText = available;
}

void NotesWorkspace::onTextInput(int prompt_id, const std::string& value, bool accepted) {
    if (prompt_id == PromptLayerName) {
        if (accepted && !canvas.renameLayer(canvas.activeLayerId, Storage::cleanName(value)))
            ui.hint = "Enter a layer name.";
        rebuildFull();
    } else if (prompt_id == PromptExportName) {
        if (accepted) {
            std::string cleaned = Storage::cleanName(value);
            std::filesystem::path stem = std::filesystem::path(cleaned).stem();
            cleaned = stem.string();
            const char* ext = exportExtension(ui.format);
            if (cleaned.empty()) {
                ui.hint = "File name cannot be empty.";
                expire = lastInput + 2200;
            } else {
                const bool nestedImages = (ui.format == Controls::AsNotebook && isDataDir(ui.exportDir));
                ui.exportName = (nestedImages ? "Images/" : "") + cleaned + ext;
                std::error_code ec;
                std::string fullPath = (ui.exportDir.empty() ? data : ui.exportDir) + "/" + ui.exportName;
                if (std::filesystem::exists(fullPath, ec)) {
                    ui.hint = "File already exists. Choose another name.";
                    expire = lastInput + 2400;
                } else {
                    ui.hint.clear();
                }
            }
        }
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

void NotesWorkspace::init(int w, int h, const std::string& dir, PlatformHost& host) {
    host_ = &host;
    ui.nativeText = host.nativeTextAvailable;
    init(w, h, dir);
}

void NotesWorkspace::setLabel(std::string value) {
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

void NotesWorkspace::setTitle(std::string value) {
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

void NotesWorkspace::init(int w, int h, const std::string& dir) {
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

void NotesWorkspace::resize(int w, int h) {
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

void NotesWorkspace::reconcileDisplay() {
    // Preserve uncommitted placement and the two-tap shape cursor.
    if (!idle() || placing() || awaitingEnd || atHome()) return;
    canvas.render(surface, {0, 0, surface.width, surface.height});
    overlay();
}

RefreshRequest NotesWorkspace::consumeRefresh() {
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

bool NotesWorkspace::forceSave() {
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

void NotesWorkspace::onTick(int64_t now) {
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

    const bool inputBacklogged = host_ && host_->hasPendingInput && host_->hasPendingInput();
    const bool displayStalled = host_ && host_->displayStalled && host_->displayStalled();

    // Commit a stylus lift once the brief capacitive-only grace window expires.
    if (penDown && penMissingSince > 0 && !inputBacklogged &&
        (now - penMissingSince) >= kStylusDropGraceMs) {
        endStylusLift(now, true);
    }

    // Snap a freehand stroke after a sustained pause only when input is caught up
    // and the display has not just stalled.
    if (mode == Mode::Ink && !snapped && stroke.points.size() >= 8) {
        if (inputBacklogged || displayStalled || penMissingSince > 0) {
            holdStart = now;
        } else if ((now - holdStart) >= kSnapHoldMs) {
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
    }

    // A 300 ms hold picks up the tool button; any other 450 ms hold shows a tooltip.
    if (!inputBacklogged && mode == Mode::TouchButton && touchAction == Controls::CornerToggle && ui.hidden &&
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
    if (!inputBacklogged && mode == Mode::TouchButton && !tooltipShown && touchAction >= 0 &&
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

void NotesWorkspace::rebuildFull(RefreshKind kind) {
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

void NotesWorkspace::suspend(bool contactMayContinue) {
    onPointerCancel(contactMayContinue);
    clearAnchor();
    forceSave();
}

bool NotesWorkspace::askText(PromptId pid, const char* dialogTitle, const std::string& initial, int maxLen) {
    if (host_ && host_->requestTextInput) {
        host_->requestTextInput({int(pid), dialogTitle, initial, maxLen});
        return true;
    }
    return false;
}

void NotesWorkspace::flushNow() {
    if (host_ && host_->presentImmediate) host_->presentImmediate();
}

void NotesWorkspace::exitApp() {
    if (host_ && host_->requestExit) host_->requestExit();
}

std::string NotesWorkspace::unusedName() const {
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

void NotesWorkspace::saveAtStrokeBoundary(int64_t now) {
    if (atHome() || mode != Mode::Idle || !(canvas.dirty_flag || document.dirty)) return;
    if (!saveDeadline) saveDeadline = now + 10000;
    if (now >= saveDeadline && !saver.busy()) queueSave();
}

void NotesWorkspace::queueSave() {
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

void NotesWorkspace::saveFailed() {
    canvas.dirty_flag = true;
    ui.hidden = false;
    ui.panel = Controls::Panel::Menu;
    ui.screen = Controls::Screen::SaveError;
    saveDeadline = 0;
    ui.hint = "Save failed";
    expire = 0;
    rebuildFull();
}

void NotesWorkspace::activateBoard(std::string name, NotebookDocument next, bool persisted) {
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

size_t NotesWorkspace::readPosition(const std::string& base, size_t count, size_t fallback, uint32_t* id) {
    size_t index;
    uint32_t pageId;
    if (std::ifstream(base + ".page") >> index >> pageId && index < count && pageId) {
        if (id) *id = pageId;
        return index;
    }
    return fallback;
}

void NotesWorkspace::savePosition() {
    if (!positionChanged || current.empty()) return;
    auto value = std::to_string(document.active) + " " + std::to_string(document.activePage()->id);
    if (Storage::writeTextAtomic(data + "/" + current + ".page", value)) positionChanged = false;
}

bool NotesWorkspace::loadBoard(const std::string& name) {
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

void NotesWorkspace::renderPagePreview(size_t index, Surface8& image) const {
    const auto& page = document.pages[index];
    if (page.encoded) {
        Canvas decoded;
        if (Storage::parseNotebook(*page.encoded, decoded, true)) Storage::renderFitted(decoded, image);
    } else Storage::renderFitted(index == document.active ? canvas : page.canvas, image);
}

bool NotesWorkspace::switchBoard(const std::string& name, bool create) {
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

void NotesWorkspace::openNextValidNote() {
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

} // namespace inkcanvas
