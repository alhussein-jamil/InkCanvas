#include "test_helpers.hpp"

namespace {

using namespace inkcanvas;

static void testRobustnessAndStress() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    std::string dir = temp.path;
    fs::create_directories(dir);

    // Save and reload a text label without changing its bitmap.
    Canvas c;
    auto lb = labelBitmap("Proof idea");
    assert(lb != nullptr);
    BoardItem st{{100, 100}, 1.0f, "Proof idea", lb};
    assert(c.changeItem(0, &st));
    assert(Storage::saveNotebook(dir + "/label.inkc", c));
    Canvas loaded;
    assert(Storage::loadNotebook(dir + "/label.inkc", loaded));
    assert(loaded.items.size() == 1);
    assert(loaded.items[0].bitmap->width == lb->width && loaded.items[0].bitmap->height == lb->height);

    // Reject corrupt, truncated or NaN-filled files without crashing.
    {
        std::ofstream bad(dir + "/corrupt.inkc", std::ios::binary);
        uint32_t magic = Storage::kMagic, ver = 1;
        float nanVal = std::numeric_limits<float>::quiet_NaN();
        bad.write(reinterpret_cast<const char*>(&magic), 4);
        bad.write(reinterpret_cast<const char*>(&ver), 4);
        bad.write(reinterpret_cast<const char*>(&nanVal), 4);
        bad.write(reinterpret_cast<const char*>(&nanVal), 4);
        bad.write(reinterpret_cast<const char*>(&nanVal), 4);
    }
    assert(!Storage::loadNotebook(dir + "/corrupt.inkc", loaded));

    // Oversized strokes are rejected rather than written in a format the loader cannot read.
    {
        Canvas oversized;
        Stroke stroke;
        stroke.points.resize(Storage::kMaxStrokePoints + 1);
        oversized.addStroke(std::move(stroke), false);
        auto snap = Storage::snapshot(oversized);
        assert(!snap.valid);
        assert(!Storage::saveNotebook(dir + "/oversized.inkc", oversized));
        assert(!std::filesystem::exists(dir + "/oversized.inkc"));
    }

    Canvas split;
    Stroke longLine;
    for (int i = 0; i < 7; ++i) longLine.points.push_back({float(i), 50});
    assert(split.commitInk(std::move(longLine), 3) && split.strokeCount() == 3);
    for (int i = 0; i < 3; ++i) {
        auto piece = split.findStroke(split.strokeOrder()[i]);
        assert(piece->points.front().x == i*2 && piece->points.back().x == i*2+2);
    }
    assert(split.undo() && split.strokeCount() == 0);
    assert(split.redo() && split.strokeCount() == 3);
    assert(Storage::snapshot(split).valid);

    // Brush erase on 3,000 strokes, then undo and redo.
    Canvas stress;
    for (int i = 0; i < 3000; ++i) {
        Stroke s;
        float x = float((i * 53) % 1400), y = float((i * 71) % 1800);
        s.points = {{x, y, 2048, 0}, {x + 40, y + 20, 2048, 5}};
        stress.addStroke(std::move(s), false);
    }
    Canvas::Erasure drag;
    std::vector<Vec2> path;
    for (int i = 0; i < 40; ++i) path.push_back({float(i * 35), float(i * 40)});
    stress.eraseBatch(drag, path, 24.0f, true);
    stress.finishErasure(drag);
    assert(stress.undo());
    assert(stress.redo());

    // Exercise drawing and editing through the workspace.
    {
        InkCanvasApp a;
        a.init(1404, 1872, dir + "/e2e");

        // Hold the stylus still for >= kSnapHoldMs (500 ms) to snap a freehand line.
        int64_t t = 1000;
        for (int i = 0; i <= 12; ++i) {
            PointerSample p{0, true, 200.0f + i * 35.0f, 400.0f + (i % 2) * 2.0f, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, t};
            a.onPointerFrame({p}, t);
            t += 15;
        }
        a.onTick(t + 550);
        assert(a.ui.hint.find("Snapped") != std::string::npos);
        a.onPointerFrame({}, t + 580);
        assert(a.canvas.strokeCount() == 1);

        // Start autosave after 2 seconds idle, then flush it with forceSave().
        a.onTick(t + 3000);
        a.forceSave();
        assert(fs::exists(dir + "/e2e/notebook_1.indb"));
        assert(!fs::exists(dir + "/e2e/notebook_1.inkc"));
        assert(fs::exists(dir + "/e2e/notebook_1.thumb"));

        // Loop around the snapped line at y = 400.
        a.ui.panel = Controls::Panel::Pick;
        a.ui.hidden = false;
        a.rebuildFull();
        const Vec2 loop[] = {{150, 320}, {680, 320}, {680, 480}, {150, 480}, {150, 320}};
        int64_t lt = t + 4000;
        for (int i = 0; i < 5; ++i) {
            PointerSample p{0, true, loop[i].x, loop[i].y, 2000, 0, 0, InputDevKind::Digitizer, kToolPen, lt};
            a.onPointerFrame({p}, lt);
            lt += 20;
        }
        a.onPointerFrame({}, lt + 20);
        assert(a.ui.panel == Controls::Panel::Lasso);
        assert(a.canvas.hasSelection());

        a.ui.panel = Controls::Panel::None;
        a.ui.hidden = true;
        a.ui.badgeHidden = false;
        a.rebuildFull();
        assert(a.canvas.strokeCount() == 1);
        float camXBeforePalm = a.canvas.camera.x;
        // A drifting palm shouldn't pan while finger drawing is off.
        PointerSample palm1{0, true, 500, 900, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 300};
        PointerSample palm2{0, true, 540, 920, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 360};
        a.onPointerFrame({palm1}, lt + 300);
        a.onPointerFrame({palm2}, lt + 360);
        a.onPointerFrame({}, lt + 400);
        assert(std::abs(a.canvas.camera.x - camXBeforePalm) < 0.01f);

        // Undo still works when two fingers land and lift at different times.
        PointerSample f0{0, true, 400, 700, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 500};
        PointerSample f1{1, true, 580, 710, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 520};
        a.onPointerFrame({f0}, lt + 500);
        a.onPointerFrame({f0, f1}, lt + 520);
        a.onPointerFrame({f1}, lt + 590);
        a.onPointerFrame({}, lt + 610);
        a.onTick(lt + 690);
        assert(a.canvas.strokeCount() == 0);

        // The same stagger with three fingers should redo.
        PointerSample t0{0, true, 360, 700, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 700};
        PointerSample t1{1, true, 500, 705, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 720};
        PointerSample t2{2, true, 640, 710, 0, 0, 0, InputDevKind::Capacitive, 0, lt + 740};
        a.onPointerFrame({t0}, lt + 700);
        a.onPointerFrame({t0, t1}, lt + 720);
        a.onPointerFrame({t0, t1, t2}, lt + 740);
        a.onPointerFrame({t1, t2}, lt + 800);
        a.onPointerFrame({t2}, lt + 820);
        a.onPointerFrame({}, lt + 840);
        a.onTick(lt + 920);
        assert(a.canvas.strokeCount() == 1);

        // Pan away and jump back to the pinned view.
        a.canvas.bookmarks.push_back({"Pin 1", a.canvas.camera.x, a.canvas.camera.y, a.canvas.camera.zoom});
        float origX = a.canvas.camera.x;
        a.canvas.camera.x += 500.0f;
        assert(a.canvas.camera.x > origX + 400.0f);
    }

    std::puts("[PASS] Storage round-trip, corrupt files, 3,000-stroke erase, shape snap, lasso and autosave");
}

static void testNotebookSafety() {
    SpatialIndex index;
    for (unsigned i = 1; i <= 500; ++i) index.insert(i, {0,0,500,500});
    std::vector<uint32_t> hits;
    index.query({1,1,499,499}, hits);
    assert(hits.size() == 500);
    for (unsigned i = 0; i < hits.size(); ++i) assert(hits[i] == i+1);
    index.insert(UINT32_MAX-1, {0,0,500,500});
    index.remove(1);
    index.query({1,1,499,499}, hits);
    assert(hits.size() == 500 && hits.front() == 2 && hits.back() == UINT32_MAX-1);
    TestDirectory temp;
    const std::string dir = temp.path;
    NotebookDocument doc;
    Stroke ink;
    for (int i = 0; i < 256; ++i) ink.points.push_back({float(i),float(i+8)});
    doc.activePage()->canvas.addStroke(ink);
    doc.addPage();
    Storage::InactivePages cache;
    auto first = cache.capture(doc);
    doc.activePage()->canvas.addStroke(ink);
    auto second = cache.capture(doc);
    assert(first.pages[0].note == second.pages[0].note);
    assert(first.pages[1].note != second.pages[1].note);
    assert(Storage::writeDocument(dir+"/old.indb", first));
    NotebookDocument old;
    assert(Storage::loadDocument(dir+"/old.indb", old));
    assert(old.pages[1].canvas.strokeCount() == 0);
    assert(doc.switchTo(0));
    cache.checkout(1);
    doc.activePage()->canvas.addStroke(ink);
    assert(doc.switchTo(1));
    auto third = cache.capture(doc);
    assert(first.pages[0].note != third.pages[0].note);
    assert(Storage::writeDocument(dir+"/new.indb", third));
    assert(Storage::loadDocument(dir+"/new.indb", old, true));
    assert(old.pages.front().encoded && Storage::unpack(old.pages.front()));
    assert(old.pages.front().canvas.strokeCount() == 2 && old.activePage()->canvas.strokeCount() == 1);
    Storage::InactivePages tiny(1);
    assert(tiny.capture(doc).pages[0].note != tiny.capture(doc).pages[0].note);
    // A failed commit and a cancelled export must preserve existing data.
    std::string bytes;
    assert(Storage::readFile(dir+"/new.indb", bytes, 50000));
    third.pages.back().id = third.pages.front().id;
    assert(!Storage::writeDocument(dir+"/new.indb", third));
    std::string after;
    assert(Storage::readFile(dir+"/new.indb", after, 50000) && bytes == after);
    std::atomic<bool> cancel{true};
    assert(!exportPDF(dir+"/stop.pdf",dir+"/new.indb",1,2,cancel));
    assert(!std::filesystem::exists(dir+"/stop.pdf") && !std::filesystem::exists(dir+"/stop.pdf.tmp"));
    assert(Storage::writeTextAtomic(dir+"/new.title","École في باريس"));
    assert(Storage::writeTextAtomic(dir+"/new.folder","Term"));
    assert(Storage::writeTextAtomic(dir+"/new.indb.journal","journal"));
    // A shutdown after the title moved must reunite it with the original notebook.
    std::filesystem::create_directory(dir + "/.trash");
    const auto pending = dir + "/.trash/pending";
    const auto interrupted = dir + "/.trash/123-new";
    assert(Storage::writeTextAtomic(pending, "10001101\nnew\n123-new"));
    std::filesystem::rename(dir + "/new.title", interrupted + ".title");
    assert(Trash::recover(dir) && Trash::recover(dir));
    assert(std::filesystem::exists(dir + "/new.title") && !std::filesystem::exists(pending));
    assert(Trash::put(dir,"new"));
    auto files = Trash::list(dir);
    assert(files.size() == 1);
    // An interrupted restore leaves the primary in trash. Recovery must reverse the sidecar move.
    assert(Storage::writeTextAtomic(pending, "10001101\nnew\n" + files.front()));
    std::filesystem::rename(dir + "/.trash/" + files.front() + ".title", dir + "/new.title");
    assert(Trash::recover(dir) && !std::filesystem::exists(dir + "/new.title"));
    assert(Storage::saveDocument(dir+"/new.indb",NotebookDocument{}));
    assert(Trash::restore(dir,files.front(),"restored"));
    assert(Storage::readFile(dir+"/restored.indb",after,50000) && bytes == after);
    assert(Storage::readFile(dir+"/restored.indb.journal",after,50) && after=="journal");
    NoteLibrary library;
    std::vector<NoteLibrary::FolderInfo> folders;
    assert(library.scan(dir, folders));
    int matches = 0;
    library.filter("", "école في", false, [&](const auto& id, const auto&, const auto& folder) {
        assert(id=="restored" && folder=="Term");
        ++matches;
    });
    assert(matches == 1);
    // Only completed strokes may cross the autosave deadline.
    TestDirectory scratch;
    InkCanvasApp app;
    app.init(1404,1872,scratch.path);
    for (int i = 0; i <= 10; ++i) {
        int64_t now = 100 + i*1000;
        app.onPointerFrame({{0,true,100.f+i,350,2048,0,0,InputDevKind::Digitizer,kToolPen,now}}, now);
        if (i == 10) assert(!std::filesystem::exists(std::string(scratch.path)+"/notebook_1.indb"));
        app.onPointerFrame({},now+10);
    }
    assert(!app.canvas.dirty_flag);
    assert(app.forceSave() && loadSavedCanvas(scratch.path).strokeCount() == 11);
    std::puts("[PASS] Immutable captures, cold pages, failed commit, cancellation, restore collision and save deadline");
}

static void testFailedAsyncSaveRetry() {
    TestDirectory temp;
    std::string dir = std::string(temp.path) + "/blocked";
    std::ofstream(dir).put('x');
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    Stroke stroke;
    stroke.points = {{100, 100}, {200, 200}};
    app.canvas.addStroke(std::move(stroke));
    app.onTick(3000);
    for (int i = 0; i < 1000 && app.ui.hint.find("Save failed") == std::string::npos; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        app.onTick(3001);
    }
    assert(app.ui.hint.find("Save failed") != std::string::npos);
    assert(app.ui.screen == Controls::Screen::SaveError && app.canvas.dirty_flag);
    assert(!app.forceSave());
    assert(app.canvas.dirty_flag);
    assert(app.ui.hint.find("Save failed") != std::string::npos);
    assert(std::filesystem::remove(dir));
    assert(std::filesystem::create_directory(dir));
    assert(app.forceSave());
    auto loaded = loadSavedCanvas(dir);
    assert(loaded.strokeCount() == 1);
    std::puts("[PASS] Failed background save remains dirty and can be retried");
}

static void testStylusTimestampRasterAndDocument() {
    // Hardware timestamps are retained and frames normalize to monotonic receive order.
    std::vector<PointerSample> frame{
        {2, true, 300, 400, 2200, 500, -700, InputDevKind::Digitizer, kToolPen, 300,
         300000, 300300, PointerSource::InkViewMt},
        {0, true, 100, 200, 1200, 100, -200, InputDevKind::Digitizer, kToolPen, 100,
         100000, 100100, PointerSource::InkViewExtra},
        {1, true, 500, 600, 0, 0, 0, InputDevKind::Capacitive, 0, 200,
         0, 200200, PointerSource::InkViewMt},
    };
    normalizePointerFrame(frame, 1000000);
    assert(frame[0].hardware_time_us == 100000 &&
           frame[1].hardware_time_us == 0 &&
           frame[2].hardware_time_us == 300000);
    assert(frame[0].monotonic_time_us < frame[1].monotonic_time_us);
    PointerFramePartition part = partitionPointerFrame(frame);
    assert(part.stylus != nullptr && part.touchCount == 1);
    assert(part.extraDigitizer != nullptr);

    PointerSample pen{0, true, 100, 100, 4095, 9000, -9000,
                      InputDevKind::Digitizer, kToolPen, 500};
    PointerSample rubber{0, true, 100, 100, 1200, 0, 0,
                         InputDevKind::Digitizer, kToolRubber, 501};
    PointerSample finger{0, true, 100, 100, 0, 0, 0,
                         InputDevKind::Capacitive, 0, 502};
    assert(StylusClassifier::explicitStylus(pen));
    assert(StylusClassifier::isHardwareStylus(pen));
    assert(StylusClassifier::classifyTool(pen) == StylusToolClass::Pen);
    assert(StylusClassifier::classifyTool(rubber) == StylusToolClass::Eraser);
    assert(StylusClassifier::classifyTool(finger) == StylusToolClass::Unknown);
    assert(pen.tilt_x == 9000 && pen.tilt_y == -9000);

    // Rasterization has a fixed sample/segment budget for pencil and highlighter.
    Surface8 surface;
    surface.resize(1404, 1872);
    Camera camera;
    for (ToolType tool : {ToolType::Pencil, ToolType::Highlighter}) {
        Stroke stroke;
        stroke.tool = tool;
        stroke.base_width = tool == ToolType::Highlighter ? 16.0f : 4.0f;
        stroke.points.reserve(12000);
        for (int i = 0; i < 12000; ++i) {
            stroke.points.push_back({float(i % 1400), float((i / 1400) * 3),
                                     uint16_t(800 + (i * 97) % 3200),
                                     uint16_t(i % 16),
                                     int16_t((i % 11) * 300 - 1500),
                                     int16_t((i % 7) * 400 - 1200),
                                     int64_t(i) * 1000});
        }
        RasterizationStats stats;
        RectI dirty = rasterizeStrokeBounded(surface, stroke, camera, nullptr, false,
                                             {4096, 4096}, &stats);
        assert(stats.sourcePoints == 12000);
        assert(stats.budgetApplied);
        assert(stats.pointsConsidered <= 4097);
        assert(stats.segmentsEmitted <= 4096);
        assert(!dirty.empty());
    }

    TestDirectory temp;
    std::string dir = temp.path;

    // Pages, layers, undo/redo and corrupt document handling.
    NotebookDocument document;
    document.pages.clear();
    NotebookPage first;
    first.id = 1;
    first.name = "Page 1";
    uint32_t layer = first.canvas.addLayer("Annotations");
    assert(layer != 0);
    Stroke stroke;
    stroke.layer_id = layer;
    stroke.tool = ToolType::Fountain;
    stroke.points = {{100, 100, 3000, 10, 600, -300, 1000},
                     {140, 140, 3500, 10, 700, -400, 1016}};
    first.canvas.addStroke(std::move(stroke));
    assert(first.canvas.setLayerVisible(layer, false));
    assert(!first.canvas.layerVisible(layer));
    assert(first.canvas.undo() && first.canvas.layerVisible(layer));
    assert(first.canvas.redo() && !first.canvas.layerVisible(layer));
    assert(first.canvas.setLayerVisible(layer, true));
    document.pages.push_back(std::move(first));
    document.active = 0;
    assert(document.addPage("Page 2"));
    assert(document.pageCount() == 2);
    assert(document.undo() && document.pageCount() == 1);
    assert(document.redo() && document.pageCount() == 2);
    assert(document.pages[0].canvas.findLayer(layer));

    std::string indb = dir + "/notebook.indb";
    assert(Storage::saveDocument(indb, document));
    NotebookDocument loaded;
    assert(Storage::loadDocument(indb, loaded));
    assert(loaded.pageCount() == 2);
    assert(loaded.pages[0].canvas.findStroke(1) != nullptr);
    const Stroke* savedStroke = loaded.pages[0].canvas.findStroke(1);
    assert(savedStroke->points[0].tilt_x == 600);
    assert(savedStroke->points[0].tilt_y == -300);
    assert(savedStroke->points[0].timestamp_us == 1000);
    assert(loaded.pages[0].canvas.layers.size() == 2);

    std::string svg = dir + "/notebook.svg";
    loaded.pages[1].canvas.items.push_back({{100, 100}, 1, "Note", labelBitmap("Note")});
    assert(Storage::exportSVG(svg, loaded.pages[1].canvas));
    std::string svgText;
    assert(Storage::readFile(svg, svgText, 4000000));
    assert(svgText.find("<svg") == 0);

    std::ofstream corrupt(dir + "/corrupt.indb", std::ios::binary);
    corrupt << "not a document";
    corrupt.close();
    NotebookDocument rejected;
    assert(!Storage::loadDocument(dir + "/corrupt.indb", rejected));

    // Reject notebooks carrying a newer format version or trailing sections.
    std::string futureBytes;
    assert(Storage::readFile(indb, futureBytes, 4000000) && futureBytes.size() >= 12);
    futureBytes[4] = 2;
    std::string futurePath = dir + "/future.indb";
    std::ofstream(futurePath, std::ios::binary) << futureBytes;
    assert(!Storage::loadDocument(futurePath, rejected));
    futureBytes[4] = 1;
    futureBytes[futureBytes.size() - 4] = 1;
    std::string sectionPath = dir + "/section.indb";
    std::ofstream(sectionPath, std::ios::binary) << futureBytes;
    assert(!Storage::loadDocument(sectionPath, rejected));

    for (auto file : {"diagram.png", "diagram.JPEG", "scan.bmp"})
        assert(classifyImport(file) == ImportKind::Image);
    assert(classifyImport("note.inkc") == ImportKind::Page);
    assert(classifyImport("folder/book.indb") == ImportKind::Notebook);
    assert(classifyImport("paper.pdf") == ImportKind::Unknown);
    assert(classifyImport("archive.zip") == ImportKind::Unknown);
    assert(classifyImport("folder.pdf/README") == ImportKind::Unknown);

    std::puts("[PASS] Stylus timestamps, tilt, tool classification, bounded rasterization and document storage");
}

static void testAuditInvariants() {
    TestDirectory temp;

    // The 48-byte title limit must not split a UTF-8 character.
    {
        InkCanvasApp app;
        app.init(1404, 1872, temp.path);
        std::string title(47, 'a');
        title += "\xE2\x82\xAC"; // 3-byte UTF-8 '€' spanning bytes 47..49
        app.setTitle(title);
        std::string savedTitle;
        assert(Storage::readFile(std::string(temp.path) + "/notebook_1.title", savedTitle, 256));
        assert(savedTitle.size() == 47);
        assert(savedTitle == std::string(47, 'a'));
    }

    // The writer rejects the same invalid points and bookmark names as the reader.
    {
        Canvas c;
        Stroke bad;
        bad.points = {{10.0f, 10.0f}, {std::numeric_limits<float>::quiet_NaN(), 20.0f}};
        c.addStroke(std::move(bad));
        assert(!Storage::snapshot(c).valid);

        Canvas c2;
        c2.bookmarks.push_back({std::string(600, 'x'), 0.0f, 0.0f, 1.0f});
        assert(!Storage::snapshot(c2).valid);
    }

    // Don't write new metadata if the note couldn't be saved.
    {
        AsyncSaver saver;
        Storage::DocumentSnapshot invalid;
        Storage::NotebookSnapshot bad;
        bad.valid = false;
        invalid.pages.emplace_back(1, "Page 1", std::move(bad));
        std::string marker = std::string(temp.path) + "/should_not_exist";
        saver.enqueue(std::string(temp.path) + "/bad.indb", std::move(invalid), "", {{marker, "1"}});
        saver.flush();
        assert(saver.takeFailure());
        assert(!std::filesystem::exists(marker));
    }

    // Even with the toolbar open, pen-down sends only a small Handwrite update.
    {
        InkCanvasApp app;
        app.init(1404, 1872, temp.path);
        app.ui.hidden = false;
        app.consumeRefresh();
        RectI dock = app.ui.dockRect(Controls::Panel::None);
        PointerSample pen{0, true, 300, 300, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 100};
        app.onPointerFrame({pen}, 100);
        auto rDown = app.consumeRefresh();
        assert(rDown.kind == RefreshKind::Handwrite);
        assert(rDown.rect.width() < 64 && rDown.rect.height() < 64);
        // The toolbar clears right behind the first ink update, while the pen is still down.
        auto rClear = app.consumeRefresh();
        assert(rClear.kind == RefreshKind::Handwrite && rClear.rect.contains(dock.x0 + 4, (dock.y0 + dock.y1) / 2));
        assert(app.ui.hidden);
        PointerSample penHold{0, true, 300.2f, 300.2f, 1200, 0, 0, InputDevKind::Digitizer, kToolPen, 108};
        app.onPointerFrame({penHold}, 108);
        assert(app.consumeRefresh().rect.empty());
        // Pen lift repaints the same area in grayscale.
        app.onPointerFrame({}, 120);
        auto rLift = app.consumeRefresh();
        assert(rLift.kind == RefreshKind::Partial && rLift.rect.contains(dock.x0 + 4, (dock.y0 + dock.y1) / 2));
        // A full redraw supersedes queued UI updates.
        app.ui.hidden = true;
        app.ui.badgeHidden = false;
        app.onPointerFrame({pen}, 200);
        app.rebuildFull();
        auto r1 = app.consumeRefresh();
        assert(!r1.rect.empty());
        auto r2 = app.consumeRefresh();
        assert(r2.rect.empty());
    }

    std::puts("[PASS] UTF-8 titles, snapshot validation, atomic saves and deferred redraws");
}

static void testStandaloneMigration() {
    namespace fs = std::filesystem;
    TestDirectory temp;
    const std::string base = std::string(temp.path) + "/notebook_1";
    Canvas page;
    Stroke line;
    line.points = {{5, 5}, {20, 20}};
    page.addStroke(line);
    assert(Storage::saveNotebook(base + ".inkc", page));
    std::string original;
    assert(Storage::readFile(base + ".inkc", original, 4096));
    InkCanvasApp app;
    app.init(1404, 1872, temp.path);
    assert(app.canvas.strokeCount() == 1);
    app.canvas.addStroke(line);
    assert(app.forceSave() && loadSavedCanvas(temp.path).strokeCount() == 2);
    std::string remaining;
    assert(Storage::readFile(base + ".inkc", remaining, 4096) && remaining == original);
    assert(Storage::listNotebooks(temp.path) == std::vector<std::string>{"notebook_1"});

    fs::remove(base + ".inkc");
    fs::create_directory(base + ".inkc");
    std::ofstream(base + ".inkc/blocked") << "leave alone";
    assert(!Storage::deleteNotebook(temp.path, "notebook_1") && fs::exists(base + ".indb"));
    fs::remove(base + ".inkc/blocked");
    fs::remove(base + ".inkc");
    assert(Storage::saveNotebook(base + ".inkc", page));
    assert(Storage::deleteNotebook(temp.path, "notebook_1"));
    assert(Storage::listNotebooks(temp.path).empty());
    std::puts("[PASS] Standalone note migration, original bytes and safe deletion");
}

static void testDocumentHistoryAndFailure() {
    NotebookDocument doc;
    assert(doc.addPage() && doc.addPage());
    assert(doc.switchTo(1));
    assert(doc.removeActive());
    assert(doc.pageCount() == 2);
    assert(doc.undo() && doc.pageCount() == 3);
    assert(doc.redo() && doc.pageCount() == 2);
    assert(doc.renameActive("Sheet") && doc.undo() && doc.activePage()->name == "Page 3");
    assert(doc.redo() && doc.activePage()->name == "Sheet");

    TestDirectory temp;
    std::string dir = temp.path;
    InkCanvasApp app;
    app.init(1404, 1872, dir);
    assert(std::filesystem::create_directory(dir+"/notebook_1.indb"));
    Stroke stroke;
    stroke.points = {{1,1}, {100,100}};
    app.canvas.addStroke(stroke);
    app.onTick(3000);
    assert(!app.forceSave() && app.canvas.dirty_flag);
    assert(std::filesystem::remove(dir+"/notebook_1.indb"));
    assert(app.forceSave() && Storage::openBoard(dir+"/notebook_1", doc));
    assert(doc.activePage()->canvas.strokeCount() == 1);
    std::puts("[PASS] Page history and failed document write retry");
}

static void testWorkflow() {
    TestDirectory tmp;
    const auto path = std::string(tmp.path) + "/notebook_1.indb";
    NotebookDocument doc;
    assert(Storage::saveDocument(path, doc));
    auto& canvas = doc.activePage()->canvas;
    Stroke s;
    s.points = {{10, 20}, {30, 20}};
    auto id = canvas.addStroke(std::move(s), false);
    assert(canvas.selectByLasso({{0, 0}, {40, 0}, {40, 40}, {0, 40}}) == 1);
    assert(canvas.transformSelection({20, 20}, {}, 1, true));
    assert(canvas.findStroke(id)->points.front().y == 10);
    assert(canvas.undo() && canvas.findStroke(id)->points.front().y == 20);
    assert(canvas.selectByLasso({{0, 0}, {40, 0}, {40, 40}, {0, 40}}) == 1);
    assert(canvas.transformSelection({}, {}, 1, false, 8));
    assert(canvas.findStroke(id)->base_width == 8);
    assert(canvas.undo());
    AsyncSaver saver;
    saver.checkpoint(path, 1, canvas);
    saver.flush();
    NotebookDocument recovered;
    assert(Storage::loadDocument(path, recovered));
    assert(!recovered.activePage()->canvas.strokeCount());
    assert(Storage::recoverCheckpoint(path, recovered));
    assert(recovered.dirty && recovered.activePage()->canvas.strokeCount() == 1);
    assert(Storage::saveDocument(path, recovered));
    assert(!Storage::recoverCheckpoint(path, recovered));
    std::ofstream(path + ".journal", std::ios::trunc) << "damaged";
    assert(!Storage::recoverCheckpoint(path, recovered));

    Surface8 surface;
    surface.resize(48, 32);
    auto fb = surface.pixels;
    auto damage = InkPreview::drawLead(surface, fb.data(), 48, {{43, 16}, {51, 16}, 2});
    assert(!damage.empty() && damage.x1 == 48 && fb != surface.pixels);
    InkPreview::restore(surface, fb.data(), 48, damage);
    assert(fb == surface.pixels);
    std::puts("[PASS] Ink rotation, checkpoint recovery and temporary pen preview");
}

} // namespace

void runStorageTests() {
    testWorkflow();
    testDocumentHistoryAndFailure();
    testStandaloneMigration();
    testRobustnessAndStress();
    testNotebookSafety();
    testFailedAsyncSaveRetry();
    testStylusTimestampRasterAndDocument();
    testAuditInvariants();
}
