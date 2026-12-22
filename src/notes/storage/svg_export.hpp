#pragma once

#include "../canvas.hpp"
#include "atomic_io.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

namespace inkcanvas::storage_detail {

// Write an 8-bit grayscale PNG with no encoder dependency.
inline bool writePNG(std::ostream& out, const Surface8& surf) {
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

    // Each scanline starts with filter byte 0 (unfiltered).
    size_t row_bytes = static_cast<size_t>(surf.width) + 1;
    std::vector<uint8_t> raw(row_bytes * static_cast<size_t>(surf.height));
    for (int y = 0; y < surf.height; ++y) {
        uint8_t* dst = raw.data() + static_cast<size_t>(y) * row_bytes;
        dst[0] = 0;
        std::memcpy(dst + 1, surf.pixels.data() + static_cast<size_t>(y) * surf.width,
                    static_cast<size_t>(surf.width));
    }

    // Wrap in zlib with uncompressed DEFLATE blocks of at most 65,535 bytes.
    std::vector<uint8_t> idat;
    idat.reserve(raw.size() + 6 + 5*((raw.size()+65534)/65535));
    idat.push_back(0x78); // CMF
    idat.push_back(0x01); // FLG (no dict, fastest)

    uint64_t adler_a = 1, adler_b = 0;
    // Reduce between blocks to stay within 32 bits.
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
    writeBE32(idat, (static_cast<uint32_t>(adler_b & 65535u) << 16) |
                   static_cast<uint32_t>(adler_a & 65535u));
    writeChunk("IDAT", idat);
    writeChunk("IEND", {});
    return out.good();
}

inline bool exportPNG(const std::string& path, const Surface8& surf) {
    if (surf.width <= 0 || surf.height <= 0 || surf.pixels.empty()) return false;
    std::ostringstream out;
    if (!writePNG(out, surf)) return false;
    AtomicFile file(path);
    return file.write(out.view()) && file.commit();
}

// The SVG covers all content, including ink outside the current view.
inline bool exportSVG(const std::string& path, const Canvas& canvas) {
    RectF bb = canvas.contentBounds();
    if (bb.empty()) {
        bb = {0, 0, 1000, 1000};
    } else {
        bb.x0 -= 32.0f; bb.y0 -= 32.0f;
        bb.x1 += 32.0f; bb.y1 += 32.0f;
    }
    std::ostringstream out;
    out << std::fixed << std::setprecision(1);
    out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
        << bb.x0 << " " << bb.y0 << " " << bb.width() << " " << bb.height()
        << "\" width=\"" << bb.width() << "\" height=\"" << bb.height() << "\">\n";
    out << "<rect x=\"" << bb.x0 << "\" y=\"" << bb.y0 << "\" width=\""
        << bb.width() << "\" height=\"" << bb.height() << "\" fill=\"#ffffff\"/>\n";

    for (const auto& item : canvas.items) {
        if (!canvas.layerVisible(item.layer_id)) continue;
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

    for (const Stroke* s : canvas.visibleInk()) {
        const bool is_hl = s->tool == ToolType::Highlighter;
        int g = is_hl ? 195 : static_cast<int>(s->gray);
        float w = is_hl ? (s->base_width * 4.5f) : s->base_width;
        out << "<path fill=\"none\" stroke=\"rgb(" << g << "," << g << "," << g << ")\" "
            << "stroke-width=\"" << w << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\"";
        out << " d=\"M " << s->points[0].x << " " << s->points[0].y;
        for (size_t i = 1; i < s->points.size(); ++i) {
            out << " L " << s->points[i].x << " " << s->points[i].y;
        }
        if (s->points.size() == 1) {
            out << " L " << (s->points[0].x + 0.1f) << " " << s->points[0].y;
        }
        out << "\"/>\n";
    }
    out << "</svg>\n";
    if (!out.good()) return false;
    AtomicFile file(path);
    return file.write(out.view()) && file.commit();
}

} // namespace inkcanvas::storage_detail
