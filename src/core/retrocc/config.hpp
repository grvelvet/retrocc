#pragma once
#include <filesystem>
#include <string>

#include "retrocc/types.hpp"

namespace retrocc {

struct Config {
    std::string lang{"en"};
    std::string ui_lang{"en"};
    std::string profile{};
    SubStyle style{SubStyle::Modern};
    float font_scale{1.0f};
    float bg_opacity{0.68f};
    float gameplay_y{0.84f};
    float movie_y{0.91f};
    float max_audio_distance{0.0f};
    bool distance_fade{false};
    int ttl_tail_ms{1200};
    bool enable_subtitles{true};
    bool show_speaker{true};
    bool show_quote_sources{true};
    bool enable_enemies{true};
    bool enable_announcer{true};
    bool enable_cc{true};
    bool enable_directional_cc{true};
    bool clear_on_audio_stop{true};
    bool enable_hud_pickups{true};
    bool enable_f8_menu{true};
    bool enable_f10_reload{true};
    bool log_unmatched_crc{false};
    std::string theme_mode{"default"}; // "game" | "default" | "custom"
    bool custom_use_game_hooks{true};
    // default_rcc: neutral closed rounded banner & warm-white text preset (games override in game_profile.cpp / config.ini)
    std::string banner_bg{"#101214"};
    std::string banner_border_top{"#3A3F45"};
    std::string banner_border_bot{"#3A3F45"};
    std::string text_color{"#F2EDE4"};
    std::string cc_color{"#B8BCC4"};
    std::string source_color{"#9E9E9E"};
    std::string hud_color{"#E6C25A"};
    float text_opacity{0.96f};
    bool text_weathering{false};
    float banner_glow{0.0f};
    bool banner_soft_edges{false};
    float border_thickness{0.0f};
    float border_roughness{0.0f};
    float banner_padding_x{16.0f};
    float banner_padding_y{9.0f};
    float banner_max_width{1.04f};    // max text wrap width as ratio of display height (Source-style 500/480)
    float banner_wing_ratio{0.0f};
    float banner_rounding{6.0f};
    float banner_scanline_opacity{0.24f};
    std::string cc_position{"inline"};
    std::string text_align{"center"}; // "center" | "left"
    int max_lines{5};                 // 1..10 simultaneously visible dialogue lines
    int max_wrapped_lines{0};         // 0 = unlimited, 1..20 max visual wrapped lines on screen
    bool slide_animation{true};
    std::string custom_font{};
    // [Input] F8 overlay mouse capture
    std::string overlay_cursor{"auto"}; // "auto" | "system" | "software"
    bool restore_cursor_pos{true};
    bool block_game_mouse_buttons{true};
    bool mouse_debug_log{false};
};

const Config& config();
Config& mutable_config();

const Config& default_config();
Config& mutable_game_preset();
const Config& game_preset_config();
bool has_game_preset();
void mark_game_banner_hook(bool registered);
void copy_visual_appearance(Config& dst, const Config& src);
void apply_theme_mode(std::string_view mode);
void reset_theme_presets_for_test();

// Loads <game_dir>/retrocc/config.ini (layered after optional profile.ini / preset.ini), creating a default file if absent.
void init_config(const std::filesystem::path& ini_path);
bool save_config(const std::filesystem::path& ini_path);

} // namespace retrocc
