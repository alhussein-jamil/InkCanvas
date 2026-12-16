#include <cstddef>
#include "objects.hpp"
#include <cstdlib>
#include <filesystem>

// Bound temporary decoder allocations independently of the stored note.
// InkCanvas decodes one image at a time, only on an explicit selection.
namespace {
struct alignas(std::max_align_t) Block { size_t bytes; };
size_t inUse = 0;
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
    // Average blocks before shrinking to keep fine lines in diagrams visible.
    int n = (std::max(w,h) + 1791) / 1792;
    auto out = std::make_shared<Surface8>();
    out->resize((w+n-1)/n, (h+n-1)/n);
    for (int y = 0; y < h; y += n)
        for (int x = 0; x < w; x += n) {
            int sum = 0, count = 0;
            for (int j = y; j < std::min(y+n,h); ++j)
                for (int i = x; i < std::min(x+n,w); ++i) {
                    auto p = src.get() + (j*w+i)*stride;
                    sum += stride == 1 ? p[0] : 255 - ((255-p[0])*p[1]+127)/255;
                    ++count;
                }
            out->pixels[(y/n)*out->width + x/n] = (sum + count/2) / count;
        }
    return out;
}
} // namespace inkcanvas
