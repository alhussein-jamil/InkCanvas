#pragma once

#include "types.hpp"

#include <algorithm>
#include <cmath>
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

enum class WristPolicy : uint8_t {
    // Rejects all capacitive contacts while stylus is down + debounce window,
    // and enforces wrist-zone rejection when hardware doesn't distinguish devtype.
    SmartAuto = 0,
    // ONLY stylus draws; 2-finger pinch/pan still works when stylus lifted;
    // single-finger touch on canvas is completely ignored (zero accidental marks/flips).
    StylusOnly = 1,
    // Allows finger drawing (for testing or when stylus is absent), still guards wrist zone.
    FingerAllowed = 2,
};

struct WristGuardConfig {
    WristPolicy policy = WristPolicy::SmartAuto;
    Handedness handedness = Handedness::RightHanded;
    int64_t stylus_debounce_ms = 500;   // Ignore capacitive contacts for 500ms after pen lifts
    float max_stroke_jump_px = 140.0f;  // Reject sudden palm jumps mid-stroke
    float wrist_zone_ratio_x = 0.22f;   // Soft wrist guard strip on resting edge
    float wrist_zone_ratio_y = 0.25f;   // Lower quadrant where palm rests while writing
    bool enable_wrist_zone = true;
};

struct WristDecision {
    bool accept_draw = false;
    bool is_stylus = false;
    bool is_eraser_override = false; // Stylus tail rubber or side button held
    bool is_rejected_palm = false;
};

class WristGuard {
public:
    WristGuardConfig cfg;

    bool hasSeenHardwareStylus() const { return seen_hw_stylus_; }
    int64_t rejectedCount() const { return rejected_count_; }
    bool isStylusCurrentlyDown() const { return stylus_down_; }

    void resetStats() { rejected_count_ = 0; }

    // Classify whether a pointer sample comes from hardware stylus
    static bool explicitStylus(const PointerSample& s) {
        // An explicitly capacitive slot remains touch even if the driver
        // leaves pressure or a tool bit behind when recycling a slot.
        if (s.dev == InputDevKind::Capacitive) return false;
        return s.dev == InputDevKind::Digitizer ||
               (s.tools & (kToolPen | kToolRubber | kBtnStylus | kBtnStylus2)) != 0;
    }

    static bool isHardwareStylus(const PointerSample& s) {
        if (explicitStylus(s)) return true;
        // InkView active stylus often reports fine pressure > 0 when capacitive reports 0
        if (s.dev == InputDevKind::Unknown && s.pressure > 0 && s.pressure <= 4095) return true;
        return false;
    }

    // Evaluate a single pointer sample for drawing eligibility.
    // `active_cap_count`: number of simultaneous capacitive contacts in the current frame.
    // `in_ui_rect`: true if the touch landed inside a UI button/toolbar (always allow finger UI!).
    WristDecision evaluate(const PointerSample& s,
                           int active_cap_count,
                           int screen_w,
                           int screen_h,
                           bool in_ui_rect) {
        WristDecision d;
        const bool hw_stylus = isHardwareStylus(s);
        if (hw_stylus) {
            seen_hw_stylus_ = true;
            d.is_stylus = true;
            d.is_eraser_override = ((s.tools & (kToolRubber | kBtnStylus)) != 0);
            if (s.active) {
                stylus_down_ = true;
                last_stylus_ms_ = s.time_ms;
                last_stylus_pos_ = {s.x, s.y};
                d.accept_draw = true;
            } else {
                stylus_down_ = false;
                last_stylus_ms_ = s.time_ms;
                d.accept_draw = false;
            }
            return d;
        }

        // Non-stylus (capacitive finger / wrist / palm)
        // Always allow intentional taps on UI controls unless stylus is literally down right now
        if (in_ui_rect) {
            if (stylus_down_) {
                d.is_rejected_palm = true;
                ++rejected_count_;
                return d;
            }
            d.accept_draw = false; // UI handles it, not canvas draw
            return d;
        }

        // Layer 1: Hard reject capacitive while stylus is down OR inside post-lift debounce
        if (stylus_down_ || (last_stylus_ms_ > 0 && (s.time_ms - last_stylus_ms_) < cfg.stylus_debounce_ms)) {
            d.is_rejected_palm = true;
            ++rejected_count_;
            return d;
        }

        // Layer 2: Policy check
        if (cfg.policy == WristPolicy::StylusOnly) {
            // In StylusOnly mode, capacitive never draws (2-finger pan/zoom is handled separately)
            d.is_rejected_palm = true;
            ++rejected_count_;
            return d;
        }

        if (cfg.policy == WristPolicy::SmartAuto && seen_hw_stylus_) {
            // Once hardware stylus has been detected on this device, NEVER let capacitive draw!
            d.is_rejected_palm = true;
            ++rejected_count_;
            return d;
        }

        // Layer 3: Multi-contact guard (2+ fingers = pan/zoom or palm, never draw)
        if (active_cap_count > 1) {
            d.is_rejected_palm = true;
            ++rejected_count_;
            return d;
        }

        // Layer 4: Geometric wrist-zone & jump guard (for capacitive-only / fallback mode)
        if (cfg.enable_wrist_zone && s.active && last_stylus_ms_ > 0 &&
            (s.time_ms - last_stylus_ms_) < 4000) {
            // Check if contact is below-right (right-handed) or below-left (left-handed) of recent writing
            float dx = s.x - last_stylus_pos_.x;
            float dy = s.y - last_stylus_pos_.y;
            bool in_wrist_offset = (cfg.handedness == Handedness::RightHanded)
                ? (dx > 25.0f && dy > 25.0f)
                : (dx < -25.0f && dy > 25.0f);
            if (in_wrist_offset) {
                d.is_rejected_palm = true;
                ++rejected_count_;
                return d;
            }
        }

        // Reject resting palm near bottom resting corner when starting a new contact
        if (cfg.enable_wrist_zone && s.active && screen_w > 0 && screen_h > 0) {
            bool near_bottom = s.y > static_cast<float>(screen_h) * (1.0f - cfg.wrist_zone_ratio_y);
            bool near_rest_side = (cfg.handedness == Handedness::RightHanded)
                ? (s.x > static_cast<float>(screen_w) * (1.0f - cfg.wrist_zone_ratio_x))
                : (s.x < static_cast<float>(screen_w) * cfg.wrist_zone_ratio_x);
            if (near_bottom && near_rest_side && !finger_stroke_active_) {
                d.is_rejected_palm = true;
                ++rejected_count_;
                return d;
            }
        }

        // Reject huge teleport jumps mid-stroke (typical of palm taking over a single-slot touch)
        if (finger_stroke_active_ && s.active) {
            float dist = (Vec2{s.x, s.y} - last_finger_pos_).length();
            if (dist > cfg.max_stroke_jump_px) {
                d.is_rejected_palm = true;
                ++rejected_count_;
                return d;
            }
        }

        finger_stroke_active_ = s.active;
        if (s.active) {
            last_finger_pos_ = {s.x, s.y};
            d.accept_draw = true;
        }
        return d;
    }

    // Should 2-finger pan/zoom gesture be allowed right now?
    bool allowTwoFingerNavigation(int64_t now_ms) const {
        if (stylus_down_) return false;
        if (last_stylus_ms_ > 0 && (now_ms - last_stylus_ms_) < cfg.stylus_debounce_ms) {
            return false;
        }
        return true;
    }

private:
    bool seen_hw_stylus_ = false;
    bool stylus_down_ = false;
    bool finger_stroke_active_ = false;
    int64_t last_stylus_ms_ = 0;
    Vec2 last_stylus_pos_{};
    Vec2 last_finger_pos_{};
    int64_t rejected_count_ = 0;
};

} // namespace inkcanvas
