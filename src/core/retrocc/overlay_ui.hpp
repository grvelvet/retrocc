#pragma once
#include <functional>
#include <optional>
#include <vector>

#include "retrocc/types.hpp"

struct ImGuiIO;
struct ImFont;
struct ImDrawList;

namespace retrocc {

enum class BannerKind { Subtitle, Hud, Document };

struct BannerDrawCtx {
    ImDrawList* dl{};
    BannerKind kind{BannerKind::Subtitle};
    bool retro{true};
    float center_x{0.0f};
    float top_y{0.0f};
    float bottom_y{0.0f};
    float content_w{0.0f};
    float px_scale{1.0f};
    float alpha{1.0f};
};

struct DocDrawCtx {
    ImDrawList* dl{};
    bool retro{true};
    float center_x{0.0f};
    float display_w{0.0f};
    float display_h{0.0f};
    float font_px{16.0f};
    float px_scale{1.0f};
    ImFont* font_regular{};
    ImFont* font_bold{};
    const DocCard* doc{};
};

struct OverlayHooks {
    // Return true if handled; returning false falls back to the built-in renderer.
    std::function<bool(const BannerDrawCtx&)> on_draw_banner;
    std::function<bool(const DocDrawCtx&)> on_draw_doc;
    // Optional: notified when the F8 overlay captures (true) / releases (false) the mouse,
    // e.g. so a profile can hide the game's own sprite cursor.
    std::function<void(bool captured)> on_input_capture;
};

// RAII guard for render backends around ImGui_ImplWin32_NewFrame() -> ImGui::NewFrame().
// Routes Win32 cursor queries to the real cursor and feeds DirectInput/fallback mouse events
// into ImGuiIO before ImGui::NewFrame() runs hit-testing.
class ScopedOverlayInputFrame {
public:
    ScopedOverlayInputFrame();
    ~ScopedOverlayInputFrame();
    ScopedOverlayInputFrame(const ScopedOverlayInputFrame&) = delete;
    ScopedOverlayInputFrame& operator=(const ScopedOverlayInputFrame&) = delete;

    void sync_before_new_frame();

private:
    bool prev_in_overlay_{false};
};

// Renders subtitles, HUD pickup toasts, and optional document cards via ImDrawList.
class OverlayUI {
public:
    void set_hooks(OverlayHooks hooks);
    const OverlayHooks& hooks() const noexcept { return hooks_; }

    // Must be called once during renderer initialization (never per-frame).
    void init_fonts(ImGuiIO& io, unsigned int screen_height);

    // Polls F8/F10 hotkeys and draws active overlay layers for the current frame.
    void render_frame(const SubtitleSnapshot& subs, const std::vector<HudLine>& hud,
                      const std::optional<DocCard>& doc, class SubtitleManager* toast_sink = nullptr,
                      const class Dictionary* dict = nullptr, std::function<void()> on_reload = {});

private:
    ImFont* font_regular_{};
    ImFont* font_bold_{};
    ImFont* font_italic_{};
    bool faux_bold_{false};
    bool faux_italic_{false};

    ImFont* retro_regular_{};
    ImFont* retro_bold_{};
    ImFont* retro_italic_{};
    bool retro_faux_bold_{false};
    bool retro_faux_italic_{false};
    ImFont* ui_font_{};

    bool prev_f10_down_{false};
    bool prev_f8_down_{false};
    bool show_menu_{false};
    bool pending_menu_close_{false};
    bool preview_banner_{true};
    int active_tab_{0};
    std::vector<std::string> cached_langs_;
    OverlayHooks hooks_{};
};

} // namespace retrocc
