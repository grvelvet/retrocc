#pragma once
// Platform-free bridge for F8 input capture: core/ calls these hooks without knowing about
// Win32, DirectInput8, or SafetyHook; backends/input/ registers the real implementation.
struct ImGuiIO;

namespace retrocc::input_capture {

struct Backend {
    void (*ensure_hooks)(){};
    void (*set_captured)(bool captured, void* hwnd){};
    bool (*is_captured)(){};
    void (*feed_imgui)(ImGuiIO& io){};
    bool (*enter_overlay_scope)(){};
    void (*leave_overlay_scope)(bool prev){};
};

namespace detail {
inline Backend& backend_slot() {
    static Backend b{};
    return b;
}
} // namespace detail

inline void register_backend(const Backend& b) {
    detail::backend_slot() = b;
}

inline void ensure_hooks() {
    if (auto fn = detail::backend_slot().ensure_hooks) fn();
}

inline void set_captured(bool captured, void* hwnd) {
    if (auto fn = detail::backend_slot().set_captured) fn(captured, hwnd);
}

inline bool is_captured() {
    if (auto fn = detail::backend_slot().is_captured) return fn();
    return false;
}

inline void feed_imgui(ImGuiIO& io) {
    if (auto fn = detail::backend_slot().feed_imgui) fn(io);
}

inline bool enter_overlay_scope() {
    if (auto fn = detail::backend_slot().enter_overlay_scope) return fn();
    return false;
}

inline void leave_overlay_scope(bool prev) {
    if (auto fn = detail::backend_slot().leave_overlay_scope) fn(prev);
}

class OverlayScope {
public:
    OverlayScope() : prev_(enter_overlay_scope()) {}
    ~OverlayScope() { leave_overlay_scope(prev_); }
    OverlayScope(const OverlayScope&) = delete;
    OverlayScope& operator=(const OverlayScope&) = delete;

private:
    bool prev_;
};

} // namespace retrocc::input_capture
