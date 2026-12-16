#pragma once

#include "canvas.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace inkcanvas {

// Binary persistence (.inkc) + SVG vector exporter + zero-dependency PNG exporter.
class Storage {
public:
    static constexpr uint32_t kMagic = 0x434B4E49u; // "INKC"
    static constexpr uint32_t kVersion = 1;

    // Atomic text write (temp + flush + rename) so power loss never truncates metadata on FAT32
    static bool writeTextAtomic(const std::string& path, const std::string& content) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
        std::string tmp = path + ".tmp";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
        out.close();
        fs::rename(tmp, path, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return false;
        }
        return true;
    }

    static bool saveNotebook(const std::string& path, const Canvas& canvas) {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path p(path);
        if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);

        std::string tmp_path = path + ".tmp";
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) return false;

        auto writePod = [&](const auto& v) {
            out.write(reinterpret_cast<const char*>(&v), sizeof(v));
        };

        writePod(kMagic);
        writePod(canvas.items.empty() ? kVersion : 2u);
        writePod(canvas.camera.x);
        writePod(canvas.camera.y);
        writePod(canvas.camera.zoom);
        uint8_t tpl = static_cast<uint8_t>(canvas.bg_template);
        writePod(tpl);

        // Bookmarks
        uint32_t bm_count = static_cast<uint32_t>(canvas.bookmarks.size());
        writePod(bm_count);
        for (const auto& bm : canvas.bookmarks) {
            uint32_t nlen = static_cast<uint32_t>(bm.name.size());
            writePod(nlen);
            if (nlen) out.write(bm.name.data(), nlen);
            writePod(bm.cam_x);
            writePod(bm.cam_y);
            writePod(bm.zoom);
        }

        // Strokes in draw order
        uint32_t scount = static_cast<uint32_t>(canvas.strokeOrder().size());
        writePod(scount);
        for (uint32_t id : canvas.strokeOrder()) {
            const Stroke* s = canvas.findStroke(id);
            if (!s) continue;
            writePod(s->id);
            uint8_t tool = static_cast<uint8_t>(s->tool);
            writePod(tool);
            writePod(s->gray);
            writePod(s->base_width);
            uint32_t pcount = static_cast<uint32_t>(s->points.size());
            writePod(pcount);
            if (pcount > 0) {
                out.write(reinterpret_cast<const char*>(s->points.data()),
                          static_cast<std::streamsize>(pcount * sizeof(StrokePoint)));
            }
        }

        // Preserve the original format for ink-only notes. Embedded pixels
        // keep imported references portable when their source is removed.
        if (!canvas.items.empty()) {
            writePod(uint32_t(canvas.items.size()));
            for (const auto& item : canvas.items) {
                writePod(item.origin.x);
                writePod(item.origin.y);
                writePod(item.scale);
                writePod(uint32_t(item.text.size()));
                if (!item.text.empty()) out.write(item.text.data(), item.text.size());
                else {
                    writePod(uint32_t(item.bitmap->width));
                    writePod(uint32_t(item.bitmap->height));
                    out.write(reinterpret_cast<const char*>(item.bitmap->pixels.data()), item.bitmap->pixels.size());
                }
            }
        }
        out.flush();
        if (!out.good()) return false;
        out.close();

        if (!out) return false;
        fs::rename(tmp_path, path, ec);
        return !ec;
    }

    static bool loadNotebook(const std::string& path, Canvas& canvas) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;

        auto readPod = [&](auto& v) -> bool {
            in.read(reinterpret_cast<char*>(&v), sizeof(v));
            return in.good();
        };

        uint32_t magic = 0, version = 0;
        if (!readPod(magic) || magic != kMagic) return false;
        if (!readPod(version) || (version != kVersion && version != 2)) return false;

        canvas.resetEmpty();
        if (!readPod(canvas.camera.x) || !readPod(canvas.camera.y) || !readPod(canvas.camera.zoom)) {
            return false;
        }
        canvas.camera.zoom = std::clamp(canvas.camera.zoom, Camera::kMinZoom, Camera::kMaxZoom);

        uint8_t tpl = 0;
        if (!readPod(tpl)) return false;
        canvas.bg_template = static_cast<TemplateType>(tpl);

        uint32_t bm_count = 0;
        if (!readPod(bm_count) || bm_count > 1024) return false;
        for (uint32_t i = 0; i < bm_count; ++i) {
            Bookmark bm;
            uint32_t nlen = 0;
            if (!readPod(nlen) || nlen > 512) return false;
            bm.name.resize(nlen);
            if (nlen) in.read(bm.name.data(), nlen);
            if (!readPod(bm.cam_x) || !readPod(bm.cam_y) || !readPod(bm.zoom)) return false;
            canvas.bookmarks.push_back(std::move(bm));
        }

        uint32_t scount = 0;
        if (!readPod(scount) || scount > 2000000) return false;
        for (uint32_t i = 0; i < scount; ++i) {
            Stroke s;
            uint8_t tool = 0;
            uint32_t pcount = 0;
            if (!readPod(s.id) || !readPod(tool) || !readPod(s.gray) ||
                !readPod(s.base_width) || !readPod(pcount) || pcount > 1000000) {
                return false;
            }
            s.tool = static_cast<ToolType>(tool);
            s.points.resize(pcount);
            if (pcount > 0) {
                in.read(reinterpret_cast<char*>(s.points.data()),
                        static_cast<std::streamsize>(pcount * sizeof(StrokePoint)));
                if (!in.good()) return false;
            }
            canvas.addStroke(std::move(s), false);
        }
        if (version == 2) {
            uint32_t count;
            if (!readPod(count) || count > Canvas::maxItems) return false;
            size_t pixels = 0;
            for (uint32_t i = 0; i < count; ++i) {
                BoardItem item;
                uint32_t bytes;
                if (!readPod(item.origin.x) || !readPod(item.origin.y) || !readPod(item.scale) ||
                    !readPod(bytes) || bytes > 512 || !(std::abs(item.origin.x) < 1e8f) ||
                    !(std::abs(item.origin.y) < 1e8f) || !(item.scale > 0 && item.scale <= 512)) return false;
                if (bytes) {
                    item.text.resize(bytes);
                    if (!in.read(item.text.data(), bytes)) return false;
                    item.bitmap = labelBitmap(item.text);
                    if (!item.bitmap) return false;
                    pixels += item.bitmap->pixels.size();
                } else {
                    uint32_t w, h;
                    if (!readPod(w) || !readPod(h) || !w || !h || w > 1792 || h > 1792) return false;
                    pixels += w*h;
                    if (pixels > Canvas::maxPixels) return false;
                    auto image = std::make_shared<Surface8>();
                    image->resize(w, h);
                    if (!in.read(reinterpret_cast<char*>(image->pixels.data()), w*h)) return false;
                    item.bitmap = image;
                }
                if (pixels > Canvas::maxPixels) return false;
                canvas.items.push_back(std::move(item));
            }
        }
        canvas.dirty_flag = false;
        return true;
    }

    // Export entire infinite canvas content as crisp scalable vector SVG
    static bool exportSVG(const std::string& path, const Canvas& canvas) {
        RectF bb = canvas.contentBounds();
        if (bb.empty()) {
            bb = {0, 0, 1000, 1000};
        } else {
            bb.x0 -= 32.0f; bb.y0 -= 32.0f;
            bb.x1 += 32.0f; bb.y1 += 32.0f;
        }
        namespace fs = std::filesystem;
        std::error_code ec;
        std::string tmp_path = path + ".tmp";
        std::ofstream out(tmp_path, std::ios::trunc);
        if (!out) return false;

        out << std::fixed << std::setprecision(1);
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
            << bb.x0 << " " << bb.y0 << " " << bb.width() << " " << bb.height()
            << "\" width=\"" << bb.width() << "\" height=\"" << bb.height() << "\">\n";
        out << "<rect x=\"" << bb.x0 << "\" y=\"" << bb.y0 << "\" width=\""
            << bb.width() << "\" height=\"" << bb.height() << "\" fill=\"#ffffff\"/>\n";

        for (const auto& item : canvas.items) {
            auto b = item.bounds();
            if (!item.text.empty()) {
                out << "<text xml:space=\"preserve\" x=\"" << b.x0 << "\" y=\"" << b.y0 + 26*item.scale
                    << "\" font-family=\"sans-serif\" font-weight=\"bold\" font-size=\"" << 28*item.scale
                    << "\" textLength=\"" << b.width() << "\" lengthAdjust=\"spacingAndGlyphs\">";
                for (char c : item.text) {
                    if (c == '&') out << "&amp;";
                    else if (c == '<') out << "&lt;";
                    else if (c == '>') out << "&gt;";
                    else out << c;
                }
                out << "</text>\n";
                continue;
            }
            std::ostringstream png;
            if (!writePNG(png, *item.bitmap)) return false;
            out << "<image x=\"" << b.x0 << "\" y=\"" << b.y0 << "\" width=\"" << b.width()
                << "\" height=\"" << b.height() << "\" href=\"data:image/png;base64,";
            static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            uint32_t bits = 0;
            int n = 0;
            for (unsigned char c : png.view()) {
                bits = (bits << 8) | c;
                n += 8;
                while (n >= 6) {
                    n -= 6;
                    out.put(alphabet[(bits >> n) & 63]);
                }
            }
            if (n) {
                out.put(alphabet[(bits << (6-n)) & 63]);
                out << (n == 2 ? "==" : "=");
            }
            out << "\"/>\n";
        }

        auto emitPass = [&](bool highlighters) {
            for (uint32_t id : canvas.strokeOrder()) {
                const Stroke* s = canvas.findStroke(id);
                if (!s || s->points.empty()) continue;
                bool is_hl = (s->tool == ToolType::Highlighter);
                if (is_hl != highlighters) continue;
                int g = is_hl ? 195 : static_cast<int>(s->gray);
                float w = is_hl ? (s->base_width * 4.5f) : s->base_width;
                out << "<path fill=\"none\" stroke=\"rgb(" << g << "," << g << "," << g << ")\" "
                    << "stroke-width=\"" << w << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\"";
                if (is_hl) out << " stroke-opacity=\"0.45\"";
                out << " d=\"M " << s->points[0].x << " " << s->points[0].y;
                for (size_t i = 1; i < s->points.size(); ++i) {
                    out << " L " << s->points[i].x << " " << s->points[i].y;
                }
                if (s->points.size() == 1) {
                    out << " L " << (s->points[0].x + 0.1f) << " " << s->points[0].y;
                }
                out << "\"/>\n";
            }
        };

        emitPass(true);
        emitPass(false);
        out << "</svg>\n";
        out.flush();
        if (!out.good()) {
            out.close();
            fs::remove(tmp_path, ec);
            return false;
        }
        out.close();
        fs::rename(tmp_path, path, ec);
        if (ec) {
            fs::remove(tmp_path, ec);
            return false;
        }
        return true;
    }

    // Zero-dependency 8-bit grayscale PNG exporter (atomic write via .tmp + rename)
    static bool exportPNG(const std::string& path, const Surface8& surf) {
        if (surf.width <= 0 || surf.height <= 0 || surf.pixels.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        std::string tmp_path = path + ".tmp";
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        bool ok = writePNG(out, surf);
        out.flush();
        ok = ok && out.good();
        out.close();
        if (!ok) {
            fs::remove(tmp_path, ec);
            return false;
        }
        fs::rename(tmp_path, path, ec);
        if (ec) {
            fs::remove(tmp_path, ec);
            return false;
        }
        return true;
    }

    static bool writePNG(std::ostream& out, const Surface8& surf) {
        static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        out.write(reinterpret_cast<const char*>(kSig), 8);

        auto writeBE32 = [](std::vector<uint8_t>& buf, uint32_t v) {
            buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
        };

        static constexpr auto table = [] {
            std::array<uint32_t,256> entries{};
            for (uint32_t i=0; i<entries.size(); ++i) {
                uint32_t v = i;
                for (int k=0; k<8; ++k)
                    v = (v >> 1) ^ (0xEDB88320u & (-(v & 1u)));
                entries[i] = v;
            }
            return entries;
        }();

        auto writeChunk = [&](const char type[4], const std::vector<uint8_t>& data) {
            std::vector<uint8_t> hdr;
            writeBE32(hdr, static_cast<uint32_t>(data.size()));
            out.write(reinterpret_cast<const char*>(hdr.data()), 4);
            out.write(type, 4);
            if (!data.empty()) {
                out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            }
            uint32_t crc = 0xffffffffu;
            auto update = [&](uint8_t b) { crc = (crc >> 8) ^ table[(crc ^ b) & 255]; };
            for (int i = 0; i < 4; ++i) update(type[i]);
            for (auto b : data) update(b);
            crc = ~crc;
            std::vector<uint8_t> cbytes;
            writeBE32(cbytes, crc);
            out.write(reinterpret_cast<const char*>(cbytes.data()), 4);
        };

        // IHDR: width, height, bit_depth=8, color_type=0 (grayscale)
        std::vector<uint8_t> ihdr;
        writeBE32(ihdr, static_cast<uint32_t>(surf.width));
        writeBE32(ihdr, static_cast<uint32_t>(surf.height));
        ihdr.push_back(8); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
        writeChunk("IHDR", ihdr);

        // Raw scanlines (filter=0 per row)
        size_t row_bytes = static_cast<size_t>(surf.width) + 1;
        std::vector<uint8_t> raw(row_bytes * static_cast<size_t>(surf.height));
        for (int y = 0; y < surf.height; ++y) {
            uint8_t* dst = raw.data() + static_cast<size_t>(y) * row_bytes;
            dst[0] = 0;
            std::memcpy(dst + 1, surf.pixels.data() + static_cast<size_t>(y) * surf.width,
                        static_cast<size_t>(surf.width));
        }

        // Zlib wrapper with uncompressed DEFLATE blocks (65535-byte max per block)
        std::vector<uint8_t> idat;
        idat.reserve(raw.size() + 6 + 5*((raw.size()+65534)/65535));
        idat.push_back(0x78); // CMF
        idat.push_back(0x01); // FLG (no dict, fastest)

        uint32_t adler_a = 1, adler_b = 0;
        // Reduce in blocks small enough to prevent 32-bit overflow.
        for (size_t i = 0; i < raw.size();) {
            size_t end = std::min(raw.size(), i + 5552);
            while (i < end) {
                adler_a += raw[i++];
                adler_b += adler_a;
            }
            adler_a %= 65521u;
            adler_b %= 65521u;
        }

        size_t offset = 0;
        while (offset < raw.size()) {
            size_t chunk = std::min<size_t>(65535, raw.size() - offset);
            bool last = (offset + chunk >= raw.size());
            idat.push_back(last ? 0x01 : 0x00);
            uint16_t len = static_cast<uint16_t>(chunk);
            uint16_t nlen = static_cast<uint16_t>(~len);
            idat.push_back(static_cast<uint8_t>(len & 0xFF));
            idat.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
            idat.push_back(static_cast<uint8_t>(nlen & 0xFF));
            idat.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
            idat.insert(idat.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                        raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
            offset += chunk;
        }
        writeBE32(idat, (adler_b << 16) | adler_a);
        writeChunk("IDAT", idat);
        writeChunk("IEND", {});
        return out.good();
    }

    static std::vector<std::string> listNotebooks(const std::string& dir) {
        namespace fs = std::filesystem;
        struct Entry {
            std::string id;
            fs::file_time_type mtime;
        };
        std::vector<Entry> entries;
        std::error_code ec;
        if (!fs::exists(dir, ec)) return {};
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == ".inkc") {
                std::error_code tec;
                auto mt = entry.last_write_time(tec);
                entries.push_back({entry.path().stem().string(), tec ? fs::file_time_type::min() : mt});
            }
        }
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.mtime != b.mtime) return a.mtime > b.mtime;
            return a.id > b.id;
        });
        std::vector<std::string> res;
        res.reserve(entries.size());
        for (auto& e : entries) res.push_back(std::move(e.id));
        return res;
    }

    static bool deleteNotebook(const std::string& dir, const std::string& id) {
        namespace fs = std::filesystem;
        std::error_code ec;
        bool removed = fs::remove(dir + "/" + id + ".inkc", ec);
        fs::remove(dir + "/" + id + ".title", ec);
        return removed;
    }
};

} // namespace inkcanvas
