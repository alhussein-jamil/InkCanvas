#pragma once

#include "../gfx/geometry.hpp"
#include "../gfx/surface.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace inkcanvas {

// Power-of-two upper bounds keep event collection allocation-free.
struct Timings {
    std::array<uint32_t, 32> counts{};
    uint64_t samples = 0;

    void add(uint64_t us) {
        ++counts[std::min<size_t>(31, std::bit_width(us ? us - 1 : 0))];
        ++samples;
    }

    unsigned percentile(unsigned pct) const {
        uint64_t seen = 0;
        for (size_t i = 0; i < counts.size(); ++i)
            if ((seen += counts[i]) * 100 >= samples * pct) return 1u << i;
        return 0;
    }

    void report(const char* name) {
        if (!samples) return;
        std::fprintf(stderr, "InkCanvas: %s n=%llu upper_us p50=%u p95=%u p99=%u\n",
                     name, static_cast<unsigned long long>(samples),
                     percentile(50), percentile(95), percentile(99));
        *this = {};
    }
};

// Log pen-down timings on hide or exit so a stroke never waits on disk I/O.
struct PenDownStats {
    unsigned count = 0;
    int64_t sumUs = 0;
    int64_t maxUs = 0;
    unsigned hardwareCount = 0;
    int64_t hardwareSumUs = 0;
    int64_t hardwareMaxUs = 0;
    Timings firstInk;

    void add(int64_t us, int64_t hardwareUs = 0) {
        ++count;
        firstInk.add(static_cast<uint64_t>(std::max<int64_t>(0, us)));
        sumUs += us;
        maxUs = std::max(maxUs, us);
        if (hardwareUs > 0) {
            ++hardwareCount;
            hardwareSumUs += hardwareUs;
            hardwareMaxUs = std::max(hardwareMaxUs, hardwareUs);
        }
    }

    void report() {
        if (!count) return;
        std::fprintf(stderr, "InkCanvas: pen-down to screen update n=%u avg=%lld us max=%lld us\n",
                     count, static_cast<long long>(sumUs / count), static_cast<long long>(maxUs));
        if (hardwareCount) {
            std::fprintf(stderr,
                         "InkCanvas: hardware timestamps on pen-down n=%u reported_us_sum=%lld reported_us_max=%lld\n",
                         hardwareCount, static_cast<long long>(hardwareSumUs),
                         static_cast<long long>(hardwareMaxUs));
        } else {
            std::fprintf(stderr, "InkCanvas: hardware timestamps on pen-down unavailable (InkView timestamp=0)\n");
        }
        std::fflush(stderr);
        *this = {};
    }
};

class DisplayTrace {
    struct Entry {
        int64_t time = 0;
        RectI rect;
        const char* event = "";
        int kind = 0;
        bool contact = false;
    };

    std::array<Entry, 128> recent_{};
    size_t count_ = 0;
    bool enabled_ = false;

public:
    explicit DisplayTrace(bool enabled = std::getenv("INKCANVAS_DISPLAY_TRACE") != nullptr)
        : enabled_(enabled) {}

    bool enabled() const { return enabled_; }

    void record(int64_t timeUs, const char* event, RefreshKind kind, RectI rect, bool contact) {
        if (!enabled_) return;
        recent_[count_++ % recent_.size()] = {timeUs, rect, event, static_cast<int>(kind), contact};
    }

    void report() {
        const size_t begin = count_ - std::min(count_, recent_.size());
        for (size_t i = begin; i < count_; ++i) {
            const auto& t = recent_[i % recent_.size()];
            std::fprintf(stderr, "InkCanvas display %lld %s kind=%d contact=%d rect=%d,%d,%d,%d\n",
                         static_cast<long long>(t.time), t.event, t.kind, static_cast<int>(t.contact),
                         t.rect.x0, t.rect.y0, t.rect.x1, t.rect.y1);
        }
        count_ = 0;
    }
};

struct FrameTelemetry {
    Timings eventAge;
    Timings inputTime;
    Timings frameTime;
    Timings retryTime;
    Timings queuedViewDelay;
    PenDownStats penDown;
    DisplayTrace trace;
};

} // namespace inkcanvas
