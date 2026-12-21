#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__x86_64__)
#include <tmmintrin.h>
#endif

namespace inkcanvas {

// Nearest-neighbor enlargement reads at most 16 adjacent source bytes
// for every 16 outputs. Build the indices once and reuse them on each row.
class RowSampler {
    struct Block {
        int start;
        uint8_t indices[16];
    };
    std::vector<Block> blocks;
    std::vector<int> tail;

#if defined(__x86_64__)
    __attribute__((target("ssse3")))
    void shuffle(uint8_t* dst, const uint8_t* src) const {
        for (const auto& block : blocks) {
            auto pixels = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + block.start));
            auto indices = _mm_loadu_si128(reinterpret_cast<const __m128i*>(block.indices));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), _mm_shuffle_epi8(pixels, indices));
            dst += 16;
        }
    }
#endif

public:
    template<class Index>
    void prepare(int count, int width, Index index) {
        blocks.clear();
        tail.clear();
        int i = 0;
#if defined(__ARM_NEON) || defined(__x86_64__)
        bool vectorize = width >= 16;
#if defined(__x86_64__)
        vectorize = vectorize && __builtin_cpu_supports("ssse3");
#endif
        if (vectorize) {
            blocks.reserve(count / 16);
            for (; i + 16 <= count; i += 16) {
                int start = std::min(index(i), width - 16);
                if (index(i + 15) - start >= 16) break;
                auto& block = blocks.emplace_back();
                block.start = start;
                for (int j = 0; j < 16; ++j) block.indices[j] = uint8_t(index(i+j) - start);
            }
        }
#endif
        for (; i < count; ++i) tail.push_back(index(i));
    }

    void draw(uint8_t* dst, const uint8_t* src) const {
#if defined(__ARM_NEON)
        for (const auto& block : blocks) {
            uint8x8x2_t pixels{{vld1_u8(src + block.start), vld1_u8(src + block.start + 8)}};
            vst1_u8(dst, vtbl2_u8(pixels, vld1_u8(block.indices)));
            vst1_u8(dst + 8, vtbl2_u8(pixels, vld1_u8(block.indices + 8)));
            dst += 16;
        }
#elif defined(__x86_64__)
        if (!blocks.empty()) {
            shuffle(dst, src);
            dst += blocks.size() * 16;
        }
#endif
        for (int x : tail) *dst++ = src[x];
    }
};

} // namespace inkcanvas
