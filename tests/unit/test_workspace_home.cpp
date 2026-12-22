#include "test_helpers.hpp"

namespace {

using namespace inkcanvas;

static void testNotesPaginationRedraw() {
    char dir[] = "/tmp/inkcanvas_pagination_test_XXXXXX";
    char* created = mkdtemp(dir);
    assert(created);
    {
        InkCanvasApp app;
        app.init(1404, 1872, dir);
        for (int count : {7, 9, 10, 12, 13}) {
            app.ui.notes.clear();
            for (int i = 0; i < count; ++i)
                app.ui.notes.push_back({"note_" + std::to_string(i), "Note " + std::to_string(i), {}, nullptr});
            app.ui.hidden = false;
            app.ui.panel = Controls::Panel::Menu;
            app.ui.page = 0;
            app.ui.hint.clear();
            app.rebuildFull();
            app.consumeRefresh();
            int64_t t = 1000;
            auto turnPage = [&](int action, int expectedPage) {
                RectI oldChrome = app.ui.chromeRect(Controls::Panel::Menu);
                auto it = std::find_if(app.ui.buttons.begin(), app.ui.buttons.end(),
                                       [&](const auto& button) { return button.action == action; });
                assert(it != app.ui.buttons.end());
                float x = float(it->rect.x0 + it->rect.x1) / 2;
                float y = float(it->rect.y0 + it->rect.y1) / 2;
                app.onPointerFrame({{0, true, x, y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t}}, t);
                app.onPointerFrame({}, t + 20);
                t += 100;
                assert(app.ui.page == expectedPage);
                auto refresh = app.consumeRefresh();
                RectI covered = refresh.rect;
                covered.include(oldChrome);
                covered.include(app.ui.chromeRect(Controls::Panel::Menu));
                assert(covered.x0 == refresh.rect.x0 && covered.y0 == refresh.rect.y0 &&
                       covered.x1 == refresh.rect.x1 && covered.y1 == refresh.rect.y1);
                auto incremental = app.surface.pixels;
                app.rebuildFull();
                assert(incremental == app.surface.pixels);
                app.consumeRefresh();
            };
            int lastPage = (count - 1) / Controls::notesPageSize;
            for (int page = 1; page <= lastPage; ++page) turnPage(Controls::Next, page);
            for (int page = lastPage - 1; page >= 0; --page) turnPage(Controls::Previous, page);
        }
    }
    std::filesystem::remove_all(dir);
    std::puts("[PASS] Notes pagination redraws old and new page bounds");
}

static void testNotesFlowAndCleanList() {
    TestDirectory temp;
    std::string dir = temp.path;
    InkCanvasApp app;
    PlatformHost host;
    int titlePrompts = 0;
    std::string lastPrompted;
    host.requestTextInput = [&](const TextPromptRequest& req) {
        ++titlePrompts;
        lastPrompted = req.initial_value;
    };
    app.init(1404, 1872, dir, host);

    auto tapAction = [&](int targetAction, int64_t t) {
        for (int y = 10; y < 1870; y += 10) {
            for (int x = 20; x < 1390; x += 10) {
                if (app.ui.hit({float(x), float(y)}) == targetAction) {
                    PointerSample p{0, true, float(x), float(y), 1800, 0, 0, InputDevKind::Digitizer, kToolPen, t};
                    app.onPointerFrame({p}, t);
                    app.onPointerFrame({}, t + 40);
                    return true;
                }
            }
        }
        return false;
    };

    // Open Notes from the corner toolbar.
    assert(tapAction(Controls::CornerToggle, 100));
    assert(!app.ui.hidden);
    assert(tapAction(art::Menu, 200));
    assert(app.ui.panel == Controls::Panel::Menu);

    // New notes shouldn't open the keyboard.
    assert(tapAction(Controls::New, 300));
    assert(titlePrompts == 0);
    assert(app.ui.panel == Controls::Panel::None);

    assert(tapAction(art::Menu, 500));
    assert(app.ui.panel == Controls::Panel::Menu);
    assert(tapAction(Controls::New, 600));
    assert(titlePrompts == 0);

    // Reopen Notes and rename "Note 2" to "Linear Algebra".
    assert(tapAction(art::Menu, 800));
    assert(app.ui.panel == Controls::Panel::Menu);
    assert(app.ui.notes.size() == 3);
    assert(tapAction(Controls::RenameRow + 1, 900));
    assert(titlePrompts == 1);
    app.setTitle("Linear Algebra");
    assert(app.ui.notes[1].title == "Linear Algebra");

    // Rename "Note 3" to "Quantum Mechanics Notes".
    assert(tapAction(Controls::RenameRow + 0, 1100));
    assert(titlePrompts == 2);
    app.setTitle("Quantum Mechanics Notes");
    assert(tapAction(Controls::SearchNotes, 1250));
    app.onTextInput(NotesWorkspace::PromptSearch, "aLGeBra", true);
    assert(app.ui.notes.size() == 1 && app.ui.notes.front().title == "Linear Algebra");
    assert(tapAction(Controls::SearchNotes, 1290) && app.ui.notes.size() == 3);

    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-notes.png", app.surface);
    }

    // The action menu keeps deletion away from the title.
    assert(tapAction(Controls::MoreRow + 2, 1310));
    assert(tapAction(Controls::DeleteRow + 2, 1340));
    assert(app.ui.notes.size() == 3);
    assert(app.ui.screen == Controls::Screen::Delete);
    assert(tapAction(Controls::Back, 1400));
    assert(app.ui.notes.size() == 3 && app.ui.deletingNote.empty());
    assert(tapAction(Controls::MoreRow + 2, 1420));
    assert(tapAction(Controls::DeleteRow + 2, 1450));
    assert(tapAction(Controls::ConfirmDelete, 1500));
    assert(app.ui.notes.size() == 2);

    // Deleting the last readable note must not silently create a replacement.
    std::ofstream(dir + "/notebook_1.indb", std::ios::binary | std::ios::trunc).write("bad", 3);
    std::ofstream(dir + "/notebook_2.indb", std::ios::binary | std::ios::trunc).write("bad", 3);
    if (app.ui.panel != Controls::Panel::Menu)
        assert(tapAction(art::Menu, 1550));
    int currentRow = -1;
    for (int i = 0; i < int(app.ui.notes.size()); ++i) {
        if (app.ui.notes[i].id == "notebook_3") {
            currentRow = i;
            break;
        }
    }
    assert(currentRow >= 0);
    assert(tapAction(Controls::MoreRow + currentRow, 1570));
    assert(tapAction(Controls::DeleteRow + currentRow, 1600));
    assert(tapAction(Controls::ConfirmDelete, 1620));
    assert(app.forceSave());
    assert(!std::filesystem::exists(dir + "/notebook_3.indb"));
    assert(!std::filesystem::exists(dir + "/notebook_4.indb"));
    assert(app.ui.notes.size() == 2);

    // Opening an unreadable note reports the error instead of claiming it opened.
    if (app.ui.panel != Controls::Panel::Menu)
        assert(tapAction(art::Menu, 1640));
    int corruptRow = -1;
    for (int i = 0; i < int(app.ui.notes.size()); ++i)
        if (app.ui.notes[i].id == "notebook_1") corruptRow = i;
    assert(corruptRow >= 0 && tapAction(Controls::Note + corruptRow, 1660));
    assert(app.ui.hint == "Could not read note.");
    assert(app.ui.panel == Controls::Panel::Menu);

    // Hold a toolbar icon for 450 ms to get a tip without opening its panel.
    assert(tapAction(Controls::New, 1700));
    assert(app.ui.panel == Controls::Panel::None);
    int gearX = -1, gearY = -1;
    for (int y = 10; y < 1870 && gearX < 0; y += 8)
        for (int x = 20; x < 1390; x += 8)
            if (app.ui.hit({float(x), float(y)}) == art::Gear) { gearX = x; gearY = y; break; }
    assert(gearX > 0);
    PointerSample hold{0, true, float(gearX), float(gearY), 1800, 0, 0, InputDevKind::Digitizer, kToolPen, 2000};
    app.onPointerFrame({hold}, 2000);
    app.onTick(2500); // 500ms hold -> tooltip appears!
    assert(app.ui.hint == "Paper & settings");
    app.onPointerFrame({}, 2550); // Lifting after a hold shouldn't open Settings.
    assert(app.ui.panel == Controls::Panel::None);
    if (std::getenv("INK_PREVIEWS")) {
        Storage::exportPNG("build/v2-bubble.png", app.surface);
    }
    assert(tapAction(Controls::DismissHint, 2600));
    assert(app.ui.hint.empty());

    // Draw after picking Pencil without another tap to dismiss the panel.
    assert(tapAction(art::Pen, 2700));
    assert(app.ui.panel == Controls::Panel::Brushes);
    assert(tapAction(Controls::BrushPencil, 2800));
    assert(app.ui.panel == Controls::Panel::Brushes);
    size_t beforeStrokes = app.canvas.strokeCount();
    for (int i = 0; i <= 8; ++i) {
        PointerSample s{0, true, 240.0f + i * 30.0f, 500.0f, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, 2900 + i * 15};
        app.onPointerFrame({s}, 2900 + i * 15);
    }
    app.onPointerFrame({}, 3100);
    assert(app.ui.panel == Controls::Panel::None);
    assert(app.ui.hidden);
    assert(app.canvas.strokeCount() == beforeStrokes + 1);

    std::puts("[PASS] Create, rename and delete notes; hold for tips; draw straight from the brush panel");
}

static void testNotebookWorkspace() {
    TestDirectory temp;
    const std::string dir = temp.path;
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    app.consumeRefresh();
    int64_t now = 100;
    auto tap = [&](int action) {
        now += 100;
        for (int y = 10; y < 1870; y += 10)
            for (int x = 10; x < 1400; x += 10) {
                if (app.ui.hit({float(x), float(y)}) != action) continue;
                app.onPointerFrame({{0, true, float(x), float(y), 1800, 0, 0,
                                     InputDevKind::Digitizer, kToolPen, now}}, now);
                app.onPointerFrame({}, now + 30);
                assert(app.consumeRefresh().kind != RefreshKind::Full);
                return;
            }
        std::fprintf(stderr, "Missing notebook action %d\n", action);
        assert(false);
    };
    Stroke line;
    line.points = {{60, 300}, {200, 300}};
    app.canvas.addStroke(line);
    app.rebuildFull();
    app.consumeRefresh();
    tap(Controls::CornerToggle);
    tap(art::Gear);
    tap(Controls::DocumentOpen);
    assert(app.ui.panel == Controls::Panel::Document);
    tap(Controls::DocumentAddPage);
    assert(app.ui.pageNumber == 2 && app.canvas.strokeCount() == 0);
    tap(Controls::LayersTab);
    tap(Controls::DocumentAddLayer);
    assert(app.ui.layerNumber == 2 && app.ui.layerCount == 2);
    line.layer_id = app.canvas.activeLayerId;
    line.gray = 128;
    app.canvas.addStroke(line);
    assert(!app.canvas.contentBounds().empty());
    tap(Controls::LayerEye+1);
    assert(app.canvas.contentBounds().empty());
    assert(app.surface.pixels[300*1404+120] == 255);
    tap(Controls::LayerEye+1);
    assert(app.surface.pixels[300*1404+120] == 128);
    tap(Controls::LayerLock+1);
    assert(app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::DocumentLayerPrev);
    assert(app.ui.layerNumber == 1 && !app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::DocumentLayerNext);
    assert(app.ui.layerNumber == 2 && app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::LayersTab);
    tap(Controls::DocumentPagePrev);
    assert(app.ui.pageNumber == 1 && app.canvas.strokeCount() == 1);
    tap(Controls::DocumentPageNext);
    assert(app.ui.pageNumber == 2 && app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(art::Menu);
    tap(Controls::New);
    tap(art::Menu);
    auto row = std::find_if(app.ui.notes.begin(), app.ui.notes.end(),
                            [](const auto& note) { return note.id == "notebook_1"; });
    assert(row != app.ui.notes.end());
    tap(Controls::Note + int(row - app.ui.notes.begin()));
    tap(art::Gear);
    tap(Controls::DocumentOpen);
    assert(app.ui.pageCount == 2 && app.ui.pageNumber == 2 && app.canvas.layerLocked(app.canvas.activeLayerId));
    tap(Controls::DocumentAddPage);
    app.onTick(now + 3000);
    assert(app.forceSave());
    NotebookDocument persisted;
    assert(Storage::openBoard(dir+"/notebook_1", persisted));
    assert(persisted.pageCount() == 3 && persisted.active == 2);
    assert(persisted.pages[0].canvas.strokeCount() == 1);
    assert(persisted.pages[1].canvas.layerLocked(2));

    // An older active-page copy must not replace a damaged multi-page file.
    assert(Storage::saveNotebook(dir+"/notebook_1.inkc", persisted.pages[0].canvas));
    std::ofstream(dir+"/notebook_1.indb", std::ios::trunc) << "damaged";
    assert(!Storage::openBoard(dir+"/notebook_1", persisted));
    assert(persisted.pageCount() == 3);
    std::puts("[PASS] Notebook panel, layer visibility, board switching and empty-page persistence");
}

struct DashboardTest {
    using C = Controls;
    using S = C::Screen;
    TestDirectory temp;
    std::string dir = temp.path;
    PlatformHost host;
    int prompt = 0;
    NotesWorkspace app{true};
    Controls& ui = app.ui;
    void start() {
        host.requestTextInput = [&](const TextPromptRequest& request) { prompt = request.prompt_id; };
        app.init(1404, 1872, dir, host);
    }
    int64_t time = 100;
    auto iconBounds(int action) const {
        for (const auto& target : ui.buttons) {
            if (target.action != action) continue;
            const auto& r = target.rect;
            assert(std::abs(r.width() - r.height()) <= 1);
            return std::array{r.x0, r.y0, r.x1, r.y1};
        }
        assert(false);
        return std::array<int,4>{};
    }

    void verifyLayout() {
        for (auto& target : ui.buttons) {
            auto r = target.rect;
            if (r.empty() || r.x0 < 0 || r.y0 < 0 || r.x1 > app.surface.width || r.y1 > app.surface.height) {
                std::fprintf(stderr, "Offscreen %dx%d action %d rect %d,%d-%d,%d\n", app.surface.width,
                             app.surface.height, target.action, r.x0, r.y0, r.x1, r.y1);
                assert(false);
            }
            for (auto& other : ui.buttons) {
                if (&other == &target) continue;
                auto q = other.rect;
                if (!(r.x1 <= q.x0 || r.x0 >= q.x1 || r.y1 <= q.y0 || r.y0 >= q.y1)) {
                    std::fprintf(stderr, "Overlap on %dx%d screen=%d hint='%s': action=%d (%d,%d-%d,%d) vs action=%d (%d,%d-%d,%d)\n",
                                 app.surface.width, app.surface.height, int(ui.screen), ui.hint.c_str(),
                                 target.action, r.x0, r.y0, r.x1, r.y1,
                                 other.action, q.x0, q.y0, q.x1, q.y1);
                    assert(false);
                }
            }
        }
    }

    void tap(int action) {
        if (ui.panel == C::Panel::Menu && ui.hint.empty()) verifyLayout();
        for (auto target : ui.buttons) {
            if (target.action != action) continue;
            auto r = target.rect;
            float x = (r.x0+r.x1)/2.f, y = (r.y0+r.y1)/2.f;
            assert(ui.hit({x,y}) == action);
            time += 500;
            app.onPointerFrame({{0,true,x,y,1800,0,0,InputDevKind::Digitizer,kToolPen,time}},time);
            app.onPointerFrame({}, time+40);
            app.consumeRefresh();
            return;
        }
        std::fprintf(stderr, "Missing action %d on screen %d panel %d\n", action, int(ui.screen), int(ui.panel));
        assert(false);
    }
    void preview(const char* file) {
        if (auto folder = std::getenv("INK_DASHBOARD_PREVIEWS"))
            assert(Storage::exportPNG(std::string(folder)+"/"+file+".png",app.surface));
    }
    void illustratedLibrary();
    static Stroke sampleInk(int index) {
        Stroke sketch;
        sketch.base_width = 8;
        if (index == 0) {
            for (int x = 0; x <= 600; x += 5)
                sketch.points.push_back({float(x), 240.f + 160.f*std::sin(x*.018f)});
        } else if (index == 1) {
            sketch.points = {{60,420}, {60,60}, {60,420}, {560,420}, {60,420},
                             {180,310}, {270,360}, {360,190}, {430,240}, {530,80}};
        } else {
            sketch.points = {{80,440}, {300,60}, {520,440}, {80,440}, {410,250},
                             {190,250}, {520,440}, {300,440}, {300,60}};
        }
        return sketch;
    }
    void workflow();
    void notebookTools();
    void foldersAndSelection();
    void stress();
};

// Use real saves and thumbnail loading for the documentation gallery.
void DashboardTest::illustratedLibrary() {
    start();
    tap(C::WelcomeDone);
    for (const char* folder : {"Coursework", "Sketchbooks", "Field notes"}) {
        tap(C::NewFolder);
        app.onTextInput(prompt, folder, true);
        app.onTick(time + 3000);
    }
    const char* titles[] = {"Oscillations", "Measurements", "Geometry"};
    for (int i = 0; i < 3; ++i) {
        tap(C::New);
        auto sketch = sampleInk(i);
        app.canvas.addStroke(sketch);
        app.setTitle(titles[i]);
        tap(art::Menu);
    }
    tap(C::SortNotes);
    app.onTick(time + 3000);
    assert(ui.notes.size() == 3 && ui.notes.front().title == "Geometry");
    for (const auto& note : ui.notes) assert(note.thumb);
    verifyLayout();
    preview("notes");
    tap(C::New);
    const ToolType brushes[] = {ToolType::Fineliner, ToolType::Fountain, ToolType::Pencil,
                                ToolType::Marker, ToolType::Highlighter};
    for (int row = 0; row < 5; ++row) {
        Stroke stroke;
        stroke.tool = brushes[row];
        stroke.base_width = 5.f + row * 4.f;
        for (int x = 0; x <= 960; x += 3) {
            float t = x / 960.f;
            float y = 260 + 310 * row + 90 * std::sin(15*t) * std::sin(3.14159f*t);
            stroke.points.push_back({160.f+x, y, uint16_t(300+3650*std::sin(3.14159f*t))});
        }
        app.canvas.addStroke(stroke);
    }
    app.setTitle("Brush samples");
    preview("brushes");
    tap(art::Pen);
    tap(C::BrushPencil);
    tap(C::Shade0+2);
    preview("presets");
}

void DashboardTest::notebookTools() {
    start();
    tap(C::WelcomeDone);
    const auto homeSlots = [&] {
        return std::array{iconBounds(C::New), iconBounds(C::NewFolder),
                          iconBounds(C::Preferences), iconBounds(C::ExitHome)};
    };
    auto emptyHome = homeSlots();
    tap(C::New);
    tap(art::Pen);
    tap(C::BrushPencil);
    tap(C::Shade0+2);
    tap(C::StoreA);
    tap(C::PresetB);
    tap(C::PresetA);
    assert(ui.activeBrush == ToolType::Pencil && ui.inkShade == 85);
    tap(C::DocumentOpen);
    Stroke line;
    line.points = {{60,40}, {400,500}};
    app.canvas.addStroke(line);
    verifyLayout();
    preview("single-page");
    for (int i = 0; i < 5; ++i) {
        tap(C::DocumentAddPage);
        if (i == 0) {
            tap(C::RenamePage);
            app.onTextInput(prompt, "A long page name that needs to be shortened", true);
            verifyLayout();
            preview("two-pages");
        }
        if (i < 2) continue;
        if (i < 4) {
            tap(C::RenamePage);
            app.onTextInput(prompt, i == 2 ? "Oscillations" : "Data", true);
        }
        Stroke sketch = sampleInk(i-2);
        app.canvas.addStroke(sketch);
    }
    assert(ui.pageCount == 6 && ui.pageNumber == 6 && ui.gridStart == 3);
    for (int i = 0; i < 4; ++i) tap(C::DocumentPagePrev);
    tap(C::GridPage);
    assert(app.canvas.strokeCount() == 1 && ui.pageNumber == 1);
    tap(C::DocumentOpen);
    tap(C::JumpDocument);
    app.onTextInput(prompt, "6", true);
    assert(ui.pageNumber == 6);
    tap(C::RenamePage);
    app.onTextInput(prompt, "Geometry", true);
    assert(ui.pageTitle == "Geometry");
    tap(C::RemovePage);
    tap(C::ConfirmRemove);
    assert(ui.pageCount == 5 && ui.canRestorePage);
    tap(C::RestorePage);
    assert(ui.pageCount == 6 && ui.pageTitle == "Geometry");
    auto addSlot = iconBounds(C::DocumentAddPage);
    auto renameSlot = iconBounds(C::RenamePage);
    auto jumpSlot = iconBounds(C::JumpDocument);
    preview("pages");
    tap(C::LayersTab);
    for (int i = 0; i < 3; ++i) tap(C::DocumentAddLayer);
    assert(ui.layerStart == 1 && ui.layerCount == 4);
    tap(C::DocumentLayerPrev);
    tap(C::RenameLayer);
    app.onTextInput(prompt, "Guides", true);
    tap(C::DocumentLayerPrev);
    tap(C::LayerRow+1);
    tap(C::RenameLayer);
    app.onTextInput(prompt, "Construction", true);
    assert(ui.layerNumber == 2 && ui.layerRows[1].name == "Construction");
    verifyLayout();
    assert(addSlot == iconBounds(C::DocumentAddLayer));
    assert(renameSlot == iconBounds(C::RenameLayer));
    assert(jumpSlot == iconBounds(C::JumpLayer));
    tap(C::JumpLayer);
    app.onTextInput(prompt, "4", true);
    assert(ui.showLayers && ui.layerNumber == 4 && ui.pageNumber == 6);
    tap(C::JumpLayer);
    app.onTextInput(prompt, "2", true);
    tap(C::LayerLock);
    tap(C::LayerEye+2);
    assert(ui.layerNumber == 2 && ui.layerRows[0].locked && !ui.layerRows[2].visible);
    preview("layers");
    tap(C::LayersTab);
    for (auto [w,h] : {std::pair{1872,1404}, {758,1024}, {1024,758}, {1404,1872}}) {
        app.resize(w,h);
        verifyLayout();
    }
    tap(art::Menu);
    assert(emptyHome == homeSlots());
    tap(C::ContinueNote);
    assert(ui.pageNumber == 6);
    tap(art::Gear);
    tap(C::Export);
    tap(C::AsPDF);
    tap(C::PDFRange);
    app.onTextInput(prompt, "1-2", true);
    assert(ui.pdfFirst == 1 && ui.pdfLast == 2);
    preview("pdf");
    host.periodicTicks = true;
    tap(C::WriteExport);
    assert(ui.screen == S::Working);
    for (int i = 0; i < 2000 && ui.screen == S::Working; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        app.onTick(++time);
    }
    assert(ui.panel == C::Panel::None && ui.hint.starts_with("Saved "));
    std::string pdf;
    assert(Storage::readFile(dir+"/"+ui.exportName, pdf, 4000000));
    assert(pdf.starts_with("%PDF-1.4") && pdf.find("/Count 2 ") != std::string::npos && pdf.ends_with("%%EOF\n"));
    if (auto folder = std::getenv("INK_DASHBOARD_PREVIEWS"))
        assert(Storage::writeTextAtomic(std::string(folder)+"/pages.pdf", pdf));
    host.periodicTicks = false;
    tap(art::Gear);
    tap(C::Export);
    tap(C::AsNotebook);
    tap(C::WriteExport);
    NotebookDocument copy;
    assert(Storage::loadDocument(dir+"/"+ui.exportName, copy));
    assert(copy.pageCount() == 6 && copy.activePage()->name == "Geometry");
    tap(art::Menu);
    tap(C::New);
    tap(art::Menu);
    tap(C::MoreRow);
    tap(C::DeleteRow);
    tap(C::ConfirmDelete);
    tap(C::Preferences);
    tap(C::ShowTrash);
    assert(ui.trashCount == 1 && ui.trashBytes);
    tap(C::PurgeNote);
    tap(C::Back);
    tap(C::RestoreNote);
    assert(ui.librarySize == 2);
    NotesWorkspace restart(true);
    restart.init(1404,1872,dir,host);
    assert(restart.ui.presets[0].brush == ToolType::Pencil && restart.ui.presets[0].shade == 85);
    assert(!restart.ui.resumeId.empty());
    std::puts("[PASS] Page grid, jump, rename, restore, presets, resume, trash, editable copy and PDF");
}

void DashboardTest::workflow() {
    start();
    assert(ui.screen == S::Welcome && app.forceSave());
    preview("welcome");
    tap(C::WelcomeDone);
    assert(ui.notes.empty());
    preview("empty");
    // A drag off the button, a system interruption and rotation must not create notes.
    auto button = std::find_if(ui.buttons.begin(), ui.buttons.end(), [](auto& b) { return b.action == C::New; });
    assert(button != ui.buttons.end());
    auto r = button->rect;
    PointerSample pen{0,true,(r.x0+r.x1)*.5f,(r.y0+r.y1)*.5f,1800,0,0,InputDevKind::Digitizer,kToolPen,time};
    auto off = pen;
    off.x = 0;
    app.onPointerFrame({pen}, ++time);
    app.onPointerFrame({off}, ++time);
    app.onPointerFrame({}, ++time);
    assert(ui.screen == S::Library);
    app.onPointerFrame({pen}, ++time);
    app.onPointerCancel();
    app.onPointerFrame({}, ++time);
    assert(ui.screen == S::Library);
    app.onPointerFrame({pen}, ++time);
    app.resize(1872,1404);
    app.onPointerFrame({}, ++time);
    assert(ui.screen == S::Library && ui.notes.empty());
    app.resize(1404,1872);
    tap(C::Preferences);
    tap(C::ThemeInk);
    tap(C::Back);
    tap(C::New);
    assert(ui.panel == C::Panel::None);
    preview("board");
    tap(art::Menu);
    assert(ui.notes.size() == 1);
    preview("home");
    tap(C::RenameRow);
    app.onTextInput(prompt, "New name", true);
    assert(ui.notes.front().title == "New name");
    std::string base = dir+"/"+ui.notes.front().id;
    tap(C::Note);
    // Test zoom lock toggle, pinch-only-pan behavior, buttons still zooming, and persistence.
    tap(art::Zoom);
    preview("scale");
    assert(!ui.zoomLocked);
    tap(C::ZoomLock);
    assert(ui.zoomLocked && ui.panel == C::Panel::Scale && ui.hint == "Zoom locked");
    preview("scale-locked");
    // Two-finger pan/pinch immediately after tapping ZoomLock (with Panel::Scale still open)
    // must dismiss the panel and pan at the locked zoom.
    time += 300;
    float baseZoom = app.canvas.camera.zoom;
    Vec2 baseOrigin{app.canvas.camera.x, app.canvas.camera.y};
    auto finger = [&](int slot, float x, float y, int64_t ts) {
        return PointerSample{slot, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, ts};
    };
    ++time;
    app.onPointerFrame({finger(0, 500, 900, time), finger(1, 700, 900, time)}, time);
    app.onPointerFrame({finger(0, 350, 1020, time + 40), finger(1, 950, 1020, time + 40)}, time + 40);
    app.onPointerFrame({finger(0, 300, 1080, time + 80), finger(1, 1100, 1080, time + 80)}, time + 80);
    app.onPointerFrame({}, time + 110);
    time += 120;
    assert(ui.panel == C::Panel::None);
    assert(app.canvas.camera.zoom == baseZoom);
    assert(app.canvas.camera.x != baseOrigin.x || app.canvas.camera.y != baseOrigin.y);
    // Wide-spaced (>760 px, pinchOnly) two-finger drag with slight pinch while locked must still pan.
    Vec2 wideOrigin{app.canvas.camera.x, app.canvas.camera.y};
    ++time;
    app.onPointerFrame({finger(0, 200, 700, time), finger(1, 1100, 700, time)}, time);
    app.onPointerFrame({finger(0, 260, 780, time + 80), finger(1, 1210, 780, time + 80)}, time + 80);
    app.onPointerFrame({finger(0, 320, 860, time + 160), finger(1, 1300, 860, time + 160)}, time + 160);
    app.onPointerFrame({}, time + 200);
    time += 220;
    assert(app.canvas.camera.zoom == baseZoom);
    assert(app.canvas.camera.x != wideOrigin.x || app.canvas.camera.y != wideOrigin.y);
    assert(ui.hidden);
    tap(C::CornerToggle);
    tap(art::Zoom);
    tap(C::Larger);
    assert(app.canvas.camera.zoom > baseZoom);
    tap(C::Smaller);
    assert(std::abs(app.canvas.camera.zoom - baseZoom) < 0.01f);
    tap(C::Actual);
    assert(app.canvas.camera.zoom == 1.0f);
    tap(art::Gear);
    tap(C::Export);
    tap(C::AsSVG);
    tap(C::Back);
    tap(C::AsPNG);
    assert(ui.screen == S::Confirm && !std::filesystem::exists(base+".png"));
    tap(C::WriteExport);
    assert(std::filesystem::exists(base+".png") && !std::filesystem::exists(base+".svg"));
    std::string png;
    assert(Storage::readFile(base+".png", png, 4*1024*1024));
    for (auto format : {C::AsPNG, C::AsSVG}) {
        tap(art::Gear);
        tap(C::Export);
        tap(format);
        tap(C::WriteExport);
    }
    assert(std::filesystem::exists(base+"-2.png") && std::filesystem::exists(base+".svg"));
    std::string original;
    assert(Storage::readFile(base+".png", original, 4*1024*1024) && original == png);
    tap(art::Menu);
    app.resize(1872, 1404);
    NotesWorkspace restart(true);
    restart.init(1872,1404,dir,host);
    assert(restart.ui.screen == S::Library && restart.ui.inkTheme && restart.ui.zoomLocked &&
           restart.ui.notes.size() == 1);
    restart.ui.panel = C::Panel::None;
    restart.ui.zoomLocked = false;
    float unlockedZoom = restart.canvas.camera.zoom;
    ++time;
    restart.onPointerFrame({finger(0, 500, 900, time), finger(1, 700, 900, time)}, time);
    restart.onPointerFrame({finger(0, 320, 900, time + 40), finger(1, 880, 900, time + 40)}, time + 40);
    restart.onPointerFrame({finger(0, 220, 900, time + 80), finger(1, 980, 900, time + 80)}, time + 80);
    restart.onPointerFrame({}, time + 110);
    assert(restart.canvas.camera.zoom > unlockedZoom);
    std::puts("[PASS] Home, themes, inline rename, zoom lock and selective export");
}

void DashboardTest::foldersAndSelection() {
    namespace fs = std::filesystem;
    std::ofstream(dir+"/welcomed") << "1";
    start();
    auto hold = [&](int action, int64_t ms) {
        if (ui.panel == C::Panel::Menu && ui.hint.empty()) verifyLayout();
        for (auto target : ui.buttons) {
            if (target.action != action) continue;
            auto r = target.rect;
            float x = (r.x0 + r.x1) / 2.f, y = (r.y0 + r.y1) / 2.f;
            assert(ui.hit({x, y}) == action);
            time += 500;
            app.onPointerFrame({{0, true, x, y, 0, 0, 0, InputDevKind::Capacitive, 0, time}}, time);
            app.onTick(time + ms);
            app.onPointerFrame({}, time + ms + 30);
            app.consumeRefresh();
            return;
        }
        std::fprintf(stderr, "Missing hold action %d on screen %d\n", action, int(ui.screen));
        assert(false);
    };

    // Settings top-anchored layout preview.
    tap(C::Preferences);
    preview("settings");
    tap(C::Back);

    // Create 2 loose notes + 2 empty course folders.
    tap(C::New); tap(art::Menu);
    tap(C::New); tap(art::Menu);
    tap(C::NewFolder);
    assert(prompt == NotesWorkspace::PromptNewFolder);
    app.onTextInput(prompt, "Linear Algebra", true);
    assert(ui.hint == "Created Linear Algebra");
    app.onTick(time + 3000);
    assert(ui.hint.empty());

    tap(C::NewFolder);
    app.onTextInput(prompt, "Physics", true);
    assert(ui.folderCards.size() == 2 && ui.notes.size() == 2);
    app.onTick(time + 3000);
    assert(ui.hint.empty());
    preview("home-folders");

    // Layout check across all 4 screen sizes with folders + notes visible.
    for (auto [w, h] : {std::pair{1872, 1404}, {758, 1024}, {1024, 758}, {1404, 1872}}) {
        app.resize(w, h);
        verifyLayout();
    }

    // Sort notification + auto-dismiss via onTick at Home.
    tap(C::SortNotes);
    assert(ui.alphabetic && ui.hint == "Sorted A to Z");
    preview("sort-toast");
    app.onTick(time + 2600);
    assert(ui.hint.empty());
    tap(C::SortNotes);
    assert(!ui.alphabetic && ui.hint == "Sorted by recent");
    app.onTick(time + 2600);
    assert(ui.hint.empty());

    // Hold-to-select a note card (400 ms) must NOT open the note on lift.
    hold(C::Note, 450);
    assert(ui.panel == C::Panel::Menu && ui.selecting && !ui.selectingFolders && ui.selectedIds.size() == 1);
    tap(C::Note + 1); // Toggle second note into selection.
    assert(ui.selectedIds.size() == 2);
    preview("selecting");

    // Last-note protection: DeleteSelected should not be offered when all notes are selected.
    assert(std::none_of(ui.buttons.begin(), ui.buttons.end(),
                        [](const auto& b) { return b.action == C::DeleteSelected; }));

    // Batch move both notes into "Linear Algebra".
    tap(C::MoveSelected);
    assert(ui.screen == S::MoveFolder);
    preview("move-folder");
    tap(C::FolderPickRow); // First sorted folder: Linear Algebra.
    assert(!ui.selecting && ui.screen == S::Library && ui.notes.empty());
    assert(ui.folderCards[0].name == "Linear Algebra" && ui.folderCards[0].count == 2);

    // Open folder, create a 3rd note directly inside it, verify folder view & count.
    tap(C::FolderCard);
    assert(ui.currentFolder == "Linear Algebra" && ui.notes.size() == 2);
    tap(C::New);
    tap(art::Menu);
    assert(ui.currentFolder == "Linear Algebra" && ui.notes.size() == 3);
    preview("folder-view");

    // Rename the open folder.
    tap(C::RenameFolder);
    assert(prompt == NotesWorkspace::PromptRenameFolder);
    app.onTextInput(prompt, "Algebra II", true);
    assert(ui.currentFolder == "Algebra II" && ui.notes.size() == 3);
    // Exit back to root Home.
    tap(C::ExitFolder);
    assert(ui.currentFolder.empty() && ui.notes.empty() && ui.folderCards[0].name == "Algebra II");

    // Global search at root must find notes inside folders.
    tap(C::SearchNotes);
    app.onTextInput(prompt, "Note 1", true);
    assert(ui.notes.size() == 1 && ui.notes.front().folder == "Algebra II");
    preview("search-global");
    tap(C::SearchNotes); // Clear search.
    assert(ui.notes.empty());

    // Add a loose note so deleting "Algebra II" WITH notes is allowed (last-note guard).
    tap(C::New);
    tap(art::Menu);
    assert(ui.librarySize == 4 && ui.notes.size() == 1);

    // Hold-to-select empty folder "Physics" -> delete cleanly.
    hold(C::FolderCard + 1, 450);
    assert(ui.selecting && ui.selectingFolders && ui.selectedIds.contains("Physics"));
    tap(C::DeleteSelected);
    assert(ui.screen == S::Delete && ui.deletingFolders && ui.deletingFolderNoteCount == 0);
    tap(C::ConfirmDeleteKeepNotes);
    assert(ui.folderCards.size() == 1 && ui.folderCards[0].name == "Algebra II");

    // Hold-to-select non-empty folder "Algebra II" -> verify 3-way prompt & "Keep notes".
    hold(C::FolderCard, 450);
    tap(C::DeleteSelected);
    assert(ui.screen == S::Delete && ui.deletingFolders && ui.deletingFolderNoteCount == 3 && ui.canDeleteFolderContents);
    preview("delete-folder");
    tap(C::ConfirmDeleteKeepNotes);
    assert(ui.folderCards.empty() && ui.notes.size() == 4 && ui.librarySize == 4);

    // Recreate "Temp", move 2 notes in, then delete folder WITH its contents.
    tap(C::NewFolder);
    app.onTextInput(prompt, "Temp", true);
    hold(C::Note, 450);
    tap(C::Note + 1);
    tap(C::MoveSelected);
    tap(C::FolderPickRow);
    assert(ui.folderCards[0].name == "Temp" && ui.folderCards[0].count == 2 && ui.notes.size() == 2);
    hold(C::FolderCard, 450);
    tap(C::DeleteSelected);
    assert(ui.deletingFolders && ui.deletingFolderNoteCount == 2 && ui.canDeleteFolderContents);
    tap(C::ConfirmDeleteWithNotes);
    assert(ui.folderCards.empty() && ui.librarySize == 2 && ui.notes.size() == 2);

    // Create a note inside a folder and test MoveToRoot.
    tap(C::NewFolder);
    app.onTextInput(prompt, "Chem", true);
    tap(C::FolderCard);
    tap(C::New);
    tap(art::Menu);
    hold(C::Note, 450);
    tap(C::MoveSelected);
    assert(ui.screen == S::MoveFolder);
    tap(C::MoveToRoot);
    assert(ui.currentFolder.empty() && ui.librarySize == 3 && ui.notes.size() == 3);
    assert(ui.folderCards[0].name == "Chem" && ui.folderCards[0].count == 0);

    // Verify 4-size layout after MoveToRoot once toast expires.
    app.onTick(time + 3000);
    assert(ui.hint.empty());
    for (auto [w, h] : {std::pair{1872, 1404}, {758, 1024}, {1024, 758}, {1404, 1872}}) {
        app.resize(w, h);
        verifyLayout();
    }
    std::puts("[PASS] Folders, global search, sort toast, hold-to-select, batch move and 3-way folder delete");
}

void DashboardTest::stress() {
    namespace fs = std::filesystem;
    std::ofstream(dir+"/welcomed") << "1";
    fs::create_directory(dir+"/Images");
    constexpr int total = 12001;
    for (int i = 1; i <= total; ++i) {
        auto base = dir+"/notebook_"+std::to_string(i);
        std::ofstream(base+".indb") << "invalid";
        if (i%10 == 0) std::ofstream(base+".title") << "Course " << i;
        if (i <= 1503) std::ofstream(dir+"/Images/file"+std::to_string(i)+".PDF") << "invalid";
    }
    std::ofstream(dir+"/notebook_1.inkc") << "duplicate";
    std::ofstream(dir+"/notebook_12.title") << std::string(4096, 'z');
    start();
    assert(ui.notes.size() == total && ui.pageCountForScreen() == 2001);
    auto jump = [&](const std::string& value) {
        tap(C::JumpPage);
        assert(prompt == NotesWorkspace::PromptPage);
        app.onTextInput(prompt, value, true);
    };
    tap(C::SortNotes);
    assert(ui.alphabetic && ui.notes.front().title.starts_with("Course"));
    app.onTick(time + 3000);
    assert(ui.hint.empty());
    preview("full");
    for (auto [width,height] : {std::pair{1872,1404}, {758,1024}, {1024,758}, {1404,1872}}) {
        app.resize(width,height);
        verifyLayout();
        app.onKey(25, time++);
        assert(ui.page == 1);
        verifyLayout();
        app.onKey(24, time++);
        assert(ui.page == 0);
    }
    jump("2002");
    assert(ui.page == 0 && !ui.hint.empty());
    jump("2001");
    assert(ui.page == 2000);
    tap(C::SearchNotes);
    app.onTextInput(prompt, "COURSE 11000", true);
    assert(ui.notes.size() == 1 && ui.notes.front().id == "notebook_11000");
    tap(C::SearchNotes);
    tap(C::New);
    assert(app.forceSave() && ui.panel == C::Panel::None);
    assert(fs::exists(dir+"/notebook_12002.indb"));
    tap(art::Plus);
    tap(C::AddImage);
    assert(ui.panel == C::Panel::Menu && ui.screen == S::Browser);
    // Browser lists the Images subfolder plus total + 2 notebooks, skipping unsupported files.
    size_t fileCount = 0;
    for (const auto& entry : ui.files) {
        if (!entry.isDir) {
            assert(classifyImport(entry.path) != ImportKind::Unknown);
            ++fileCount;
        }
    }
    assert(fileCount == total + 2);
    auto lastPage = ui.pageCountForScreen();
    jump(std::to_string(lastPage));
    assert(ui.page == lastPage - 1 && ui.screen == S::Browser);
    assert(fs::file_size(dir + "/notebook_2.indb") == 7);
    std::puts("[PASS] 12,001 notes, unsupported files ignored, page jumps and search");
}

static void testReaderNavigation() {
    using C = Controls;
    DashboardTest home;
    std::vector<std::string> folders;
    for (int i = 0; i < 1400; ++i) folders.push_back(std::string(44, 'a') + std::to_string(1000+i));
    assert(Storage::saveFolders(home.dir, folders));
    assert(Storage::loadFolders(home.dir) == folders);
    assert(Storage::writeTextAtomic(home.dir + "/welcomed", "1"));
    NotebookDocument doc;
    assert(doc.addPage() && doc.addPage() && doc.switchTo(1) && doc.removeActive());
    assert(doc.switchTo(0) && doc.canRestorePage() && doc.undo());
    assert(doc.pageCount() == 3 && doc.active == 1 && doc.removeActive());
    assert(doc.addPage() && doc.pages[1].name != doc.pages[2].name);
    assert(doc.switchTo(0));
    const auto path = home.dir + "/notebook_1.indb";
    assert(Storage::saveDocument(path, doc));
    home.start();
    for (int index : {499, 500, 700}) {
        home.ui.folderPage = index/C::folderPageSize;
        home.app.rebuildFull();
        home.tap(C::FolderCard + index % C::folderPageSize);
        assert(home.ui.currentFolder == folders[index]);
        home.ui.currentFolder.clear();
    }
    DashboardTest session;
    session.dir = home.dir;
    session.start();
    session.tap(C::Note);
    for (auto [width, height] : {std::pair{1404,1872}, {1872,1404}, {758,1024}, {1024,758}}) {
        for (bool left : {false, true}) {
            session.ui.badgeLeft = left;
            session.ui.panel = C::Panel::Insert;
            session.app.resize(width, height);
            session.verifyLayout();
            const auto card = session.ui.panelRect(C::Panel::Insert);
            auto first = session.iconBounds(C::ShapeLine);
            auto last = session.iconBounds(C::ShapeAxes);
            assert(std::abs(first[0] + last[2] - card.x0 - card.x1) <= 2);
            for (int action = C::ShapeLine; action <= C::ShapeAxes; ++action) {
                auto bounds = session.iconBounds(action);
                assert(bounds[1] == first[1] && bounds[3] == first[3]);
            }
        }
    }
    session.ui.panel = C::Panel::None;
    session.app.resize(1404, 1872);
    session.tap(C::DocumentOpen);
    const auto* preview = session.ui.tiles[1].image.pixels.data();
    session.tap(C::DocumentPageNext);
    assert(session.ui.tiles[1].image.pixels.data() == preview);
    assert(session.app.forceSave());
    NotebookDocument original;
    assert(Storage::loadDocument(path, original) && original.active == 0);
    NotesWorkspace reopened;
    reopened.init(1404, 1872, home.dir);
    assert(reopened.ui.pageNumber == 2);
    Stroke ink;
    ink.points = {{60, 300}, {200, 300}};
    const auto oldPixels = session.ui.tiles[1].image.pixels;
    session.app.canvas.addStroke(ink);
    session.tap(C::DocumentPageNext);
    assert(session.ui.tiles[1].image.pixels != oldPixels);
    assert(session.app.forceSave() && Storage::loadDocument(path, original));
    assert(original.pages[1].canvas.strokeCount() == 1);
    auto checkpoint = Storage::capturePage(original.pages[1]);
    assert(Storage::writeCheckpoint(path, checkpoint));
    assert(Storage::recoverCheckpoint(path, original) && original.active == 1);
    assert(Storage::writeTextAtomic(home.dir + "/folders",
                                     std::string(Storage::folderRegistryLimit + 1, 'x')));
    bool ok;
    assert(Storage::loadFolders(home.dir, &ok).empty() && !ok);
    assert(!Storage::saveFolders(home.dir, {}));
    std::puts("[PASS] Large folders, page restore, read-only navigation, preview reuse and checkpoint identity");
}

static void testFileExplorerAndShareWorkflow() {
    namespace fs = std::filesystem;
    using C = Controls;
    using S = C::Screen;

    TestDirectory rootTemp;
    const fs::path root(rootTemp.path);
    const fs::path dataDir = root / "InkCanvas";
    const fs::path photoNested = root / "Photo" / "nested";
    const fs::path dropboxDir = root / "Dropbox PocketBook";
    const fs::path downloadsDir = root / "Downloads";
    fs::create_directories(dataDir);
    fs::create_directories(photoNested);
    fs::create_directories(dropboxDir);
    fs::create_directories(downloadsDir);
    fs::create_directories(root / ".hidden_dir");
    fs::create_directories(root / "system");
    Storage::writeTextAtomic((root / "Photo" / "ignore.txt").string(), "skip");

    Surface8 sample;
    sample.resize(80, 60);
    sample.fillRect(0, 0, 80, 60, 120);
    assert(Storage::exportPNG((photoNested / "sketch.png").string(), sample));

    DashboardTest t;
    t.dir = dataDir.string();
    t.start();
    t.tap(C::WelcomeDone);
    t.tap(C::New);
    Stroke mark;
    mark.points = {{120, 120}, {320, 220}};
    t.app.canvas.addStroke(mark);
    assert(t.app.forceSave());

    // 1. Open File Explorer from Insert -> Browse files; lands in Photo since Images is empty.
    t.tap(art::Plus);
    t.tap(C::AddImage);
    assert(t.ui.panel == C::Panel::Menu && t.ui.screen == S::Browser && !t.ui.browserPickFolder);
    assert(fs::path(t.ui.browserDir).lexically_normal() == (root / "Photo").lexically_normal());
    // ignore.txt must be filtered out; nested/ folder must appear.
    assert(t.ui.files.size() == 1 && t.ui.files[0].isDir && t.ui.files[0].name == "nested");

    // Check layout across all 4 orientations in import browser mode.
    for (auto [w, h] : {std::pair{1404, 1872}, {1872, 1404}, {758, 1024}, {1024, 758}}) {
        t.app.resize(w, h);
        t.verifyLayout();
    }
    t.app.resize(1404, 1872);

    // Jump to Storage root and ensure hidden dot-dirs and system/ are hidden.
    int storageIdx = -1;
    for (int i = 0; i < int(t.ui.browserPlaces.size()); ++i)
        if (t.ui.browserPlaces[i].label == "Storage") storageIdx = i;
    assert(storageIdx >= 0);
    t.tap(C::BrowserPlace + storageIdx);
    for (const auto& entry : t.ui.files)
        assert(entry.name != ".hidden_dir" && entry.name != "system");

    // Enter Photo -> nested, go Up, re-enter nested, and import sketch.png.
    int photoIdx = -1;
    for (int i = 0; i < int(t.ui.browserPlaces.size()); ++i)
        if (t.ui.browserPlaces[i].label == "Photo") photoIdx = i;
    assert(photoIdx >= 0);
    t.tap(C::BrowserPlace + photoIdx);
    t.tap(C::File);
    assert(t.ui.files.size() == 1 && !t.ui.files[0].isDir && t.ui.files[0].name == "sketch.png");
    t.tap(C::BrowserUp);
    assert(fs::path(t.ui.browserDir).lexically_normal() == (root / "Photo").lexically_normal());
    t.tap(C::File);
    t.tap(C::File);
    assert(t.ui.panel == C::Panel::Place);
    t.tap(C::Accept);

    // 2. Share & Export from Document header -> Dropbox target + custom filename.
    t.tap(C::DocumentOpen);
    t.tap(C::Export);
    assert(t.ui.panel == C::Panel::Menu && t.ui.screen == S::Format);
    for (auto [w, h] : {std::pair{1404, 1872}, {1872, 1404}, {758, 1024}, {1024, 758}}) {
        t.app.resize(w, h);
        t.verifyLayout();
    }
    t.app.resize(1404, 1872);
    t.tap(C::AsPDF);
    assert(t.ui.screen == S::Confirm);
    for (auto [w, h] : {std::pair{1404, 1872}, {1872, 1404}, {758, 1024}, {1024, 758}}) {
        t.app.resize(w, h);
        t.verifyLayout();
    }
    t.app.resize(1404, 1872);

    int dropboxIdx = -1;
    for (int i = 0; i < int(t.ui.shareTargets.size()); ++i)
        if (t.ui.shareTargets[i].label == "Dropbox") dropboxIdx = i;
    assert(dropboxIdx >= 0);
    t.tap(C::ShareTarget + dropboxIdx);
    t.tap(C::ExportRename);
    assert(t.prompt == NotesWorkspace::PromptExportName);
    t.app.onTextInput(t.prompt, "lecture-notes", true);
    assert(t.ui.exportName == "lecture-notes.pdf");
    t.tap(C::WriteExport);
    std::string pdf;
    const fs::path pdfPath = dropboxDir / "InkCanvas" / "lecture-notes.pdf";
    assert(Storage::readFile(pdfPath.string(), pdf, 4000000));
    assert(pdf.starts_with("%PDF-1.4") && pdf.ends_with("%%EOF\n"));

    // 3. Share & Export from Home Actions -> pick Downloads folder via File Explorer -> PNG.
    t.tap(art::Menu);
    t.tap(C::MoreRow);
    assert(t.ui.screen == S::Actions);
    t.verifyLayout();
    t.tap(C::ShareNote);
    assert(t.ui.screen == S::Format && t.ui.shareFromHome);
    t.tap(C::Back);
    assert(t.ui.screen == S::Library && !t.ui.shareFromHome);

    t.tap(C::MoreRow);
    t.tap(C::ShareNote);
    t.tap(C::AsPNG);
    t.tap(C::ExportPickFolder);
    assert(t.ui.screen == S::Browser && t.ui.browserPickFolder);
    for (auto [w, h] : {std::pair{1404, 1872}, {1872, 1404}, {758, 1024}, {1024, 758}}) {
        t.app.resize(w, h);
        t.verifyLayout();
    }
    t.app.resize(1404, 1872);

    int dlIdx = -1;
    for (int i = 0; i < int(t.ui.browserPlaces.size()); ++i)
        if (t.ui.browserPlaces[i].label == "Downloads") dlIdx = i;
    assert(dlIdx >= 0);
    t.tap(C::BrowserPlace + dlIdx);
    t.tap(C::BrowserChooseDir);
    assert(t.ui.screen == S::Confirm &&
           fs::path(t.ui.exportDir).lexically_normal() == downloadsDir.lexically_normal());
    t.tap(C::ExportRename);
    t.app.onTextInput(t.prompt, "board-snap", true);
    assert(t.ui.exportName == "board-snap.png");
    t.tap(C::WriteExport);
    assert(fs::exists(downloadsDir / "board-snap.png"));
    assert(t.ui.panel == C::Panel::Menu && t.ui.screen == S::Library && !t.ui.shareFromHome);

    std::puts("[PASS] File Explorer navigation, nested import, Share & Export targets and rename");
}

} // namespace

void runWorkspaceHomeTests() {
    testReaderNavigation();
    testFileExplorerAndShareWorkflow();
    DashboardTest{}.illustratedLibrary();
    DashboardTest{}.notebookTools();
    DashboardTest{}.workflow();
    DashboardTest{}.foldersAndSelection();
    DashboardTest{}.stress();
    testNotebookWorkspace();
    testNotesPaginationRedraw();
    testNotesFlowAndCleanList();
}
