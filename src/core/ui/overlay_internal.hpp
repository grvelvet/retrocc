#pragma once
#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

namespace retrocc {
class SubtitleManager;
}

namespace retrocc::overlay_detail {

constexpr float kRetroBasePx = 14.0f;

struct BannerPalette {
    ImVec4 fill;
    ImVec4 bevel_hi;
    ImVec4 bevel_lo;
    ImVec4 text;
    ImVec4 cc;
    ImVec4 source;
    ImVec4 hud;
    float glow_top_a;
    float glow_bot_a;
    bool soft_feather;
    float border_thickness;
    float border_roughness;
    float padding_x;
    float padding_y;
    float wing_ratio;
    float rounding;
    float scanline_opacity;
};

BannerPalette active_banner_palette();

inline float snap_px(float v, float step) {
    return std::round(v / step) * step;
}

void draw_styled_banner(ImDrawList* dl, bool retro, float center_x, float y0, float y1,
                        float content_w, float px_scale, float alpha);

struct TextStyle {
    bool faux_bold{false};
    bool faux_italic{false};
};

void draw_styled_text(ImDrawList* dl, bool retro, ImFont* font, float font_px, float px_scale,
                      ImVec2 pos, ImVec4 color, std::string_view text, float wrap_w = 0.0f,
                      TextStyle style = {});

void draw_settings_menu(bool& show_menu, bool& preview_enabled, int& active_tab,
                        const std::vector<std::string>& cached_langs,
                        SubtitleManager* toast_sink, const std::function<void()>& on_reload,
                        ImFont* ui_font);

} // namespace retrocc::overlay_detail
