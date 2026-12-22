#include "../notes_workspace.hpp"

#include <cstdio>
#include <unistd.h>

namespace inkcanvas {

void NotesWorkspace::onKey(int key, int64_t now) {
    if (atHome()) {
        if (homePress_ != -1) return;
        if (key == 27) execute(Controls::Back);
        else if (ui.screen == Controls::Screen::Trash) {
            if (key == 24) execute(Controls::Previous);
            if (key == 25) execute(Controls::Next);
        } else if (ui.screen == Controls::Screen::Library || ui.screen == Controls::Screen::MoveFolder ||
                   ui.screen == Controls::Screen::Browser) {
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

void NotesWorkspace::applyHistoryTap() {
    if (historyAction < 0) return;
    int action = historyAction;
    historyAction = -1;
    execute(action);
}

void NotesWorkspace::releaseButton(int64_t now) {
    mode = Mode::Idle;
    if (tooltipShown) {
        tooltipShown = false;
        expire = now + 2200; // Give the tooltip time to be read after lift.
        return;
    }
    if (now - downTime < 650) execute(touchAction);
}

void NotesWorkspace::adjustWidth(float x) {
    int value = ui.widthAt(x);
    if (value == ui.halfPixels) return;
    ui.halfPixels = value;
    ui.drawWidthPreview(surface);
    pending.merge(RefreshKind::Fast, ui.widthArea());
}

void NotesWorkspace::toggleTools() {
    execute(ui.hidden ? int(Controls::CornerToggle) : int(Controls::Hide));
}

void NotesWorkspace::clearAnchor() {
    if (!awaitingEnd) return;
    canvas.render(surface, preview);
    pending.merge(RefreshKind::Fast, preview);
    preview = {};
    awaitingEnd = false;
}

void NotesWorkspace::clearSelection() {
    ui.selecting = false;
    ui.selectingFolders = false;
    ui.selectedIds.clear();
}

void NotesWorkspace::itemAction(int action) {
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
void NotesWorkspace::editDocument(int action, RectI dirty) {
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

void NotesWorkspace::previewPDF() {
    ui.exportPreview.resize(180, 240);
    size_t index = ui.pdfFirst - 1;
    renderPagePreview(index, ui.exportPreview);
}

void NotesWorkspace::refreshShareTargets() {
    namespace fs = std::filesystem;
    const fs::path home = fs::path(data).lexically_normal();
    const fs::path root = storageRootPath().lexically_normal();
    ui.shareTargets.clear();
    ui.shareTargets.push_back({"InkCanvas", home.string()});
    std::error_code ec;
    if (root != home) {
        if (fs::is_directory(root / "Dropbox PocketBook", ec))
            ui.shareTargets.push_back({"Dropbox", (root / "Dropbox PocketBook" / "InkCanvas").string()});
        if (ui.shareTargets.size() < 3 && fs::is_directory(root / "Downloads", ec))
            ui.shareTargets.push_back({"Downloads", (root / "Downloads").string()});
        if (ui.shareTargets.size() < 3 && fs::is_directory(root / "Photo", ec))
            ui.shareTargets.push_back({"Photo", (root / "Photo").string()});
    }
}

void NotesWorkspace::updateExportPath() {
    namespace fs = std::filesystem;
    const char* ext = exportExtension(ui.format);
    const std::string baseDir = ui.exportDir.empty() ? data : ui.exportDir;
    const bool nestImages = (ui.format == Controls::AsNotebook && isDataDir(baseDir));
    std::error_code ec;
    for (int copy = 1; copy <= 9999; ++copy) {
        auto suffix = (copy == 1) ? std::string{} : "-" + std::to_string(copy);
        auto filename = (nestImages ? "Images/" : "") + current + suffix + ext;
        if (fs::exists(baseDir + "/" + filename, ec)) continue;
        if (ec) break;
        ui.exportName = std::move(filename);
        return;
    }
    ui.hint = "Cannot create another copy.";
}

void NotesWorkspace::openImportFile(const std::string& path, const std::string& displayName) {
    if (host_ && host_->presentImmediate) {
        ui.hint = "Opening file...";
        rebuildFull(RefreshKind::Fast);
        flushNow();
    }
    ui.panel = Controls::Panel::None;
    ui.screen = Controls::Screen::Library;
    const auto kind = classifyImport(path);
    if (kind == ImportKind::Image) {
        startFileJob(true, [job = &fileJob, path](const auto& cancel) {
            if (cancel) return false;
            job->image = importImage(path);
            return bool(job->image);
        });
        return;
    } else if (kind == ImportKind::Page) {
        Canvas imported;
        if (Storage::loadNotebook(path, imported)) {
            std::string name = displayName;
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
        bool loaded = Storage::loadDocument(path, imported, true);
        auto nextName = loaded ? unusedName() : std::string{};
        if (loaded && nextName.empty()) {
            ui.panel = Controls::Panel::Menu;
            ui.screen = Controls::Screen::Browser;
            ui.hint = "Cannot access the note folder.";
        } else if (loaded) {
            activateBoard(nextName, std::move(imported), false);
            if (!forceSave()) return;
            auto title = cleanTitle(std::filesystem::path(path).stem().string());
            ui.hint = Storage::writeTextAtomic(data + "/" + current + ".title", title)
                ? "Imported as a new notebook." : "Opened, but could not save title.";
        } else {
            ui.panel = Controls::Panel::Menu;
            ui.screen = Controls::Screen::Browser;
            ui.hint = "Could not read the notebook.";
        }
    } else {
        ui.hint = "Unsupported import format.";
    }
    rebuildFull();
}

void NotesWorkspace::chooseExport(int format) {
    ui.format = format;
    refreshShareTargets();
    if (ui.exportDir.empty()) {
        ui.exportDir = std::filesystem::path(data).lexically_normal().string();
        ui.exportDirLabel = "InkCanvas";
    }
    if (format == Controls::AsPDF) {
        ui.pdfFirst = 1;
        ui.pdfLast = document.pageCount();
        previewPDF();
    }
    ui.hint.clear();
    updateExportPath();
    if (ui.hint.empty()) ui.screen = Controls::Screen::Confirm;
}

void NotesWorkspace::finishFileJob(int64_t now) {
    fileJob.finish();
    const bool returnToHome = (!ui.importing && ui.shareFromHome);
    ui.shareFromHome = false;
    ui.panel = returnToHome ? Controls::Panel::Menu : Controls::Panel::None;
    ui.screen = Controls::Screen::Library;
    if (returnToHome) listNotes();
    ui.hint.clear();
    if (ui.importing && fileJob.ok && !fileJob.cancelled()) {
        startDraft({{}, 1.0f, {}, std::move(fileJob.image)}, canvas.items.size());
    } else if (!ui.importing && fileJob.ok) {
        ui.hint = isDataDir(ui.exportDir) ? ("Saved " + ui.exportName)
                                          : ("Saved to " + ui.exportDirLabel + " / " + ui.exportName);
    } else if (!fileJob.cancelled()) {
        ui.hint = ui.importing ? "Could not open the image. Try a smaller PNG, JPG or BMP."
                               : "Export failed. Check free space.";
    }
    fileJob.image.reset();
    expire = now + 2800;
    rebuildFull();
}

void NotesWorkspace::exportCopy() {
    namespace fs = std::filesystem;
    const std::string baseDir = ui.exportDir.empty() ? data : ui.exportDir;
    std::error_code ec;
    fs::create_directories(fs::path(baseDir) / fs::path(ui.exportName).parent_path(), ec);
    const auto path = baseDir + "/" + ui.exportName;
    if (fs::exists(path, ec) || ec) {
        ui.hint = "File already exists. Choose another name.";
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

void NotesWorkspace::execute(int action) {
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
            if (old != Panel::Insert) ui.panel = Panel::Insert;
            break;
        case art::Plus:
            if (old != Panel::Insert) ui.panel = Panel::Insert;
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
            ui.panel = Panel::Brushes;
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
            openFileBrowser(false);
            rebuildFull();
            return;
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
            ui.shareFromHome = false;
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

} // namespace inkcanvas
