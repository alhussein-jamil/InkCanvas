#pragma once

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <vector>

namespace inkcanvas {

// Device IDs from InkView 6.11 hwconfig.h.
enum class InputDevKind : uint8_t {
    Unknown = 0,
    Capacitive = 1, // TP_CAPACITIVE (fingers / palm / wrist)
    Digitizer = 2,  // TP_DIGITIZER (inductive / active stylus)
};

enum class PointerSource : uint8_t {
    Unknown = 0,
    InkViewMt = 1,
    InkViewExtra = 2,
    InkViewSinglePointer = 3,
    HostMock = 4,
};

enum class StylusToolClass : uint8_t {
    Unknown = 0,
    Pen = 1,
    Eraser = 2,
};

// Tool bits from input_dev_tool_e in InkView 6.11 hwconfig.h.
constexpr uint32_t kToolPen     = 0x00000001u;
constexpr uint32_t kToolRubber  = 0x00000002u;
constexpr uint32_t kBtnTouch    = 0x00010000u;
constexpr uint32_t kBtnStylus   = 0x00020000u;
constexpr uint32_t kBtnStylus2  = 0x00040000u;

struct PointerSample {
    int slot = 0;
    bool active = false;
    float x = 0.0f;
    float y = 0.0f;
    int pressure = 0;       // 0..4095
    int tilt_x = 0;
    int tilt_y = 0;
    InputDevKind dev = InputDevKind::Unknown;
    uint32_t tools = 0;
    int64_t time_ms = 0;
    int64_t hardware_time_us = 0; // InkView digitizer timestamp, if reported
    int64_t monotonic_time_us = 0;// App-normalized monotonic receive/event time
    PointerSource source = PointerSource::Unknown;
};

struct StylusClassifier {
    static bool explicitStylus(InputDevKind dev, uint32_t tools) {
        return dev == InputDevKind::Digitizer ||
               (tools & (kToolPen | kToolRubber | kBtnStylus | kBtnStylus2)) != 0;
    }

    static bool explicitStylus(const PointerSample& p) {
        return explicitStylus(p.dev, p.tools);
    }

    static bool isHardwareStylus(const PointerSample& p) {
        if (p.dev == InputDevKind::Capacitive) return false;
        return explicitStylus(p) || p.pressure > 0 || p.tilt_x != 0 || p.tilt_y != 0;
    }

    static bool isEraserOverride(const PointerSample& p) {
        return (p.tools & (kToolRubber | kBtnStylus | kBtnStylus2)) != 0;
    }

    static StylusToolClass classifyTool(const PointerSample& p) {
        if (isEraserOverride(p)) return StylusToolClass::Eraser;
        if (explicitStylus(p) || p.pressure > 0) return StylusToolClass::Pen;
        return StylusToolClass::Unknown;
    }
};

// InkView may return digitizer samples in sections outside the fixed multi-touch
// container. Partitioning them keeps those samples out of two-finger gesture
// bookkeeping while retaining one frame API for host and ARM builds.
struct PointerFramePartition {
    const PointerSample* stylus = nullptr;
    const PointerSample* extraDigitizer = nullptr;
    const PointerSample* firstFinger = nullptr;
    const PointerSample* secondFinger = nullptr;
    size_t touchCount = 0;
};

inline int64_t pointerMonotonicUs(const PointerSample& p, int64_t fallbackReceiveUs) {
    if (p.monotonic_time_us > 0) return p.monotonic_time_us;
    return p.time_ms > 0 ? std::min<int64_t>(INT64_MAX / 1000, p.time_ms) * 1000 : fallbackReceiveUs;
}

inline void normalizePointerFrame(std::vector<PointerSample>& frame, int64_t fallbackReceiveUs) {
    std::stable_sort(frame.begin(), frame.end(), [=](const PointerSample& a, const PointerSample& b) {
        int64_t ta = a.hardware_time_us > 0 ? a.hardware_time_us
                                           : pointerMonotonicUs(a, fallbackReceiveUs);
        int64_t tb = b.hardware_time_us > 0 ? b.hardware_time_us
                                           : pointerMonotonicUs(b, fallbackReceiveUs);
        return ta < tb;
    });
    int64_t previous = 0;
    for (auto& p : frame) {
        if (p.monotonic_time_us <= 0)
            p.monotonic_time_us = pointerMonotonicUs(p, fallbackReceiveUs);
        p.monotonic_time_us = std::max(p.monotonic_time_us, previous);
        if (previous > 0 && previous < INT64_MAX && p.monotonic_time_us == previous)
            p.monotonic_time_us = previous + 1;
        previous = p.monotonic_time_us;
    }
}

inline bool validContact(const PointerSample& p) {
    return p.active && std::abs(p.x) <= 262144 && std::abs(p.y) <= 262144;
}

inline PointerFramePartition partitionPointerFrame(const std::vector<PointerSample>& frame,
                                                   bool seenPen = false) {
    PointerFramePartition result;
    for (const auto& p : frame) {
        if (!validContact(p)) continue;
        if (p.source == PointerSource::InkViewExtra) {
            if (!result.extraDigitizer) result.extraDigitizer = &p;
        } else if (StylusClassifier::explicitStylus(p) ||
                   (!seenPen && StylusClassifier::isHardwareStylus(p))) {
            if (!result.stylus || (result.stylus->dev != InputDevKind::Digitizer &&
                                   p.dev == InputDevKind::Digitizer))
                result.stylus = &p;
        } else {
            ++result.touchCount;
            if (!result.firstFinger) result.firstFinger = &p;
            else if (!result.secondFinger) result.secondFinger = &p;
        }
    }
    if (result.extraDigitizer) result.stylus = result.extraDigitizer;
    return result;
}

} // namespace inkcanvas
