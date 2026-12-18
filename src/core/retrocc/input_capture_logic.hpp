#pragma once
// Pure (Win32-free) logic of the F8 input capture: virtual mouse accumulation and
// cursor-owner resolution. Kept header-only so tests/core_tests.cpp can cover it directly.
#include <algorithm>
#include <cmath>
#include <string_view>

namespace retrocc::input_capture {

enum class CursorMode { Auto, System, Software };
enum class CursorOwner { System, Software };

constexpr CursorMode parse_cursor_mode(std::string_view v) {
    if (v == "system") return CursorMode::System;
    if (v == "software") return CursorMode::Software;
    return CursorMode::Auto;
}

constexpr std::string_view to_string(CursorMode m) {
    switch (m) {
        case CursorMode::System: return "system";
        case CursorMode::Software: return "software";
        default: return "auto";
    }
}

constexpr std::string_view to_string(CursorOwner o) {
    return o == CursorOwner::System ? "system" : "software";
}

// Overlay-side mouse: position in client pixels, fed either from the real Win32 cursor
// or from relative deltas (Raw Input / DirectInput8) when the Win32 cursor is frozen.
class VirtualMouse {
public:
    void reset(float x, float y) {
        x_ = x;
        y_ = y;
        clamp();
        wheel_ = 0.0f;
        motion_ = 0.0f;
    }

    void set_bounds(float w, float h) {
        if (w > 0.0f && h > 0.0f) {
            w_ = w;
            h_ = h;
            clamp();
        }
    }

    void sync_position(float x, float y) {
        x_ = x;
        y_ = y;
        clamp();
    }

    void add_delta(float dx, float dy) {
        if (dx == 0.0f && dy == 0.0f) return;
        x_ += dx;
        y_ += dy;
        clamp();
        motion_ += std::abs(dx) + std::abs(dy);
    }

    void add_wheel(float notches) { wheel_ += notches; }

    float take_wheel() {
        const float w = wheel_;
        wheel_ = 0.0f;
        return w;
    }

    float take_motion() {
        const float m = motion_;
        motion_ = 0.0f;
        return m;
    }

    float x() const { return x_; }
    float y() const { return y_; }
    float width() const { return w_; }
    float height() const { return h_; }

private:
    void clamp() {
        x_ = std::clamp(x_, 0.0f, std::max(0.0f, w_ - 1.0f));
        y_ = std::clamp(y_, 0.0f, std::max(0.0f, h_ - 1.0f));
    }

    float x_{0.0f};
    float y_{0.0f};
    float w_{1280.0f};
    float h_{720.0f};
    float wheel_{0.0f};
    float motion_{0.0f};
};

// Decides who draws the cursor and where the overlay position comes from.
// - Position: the real Win32 cursor while it tracks the mouse; relative deltas once the
//   mouse keeps moving (kSwitchMotionPx) while the Win32 cursor stands still away from
//   the screen edge (exclusive DirectInput / frozen cursor games).
// - Owner (Auto): hardware Win32 cursor when it is visible and tracking, otherwise ImGui
//   draws a software cursor.
class CursorModeResolver {
public:
    static constexpr float kSwitchMotionPx = 64.0f;

    explicit CursorModeResolver(CursorMode mode = CursorMode::Auto) { configure(mode); }

    void configure(CursorMode mode) {
        mode_ = mode;
        reset();
    }

    void reset() {
        system_tracks_ = true;
        still_motion_ = 0.0f;
        owner_ = (mode_ == CursorMode::Software) ? CursorOwner::Software : CursorOwner::System;
    }

    CursorOwner update(bool system_moved, bool system_visible, bool system_at_edge, float relative_motion) {
        if (system_moved) {
            system_tracks_ = true;
            still_motion_ = 0.0f;
        } else if (!system_at_edge && relative_motion > 0.0f) {
            still_motion_ += relative_motion;
            if (still_motion_ >= kSwitchMotionPx) system_tracks_ = false;
        }

        switch (mode_) {
            case CursorMode::System: owner_ = CursorOwner::System; break;
            case CursorMode::Software: owner_ = CursorOwner::Software; break;
            default:
                owner_ = (system_visible && system_tracks_) ? CursorOwner::System : CursorOwner::Software;
                break;
        }
        return owner_;
    }

    CursorMode mode() const { return mode_; }
    CursorOwner owner() const { return owner_; }
    bool system_tracks() const { return system_tracks_; }

private:
    CursorMode mode_{CursorMode::Auto};
    CursorOwner owner_{CursorOwner::System};
    bool system_tracks_{true};
    float still_motion_{0.0f};
};

} // namespace retrocc::input_capture
