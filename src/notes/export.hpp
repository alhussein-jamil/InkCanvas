#pragma once

#include "storage.hpp"

namespace inkcanvas {

// A grayscale page is a single PDF image. Stream pages independently so
// peak raster memory is independent of the requested range.
inline bool exportPDF(const std::string& path, const std::string& source, size_t first,
                      size_t last, const std::atomic<bool>& cancel) {
    if (!first || last < first || last > 512) return false;
    Storage::AtomicFile out(path);
    std::vector<size_t> offsets{0};
    size_t pos = 0;
    auto write = [&](std::string_view bytes) {
        pos += bytes.size();
        return out.write(bytes);
    };
    using std::to_string;
    auto object = [&](const std::string& body) {
        offsets.push_back(pos);
        return write(to_string(offsets.size()-1) + " 0 obj\n" + body);
    };
    size_t count = last-first+1;
    std::string kids;
    for (size_t i = 0; i < count; ++i) kids += to_string(3+i*3) + " 0 R ";
    if (!write("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n") ||
        !object("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n") ||
        !object("<< /Type /Pages /Count " + to_string(count) + " /Kids [" + kids + "] >>\nendobj\n"))
        return false;
    size_t active;
    Surface8 image;
    image.resize(1020, 1360);
    if (!Storage::readPages(source, active, [&](size_t i, uint32_t, const auto&, std::string_view bytes) {
        if (cancel) return false;
        if (i+1 < first || i+1 > last) return true;
        Canvas page;
        if (!Storage::parseNotebook(bytes, page, true)) return false;
        Storage::renderFitted(page, image);
        size_t id = offsets.size();
        std::string commands = "q 540 0 0 720 0 0 cm /Ink Do Q\n";
        return object("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 540 720] "
                      "/Resources << /XObject << /Ink " + to_string(id+2) +
                      " 0 R >> >> /Contents " + to_string(id+1) + " 0 R >>\nendobj\n") &&
               object("<< /Length " + to_string(commands.size()) + " >>\nstream\n" + commands +
                      "endstream\nendobj\n") &&
               object("<< /Type /XObject /Subtype /Image /ColorSpace /DeviceGray /BitsPerComponent 8 "
                      "/Width 1020 /Height 1360 /Length " + to_string(image.pixels.size()) + " >>\nstream\n") &&
               write({reinterpret_cast<const char*>(image.pixels.data()), image.pixels.size()}) &&
               write("\nendstream\nendobj\n");
    }) || offsets.size() != 3+count*3) return false;
    size_t xref = pos;
    if (!write("xref\n0 " + to_string(offsets.size()) + "\n0000000000 65535 f \n")) return false;
    for (size_t i = 1; i < offsets.size(); ++i) {
        char line[40];
        std::snprintf(line, sizeof(line), "%010zu 00000 n \n", offsets[i]);
        if (!write(line)) return false;
    }
    return write("trailer\n<< /Size " + to_string(offsets.size()) +
                 " /Root 1 0 R >>\nstartxref\n" + to_string(xref) + "\n%%EOF\n") &&
           !cancel && out.commit();
}

inline bool copyNotebook(const std::string& source, const std::string& path, const std::atomic<bool>& cancel) {
    std::ifstream input(source, std::ios::binary);
    Storage::AtomicFile out(path);
    std::array<char, 32768> chunk;
    while (input) {
        input.read(chunk.data(), chunk.size());
        if (cancel || !out.write(chunk.data(), input.gcount())) return false;
    }
    return input.eof() && !input.bad() && !cancel && out.commit();
}

// A modal file operation owns its input until the UI takes the result.
class FileJob {
    std::thread worker;
    std::atomic<bool> done{false}, cancel{false};
public:
    bool ok = false;
    std::shared_ptr<const Surface8> image;
    ~FileJob() {
        cancel = true;
        if (worker.joinable()) worker.join();
    }
    void requestCancel() { cancel = true; }
    bool cancelled() const { return cancel; }
    bool ready() const { return done; }
    template<class Work>
    void start(Work work, bool background) {
        cancel = false;
        done = false;
        image.reset();
        auto run = [this, work = std::move(work)]() mutable {
            ok = work(cancel);
            done = true;
        };
        if (background) worker = std::thread(std::move(run));
        else run();
    }
    void finish() {
        if (worker.joinable()) worker.join();
        done = false;
    }
};

} // namespace inkcanvas
