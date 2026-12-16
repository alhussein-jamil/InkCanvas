#pragma once

#include <cstdint>

namespace inkcanvas {

// Input device classification matching InkView 6.11 hwconfig.h
enum class InputDevKind : uint8_t {
    Unknown = 0,
    Capacitive = 1, // TP_CAPACITIVE (fingers / palm / wrist)
    Digitizer = 2,  // TP_DIGITIZER (inductive / active stylus)
};

// Tool bitmask matching InkView 6.11 hwconfig.h enum input_dev_tool_e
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
};

// Reusable hardware stylus / palm classification helpers (shared by Notes and future workspaces)
struct StylusClassifier {
    static bool explicitStylus(const PointerSample& p) {
        return p.dev == InputDevKind::Digitizer ||
               (p.tools & (kToolPen | kToolRubber | kBtnStylus | kBtnStylus2)) != 0;
    }

    static bool isHardwareStylus(const PointerSample& p) {
        if (p.dev == InputDevKind::Capacitive) return false;
        return explicitStylus(p) || p.pressure > 0 || p.tilt_x != 0 || p.tilt_y != 0;
    }

    static bool isEraserOverride(const PointerSample& p) {
        return (p.tools & (kToolRubber | kBtnStylus | kBtnStylus2)) != 0;
    }
};

} // namespace inkcanvas
