#pragma once

#include "app/shell.hpp"
#include "notes/notes_workspace.hpp"
#include "platform/ink_preview.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

struct TestDirectory {
    char path[32] = "/tmp/inkcanvas-test-XXXXXX";

    TestDirectory() {
        if (!mkdtemp(path)) {
            std::perror("mkdtemp");
            std::abort();
        }
    }

    ~TestDirectory() { std::filesystem::remove_all(path); }
};

inline inkcanvas::Canvas loadSavedCanvas(const std::string& dir) {
    inkcanvas::NotebookDocument document;
    assert(inkcanvas::Storage::loadDocument(dir + "/notebook_1.indb", document));
    return std::move(document.activePage()->canvas);
}

inline const char* dashboardPreviewDir() {
    return std::getenv("INK_DASHBOARD_PREVIEWS");
}

inline void saveDashboardPreview(const char* name, const inkcanvas::Surface8& surface) {
    if (const char* folder = dashboardPreviewDir()) {
        assert(inkcanvas::Storage::exportPNG(std::string(folder) + "/" + name + ".png", surface));
    }
}

inline inkcanvas::PointerSample makeFingerSample(int slot, float x, float y, int64_t ts) {
    return {slot, true, x, y, 0, 0, 0, inkcanvas::InputDevKind::Capacitive, 0, ts};
}

inline inkcanvas::PointerSample makePenSample(float x, float y, int pressure, int64_t ts) {
    return {0, true, x, y, pressure, 0, 0, inkcanvas::InputDevKind::Digitizer, inkcanvas::kToolPen, ts};
}

void runDisplayPresenterTests();
void runCanvasTests();
void runStorageTests();
void runWorkspaceHomeTests();
void runWorkspaceEditingTests();
void runInputGestureTests();
