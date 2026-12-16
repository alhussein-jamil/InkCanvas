#pragma once

#include "canvas.hpp"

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
        writePod(kVersion);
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

        out.flush();
        if (!out.good()) return false;
        out.close();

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
        if (!readPod(version) || version != kVersion) return false;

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
        std::ofstream out(path, std::ios::trunc);
        if (!out) return false;

        out << std::fixed << std::setprecision(1);
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
            << bb.x0 << " " << bb.y0 << " " << bb.width() << " " << bb.height()
            << "\" width=\"" << bb.width() << "\" height=\"" << bb.height() << "\">\n";
        out << "<rect x=\"" << bb.x0 << "\" y=\"" << bb.y0 << "\" width=\""
            << bb.width() << "\" height=\"" << bb.height() << "\" fill=\"#ffffff\"/>\n";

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
        return out.good();
    }

    // Zero-dependency 8-bit grayscale PNG exporter (stored DEFLATE blocks + CRC32 + Adler32)
    static bool exportPNG(const std::string& path, const Surface8& surf) {
        if (surf.width <= 0 || surf.height <= 0 || surf.pixels.empty()) return false;
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;

        static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        out.write(reinterpret_cast<const char*>(kSig), 8);

        auto writeBE32 = [](std::vector<uint8_t>& buf, uint32_t v) {
            buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
        };

        auto crc32 = [](const uint8_t* data, size_t len) -> uint32_t {
            uint32_t c = 0xFFFFFFFFu;
            for (size_t i = 0; i < len; ++i) {
                c ^= data[i];
                for (int k = 0; k < 8; ++k) {
                    c = (c >> 1) ^ (0xEDB88320u & (-(c & 1u)));
                }
            }
            return ~c;
        };

        auto writeChunk = [&](const char type[4], const std::vector<uint8_t>& data) {
            std::vector<uint8_t> hdr;
            writeBE32(hdr, static_cast<uint32_t>(data.size()));
            out.write(reinterpret_cast<const char*>(hdr.data()), 4);
            out.write(type, 4);
            if (!data.empty()) {
                out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            }
            std::vector<uint8_t> crc_buf(4 + data.size());
            std::memcpy(crc_buf.data(), type, 4);
            if (!data.empty()) std::memcpy(crc_buf.data() + 4, data.data(), data.size());
            uint32_t crc = crc32(crc_buf.data(), crc_buf.size());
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
        idat.reserve(raw.size() + 64);
        idat.push_back(0x78); // CMF
        idat.push_back(0x01); // FLG (no dict, fastest)

        uint32_t adler_a = 1, adler_b = 0;
        for (uint8_t b : raw) {
            adler_a = (adler_a + b) % 65521u;
            adler_b = (adler_b + adler_a) % 65521u;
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
        std::vector<std::string> res;
        std::error_code ec;
        if (!fs::exists(dir, ec)) return res;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == ".inkc") {
                res.push_back(entry.path().stem().string());
            }
        }
        std::sort(res.begin(), res.end());
        return res;
    }
};

} // namespace inkcanvas
