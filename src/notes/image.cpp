#include <cstddef>
#include "objects.hpp"
#include <cstdlib>
#include <filesystem>

// Cap decoder memory separately from note size. Only the image you pick is decoded.
namespace {
struct alignas(std::max_align_t) Block { size_t bytes; };
thread_local size_t inUse = 0;
void* resizeBlock(void* ptr, size_t bytes) {
    auto old = ptr ? static_cast<Block*>(ptr) - 1 : nullptr;
    size_t other = inUse - (old ? old->bytes : 0);
    if (bytes > 64*1024*1024 - other) return nullptr;
    auto b = static_cast<Block*>(std::realloc(old, bytes + sizeof(Block)));
    if (!b) return nullptr;
    b->bytes = bytes;
    inUse = other + bytes;
    return b + 1;
}
void releaseBlock(void* ptr) {
    if (!ptr) return;
    auto b = static_cast<Block*>(ptr) - 1;
    inUse -= b->bytes;
    std::free(b);
}
} // namespace
#define STBI_MALLOC(n) resizeBlock(nullptr, n)
#define STBI_REALLOC(p,n) resizeBlock(p,n)
#define STBI_FREE(p) releaseBlock(p)
#define STBI_MAX_DIMENSIONS 8192
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STB_IMAGE_IMPLEMENTATION
#include "../../third_party/stb/stb_image.h"

namespace inkcanvas {
std::shared_ptr<const Surface8> importImage(const std::string& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || std::filesystem::file_size(path, ec) > 24*1024*1024)
        return {};
    int w, h, channels;
    if (!stbi_info(path.c_str(), &w, &h, &channels) || w <= 0 || h <= 0 || int64_t(w)*h > 16000000)
        return {};
    int stride = channels == 2 || channels == 4 ? 2 : 1;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> src(
        stbi_load(path.c_str(), &w, &h, &channels, stride), stbi_image_free);
    if (!src || w <= 0 || h <= 0) return {};
    // Map each output pixel to its exact source area. A 1793-pixel scan
    // should lose one column when fitted, not half its resolution.
    const int extent = std::max({w, h, 1792});
    const int ow = std::max(1, (w * 1792 + extent / 2) / extent);
    const int oh = std::max(1, (h * 1792 + extent / 2) / extent);
    auto out = std::make_shared<Surface8>();
    out->resize(ow, oh);
    auto gray = [&](int i) {
        auto p = src.get() + i * stride;
        return stride == 1 ? int(p[0]) : 255 - ((255-p[0])*p[1]+127)/255;
    };
    if (ow == w && oh == h) {
        for (int i = 0; i < w*h; ++i) out->pixels[i] = gray(i);
        return out;
    }
    const int64_t area = int64_t(w) * h;
    for (int y = 0; y < oh; ++y) {
        int top = y*h, bottom = top+h;
        for (int x = 0; x < ow; ++x) {
            int left = x*w, right = left+w;
            int64_t sum = 0;
            for (int j = top/oh; j*oh < bottom; ++j) {
                int dy = std::min(bottom, (j+1)*oh) - std::max(top, j*oh);
                for (int i = left/ow; i*ow < right; ++i) {
                    int dx = std::min(right, (i+1)*ow) - std::max(left, i*ow);
                    sum += int64_t(gray(j*w+i)) * dx * dy;
                }
            }
            out->pixels[y*ow+x] = (sum + area/2) / area;
        }
    }
    return out;
}
} // namespace inkcanvas
