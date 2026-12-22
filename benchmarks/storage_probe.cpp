#include "notes/notes_workspace.hpp"
#include <cstdlib>
#include <chrono>
#include <cstdio>
using namespace inkcanvas;
using Clock = std::chrono::steady_clock;

// Alternate a cold rebuild and the production cache on the same edits.
static bool compareSaves(NotebookDocument& doc, const std::string& path,
                         Storage::InactivePages& cache) {
    std::vector<double> capture[2], total[2];
    for (int i = 0; i < 10; ++i) {
        Stroke dot;
        dot.points.push_back({float(110 + i), 110});
        doc.activePage()->canvas.addStroke(std::move(dot), false);
        for (int step = 0; step < 2; ++step) {
            const int reuse = (step + i) % 2;
            Storage::DocumentSnapshot full;
            Storage::DocumentSnapshot changed;
            auto start = Clock::now();
            if (reuse) changed = cache.capture(doc);
            else full = Storage::snapshotDocument(doc);
            auto captured = Clock::now();
            if (!Storage::writeDocument(path + (reuse ? ".reuse" : ".full"),
                                        reuse ? changed : full)) return false;
            auto end = Clock::now();
            capture[reuse].push_back(std::chrono::duration<double, std::milli>(captured-start).count());
            total[reuse].push_back(std::chrono::duration<double, std::milli>(end-start).count());
        }
        std::string a, b;
        if (!Storage::readFile(path + ".full", a, Storage::kMaxFileBytes) ||
            !Storage::readFile(path + ".reuse", b, Storage::kMaxFileBytes) ||
            a != b) return false;
    }
    auto median = [](auto& v) {
        std::sort(v.begin(), v.end());
        return (v[4] + v[5]) * 0.5;
    };
    for (int i = 0; i < 2; ++i)
        std::printf("%s capture %.3f ms through commit %.3f ms\n",
                    i ? "reuse" : "full", median(capture[i]), median(total[i]));
    return true;
}

int main(int argc, char** argv) {
    const bool compare = argc == 2 && std::string_view(argv[1]) == "--compare";
    if (argc != 1 && !compare) return 1;
    std::string pattern = (std::filesystem::temp_directory_path() / "inkcanvas-audit-XXXXXX").string();
    char* dir = mkdtemp(pattern.data());
    if (!dir) return 1;
    struct Cleanup {
        const char* path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    } cleanup{dir};
    const std::string path = std::string(dir) + "/sample.indb";
    NotebookDocument doc;
    for (int p = 1; p <= 32; ++p) {
        if (p > 1) doc.addPage();
        for (int i = 0; i < 1200; ++i) {
            Stroke line;
            float x = i * 31 % 1320, y = i * 53 % 1820;
            for (int j = 0; j < 42; ++j)
                line.points.push_back({x + j*1.6f, y + 8*std::sin(j*0.25f)});
            doc.activePage()->canvas.addStroke(std::move(line), false);
        }
        if (p != 1 && p != 8 && p != 32) continue;
        auto base = Storage::snapshotDocument(doc);
        if (!Storage::writeDocument(path, base)) return 1;
        Stroke dot;
        dot.points.push_back({100,100});
        doc.activePage()->canvas.addStroke(std::move(dot), false);
        bool checkpoint = Storage::writeCheckpoint(
            path, {doc.activePage()->id, {}, Storage::snapshot(doc.activePage()->canvas)});
        if (!checkpoint) return 1;
        {
            NotebookDocument reopened;
            if (!Storage::loadDocument(path, reopened, true) || !Storage::recoverCheckpoint(path, reopened) ||
                reopened.activePage()->canvas.strokeCount() != 1201) return 1;
            if (p > 1) {
                if (!reopened.pages.front().encoded || !Storage::saveDocument(path+".packed", reopened) ||
                    !Storage::unpack(reopened.pages.front()) || reopened.pages.front().canvas.strokeCount() != 1201)
                    return 1;
                NotebookDocument check;
                if (!Storage::loadDocument(path+".packed", check) ||
                    check.pages.front().canvas.strokeCount() != 1201 || check.activePage()->canvas.strokeCount() != 1201)
                    return 1;
            }
        }
        std::vector<double> times, single;
        size_t bytes = 0;
        for (int i = 0; i < 11; ++i) {
            auto start = Clock::now();
            auto snapshot = Storage::snapshotDocument(doc);
            auto end = Clock::now();
            times.push_back(std::chrono::duration<double, std::milli>(end-start).count());
            start = Clock::now();
            auto active = Storage::snapshot(doc.activePage()->canvas);
            end = Clock::now();
            single.push_back(std::chrono::duration<double, std::milli>(end-start).count());
            if (active.head != snapshot.pages.back().note->head) return 1;
            bytes = 0;
            for (auto& page : snapshot.pages) {
                if (!page.note->valid || page.note->head.empty()) return 1;
                bytes += page.note->head.size();
            }
        }
        std::sort(single.begin(), single.end());
        std::printf("checkpoint %d, active %.2f ms, ", checkpoint, single[5]);
        std::sort(times.begin(), times.end());
        std::printf("%d pages, %zu bytes, median %.2f ms\n", p, bytes, times[5]);
        if (compare && p == 32) {
            Storage::InactivePages cache;
            cache.capture(doc);
            if (!compareSaves(doc, path, cache)) return 1;
        }
    }

    const std::string library = std::string(dir) + "/library";
    if (!std::filesystem::create_directory(library) ||
        !(std::ofstream(library + "/welcomed") << "1")) return 1;
    for (bool titled : {false, true}) {
        for (int i = 0; i < 1000; ++i) {
            auto id = library + "/notebook_" + std::to_string(i);
            if (titled) {
                if (!(std::ofstream(id + ".title") << "Lecture " << i)) return 1;
            } else if (!std::ofstream(id + ".indb")) return 1;
        }
        std::vector<double> times;
        for (int i = 0; i < 9; ++i) {
            NotesWorkspace app(true);
            auto start = Clock::now();
            app.init(1404, 1872, library);
            times.push_back(std::chrono::duration<double, std::milli>(Clock::now()-start).count());
            if (app.ui.notes.size() != 1000) return 1;
        }
        std::sort(times.begin(), times.end());
        std::printf("Home, %s titles, median %.2f ms\n", titled ? "custom" : "default", times[4]);
    }
}
