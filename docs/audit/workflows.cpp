// Verify behavior on disposable notebooks. Timing values are informational.
#include "notes/notes_workspace.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <source_location>
#include <string>
#include <vector>

using namespace inkcanvas;
using C = Controls;
using Clock = std::chrono::steady_clock;

namespace {
struct TemporaryRoot {
    std::string path = (std::filesystem::temp_directory_path() / "ink-flow-XXXXXX").string();
    TemporaryRoot() {
        if (!mkdtemp(path.data())) std::exit(1);
    }
    ~TemporaryRoot() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void require(bool ok, std::source_location where = std::source_location::current()) {
    if (!ok) {
        std::fprintf(stderr, "%s:%u: workflow check failed in %s\n",
                     where.file_name(), where.line(), where.function_name());
        std::exit(1);
    }
}

struct Scratch {
    std::string path;
    Scratch() {
        // The root also cleans up on std::exit if replay fails.
        static TemporaryRoot root;
        static int next = 0;
        path = root.path + "/" + std::to_string(++next);
        require(std::filesystem::create_directory(path));
    }
};

Stroke line(int i = 0, uint32_t layer = 1) {
    Stroke s;
    s.layer_id = layer;
    for (int j = 0; j < 42; ++j)
        s.points.push_back({float(i*31%1320) + j*1.6f, float(i*53%1820) + 8*std::sin(j*.25f)});
    return s;
}

struct Session {
    NotesWorkspace app{true};
    int64_t time = 0;
    explicit Session(const std::string& dir) {
        app.init(1404, 1872, dir);
        drain();
    }
    void drain() {
        while (!app.consumeRefresh().rect.empty()) {}
    }
    void touch(float x, float y) {
        time += 500;
        app.onPointerFrame({{0,true,x,y,1800,0,0,InputDevKind::Digitizer,kToolPen,time}},time);
        drain();
        app.onPointerFrame({}, time+40);
        drain();
    }
    void tap(int action) {
        for (auto target : app.ui.buttons) {
            if (target.action != action) continue;
            const auto r = target.rect;
            touch((r.x0+r.x1)*.5f, (r.y0+r.y1)*.5f);
            return;
        }
        std::fprintf(stderr, "Missing action %d\n", action);
        require(false);
    }
};

void observations() {
    Scratch dir;
    Session s(dir.path);
    s.tap(C::WelcomeDone);
    s.tap(C::New);
    auto& canvas = s.app.canvas;
    auto lockedId = canvas.addStroke(line());
    require(canvas.setLayerLocked(1, true));
    auto hidden = canvas.addLayer();
    auto hiddenId = canvas.addStroke(line(1, hidden));
    require(canvas.setLayerVisible(hidden, false));
    auto editable = canvas.addLayer();
    require(editable != 0);
    auto editableId = canvas.addStroke(line(2, editable));
    s.tap(art::Erase);
    if (s.app.ui.panel != C::Panel::Eraser) s.tap(art::Erase);
    s.tap(C::ClearCanvas);
    s.tap(C::ClearCanvas);
    require(s.app.forceSave());
    NotebookDocument persisted;
    require(Storage::loadDocument(dir.path+"/notebook_1.indb", persisted));
    std::printf("Locked and hidden strokes after Clear, save and reopen: %zu of 2\n",
                persisted.activePage()->canvas.strokeCount());
    const auto& saved = persisted.activePage()->canvas;
    require(saved.strokeCount() == 2 && saved.findStroke(lockedId) && saved.findStroke(hiddenId));
    require(canvas.undo() && canvas.strokeCount() == 3 && canvas.findStroke(editableId));
    std::printf("Strokes after same-session undo: %zu\n", canvas.strokeCount());

    Canvas layers;
    auto layer = layers.addLayer();
    layers.addStroke(line(1, layer));
    require(layers.setActiveLayer(1) && layers.undo());
    std::printf("Draw, select another layer, undo: %zu strokes, layer %u\n",
                layers.strokeCount(), layers.activeLayerId);

    require(layers.strokeCount() == 0 && layers.activeLayerId == 1);

    NotebookDocument book;
    require(book.addPage() && book.addPage() && book.switchTo(1) && book.removeActive());
    require(book.addPage());
    std::printf("Last two page names after replacing the middle page: %s / %s\n",
                book.pages[1].name.c_str(), book.pages[2].name.c_str());

    require(book.pages[1].name != book.pages[2].name);

    std::vector<std::string> folders;
    for (int i = 0; i < 1400; ++i) folders.push_back(std::string(44, 'a') + std::to_string(1000+i));
    bool ok = Storage::saveFolders(dir.path, folders);
    const auto restored = Storage::loadFolders(dir.path);
    require(ok && restored == folders);
    std::printf("Folder registry write: %d, reloaded: %zu of %zu\n", ok,
                restored.size(), folders.size());

    Scratch large;
    require(Storage::writeTextAtomic(large.path+"/welcomed", "1"));
    NotebookDocument note;
    note.activePage()->canvas.addStroke(line());
    require(Storage::saveDocument(large.path+"/notebook_1.indb", note));
    folders.clear();
    for (int i = 0; i < 701; ++i) folders.push_back("Folder " + std::to_string(1000+i));
    require(Storage::saveFolders(large.path, folders));
    for (int index : {499, 500, 700}) {
        Session many(large.path);
        auto& view = many.app.ui;
        view.folderPage = index/C::folderPageSize;
        many.app.rebuildFull();
        many.drain();
        many.tap(C::FolderCard + index % C::folderPageSize);
        require(view.currentFolder == folders[index] && view.panel == C::Panel::Menu);
        std::printf("Folder %d selected '%s', Home visible %d, strokes %zu\n",
                    index+1, view.currentFolder.c_str(), view.panel == C::Panel::Menu,
                    many.app.canvas.strokeCount());
    }

    for (int shade : {0, 5}) {
        Scratch sample;
        Session pen(sample.path);
        pen.tap(C::WelcomeDone);
        pen.tap(C::New);
        pen.tap(art::Pen);
        pen.tap(C::Shade0+shade);
        pen.tap(C::BrushHighlighter);
        for (const auto& target : pen.app.ui.buttons)
            require(target.action < C::Shade0 || target.action > C::Shade5);
        pen.touch(300,300);
        const auto& ink = pen.app.canvas;
        require(ink.strokeCount() == 1 && ink.findStroke(ink.strokeOrder().front())->gray == 195);
        std::printf("Pen shade before fixed highlighter: %d, recorded: %d\n", pen.app.ui.inkShade,
                    ink.findStroke(ink.strokeOrder().front())->gray);
    }
}

void timings(int lines) {
    Scratch dir;
    require(Storage::writeTextAtomic(dir.path+"/welcomed", "1"));
    const auto path = dir.path+"/notebook_1.indb";
    {
        NotebookDocument book;
        for (int i = 0; i < 8; ++i) {
            if (i) require(book.addPage() != nullptr);
            for (int j = 0; j < lines; ++j)
                require(book.activePage()->canvas.addStroke(line(j), false) != 0);
        }
        require(book.switchTo(0) && Storage::saveDocument(path, book));
    }
    std::map<std::string, std::vector<double>> results;
    for (int i = 0; i < 11; ++i) {
        Session s(dir.path);
        auto measure = [&](const char* name, int action) {
            auto start = Clock::now();
            s.tap(action);
            double ms = std::chrono::duration<double, std::milli>(Clock::now()-start).count();
            if (i) results[name].push_back(ms);
        };
        measure("open", C::Note);
        require(s.app.ui.pageNumber == 1);
        measure("show pages", C::DocumentOpen);
        measure("next", C::DocumentPageNext);
        require(s.app.ui.pageNumber == 2);
        measure("back", C::DocumentPagePrev);
        require(s.app.ui.pageNumber == 1);
        measure("home", art::Menu);
        require(s.app.ui.panel == C::Panel::Menu);
    }
    std::printf("8 pages x %d strokes, %ju bytes\n", lines, std::filesystem::file_size(path));
    for (auto& [name, times] : results) {
        std::sort(times.begin(), times.end());
        std::printf("%-12s median %7.3f ms  max %7.3f ms\n", name.c_str(),
                    (times[4]+times[5])/2, times.back());
    }
}
} // namespace

int main() {
    observations();
    timings(0);
    timings(1200);
}
