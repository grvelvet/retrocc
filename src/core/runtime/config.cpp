#include "retrocc/config.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <locale>
#include <string_view>

#include "retrocc/log.hpp"
#include "retrocc/util.hpp"

namespace retrocc {
namespace {

Config g_cfg{};
const Config g_default_cfg{};
Config g_cpp_preset_cfg{};
Config g_game_preset_cfg{};
bool g_has_cpp_preset{false};
bool g_has_explicit_preset{false};
bool g_has_banner_hook{false};
bool g_legacy_preset_captured{false};
bool g_first_init_done{false};
bool g_saw_explicit_theme_mode{false};

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool parse_bool(std::string_view s, bool def) {
    if (s == "1" || s == "true" || s == "TRUE" || s == "yes" || s == "on") return true;
    if (s == "0" || s == "false" || s == "FALSE" || s == "no" || s == "off") return false;
    return def;
}

float parse_float(std::string_view s, float def, float lo, float hi) {
    if (s.empty()) return def;
    if (s.front() == '+') s.remove_prefix(1);
    float v{};
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr == s.data() || !std::isfinite(v)) return def;
    return std::clamp(v, lo, hi);
}

SubStyle parse_style(std::string_view s, SubStyle def) {
    const std::string low = to_lower_ascii(s);
    if (low == "retro" || low == "pixel" || low == "svga") return SubStyle::Retro;
    if (low == "modern" || low == "classic" || low == "hd" || low == "smooth") return SubStyle::Modern;
    return def;
}

std::string_view strip_inline_comment(std::string_view sv) {
    if (const auto semi = sv.find(';'); semi != std::string_view::npos) {
        sv = sv.substr(0, semi);
    }
    return trim(sv);
}

enum class FieldKind { Bool, Float, IntFromFloat, HexRgb, StringLower, StringRaw, Style, EnumLower };

struct FieldDesc {
    const char* section;
    const char* key;
    std::array<const char*, 2> aliases{};
    FieldKind kind;
    bool is_visual{false};
    bool comment_when_empty{false};
    float lo{0.0f};
    float hi{1.0f};
    float def_val{0.0f};
    std::array<const char*, 4> enum_vals{};
    const char* comment{""};
    bool Config::* b_mem{};
    float Config::* f_mem{};
    int Config::* i_mem{};
    std::string Config::* s_mem{};
    SubStyle Config::* style_mem{};
};

constexpr FieldDesc make_bool(const char* sec, const char* key, bool Config::* m, bool def, bool visual,
                              const char* comment, std::array<const char*, 2> aliases = {}) {
    return {.section = sec, .key = key, .aliases = aliases, .kind = FieldKind::Bool, .is_visual = visual,
            .def_val = def ? 1.0f : 0.0f, .comment = comment, .b_mem = m};
}

constexpr FieldDesc make_float(const char* sec, const char* key, float Config::* m, float def, float lo, float hi,
                               bool visual, const char* comment, std::array<const char*, 2> aliases = {}) {
    return {.section = sec, .key = key, .aliases = aliases, .kind = FieldKind::Float, .is_visual = visual,
            .lo = lo, .hi = hi, .def_val = def, .comment = comment, .f_mem = m};
}

constexpr FieldDesc make_hex(const char* sec, const char* key, std::string Config::* m, bool visual,
                             const char* comment, std::array<const char*, 2> aliases = {}) {
    return {.section = sec, .key = key, .aliases = aliases, .kind = FieldKind::HexRgb, .is_visual = visual,
            .comment = comment, .s_mem = m};
}

constexpr std::array kFields{
    // [General]
    FieldDesc{.section = "General", .key = "lang", .kind = FieldKind::StringLower,
              .comment = "Folder under retrocc/lang/<lang>/ (en, ru)", .s_mem = &Config::lang},
    FieldDesc{.section = "General", .key = "ui_lang", .kind = FieldKind::StringLower,
              .comment = "Overlay UI language (en, ru)", .s_mem = &Config::ui_lang},
    FieldDesc{.section = "General", .key = "profile", .kind = FieldKind::StringLower, .comment_when_empty = true,
              .comment = "Force specific game profile (comment = auto)", .s_mem = &Config::profile},

    // [Appearance]
    FieldDesc{.section = "Appearance", .key = "theme_mode", .kind = FieldKind::EnumLower,
              .enum_vals = {"game", "default", "custom"}, .comment = "game | default | custom",
              .s_mem = &Config::theme_mode},
    make_bool("Appearance", "custom_use_game_hooks", &Config::custom_use_game_hooks, true, false,
              "Use game banner hook in custom mode (1 = on, 0 = off)"),
    FieldDesc{.section = "Appearance", .key = "style", .kind = FieldKind::Style, .is_visual = true,
              .comment = "retro (pixel SVGA) | modern (smooth HD)", .style_mem = &Config::style},
    make_float("Appearance", "font_scale", &Config::font_scale, 1.0f, 0.5f, 3.0f, true,
               "Text & UI scale multiplier (0.5 - 3.0)"),
    FieldDesc{.section = "Appearance", .key = "custom_font", .kind = FieldKind::StringRaw, .is_visual = true,
              .comment = "TTF/OTF filename in retrocc/fonts/ (empty = built-in)", .s_mem = &Config::custom_font},
    make_float("Appearance", "gameplay_y", &Config::gameplay_y, 0.84f, 0.40f, 0.98f, true,
               "Gameplay vertical position (0.0 top - 1.0 bottom)"),
    make_float("Appearance", "movie_y", &Config::movie_y, 0.91f, 0.40f, 0.98f, true,
               "Cutscene vertical position (0.0 top - 1.0 bottom)"),
    FieldDesc{.section = "Appearance", .key = "text_align", .kind = FieldKind::EnumLower, .is_visual = true,
              .enum_vals = {"center", "left"},
              .comment = "Subtitle text alignment: center | left",
              .s_mem = &Config::text_align},
    FieldDesc{.section = "Appearance", .key = "max_lines",
              .kind = FieldKind::IntFromFloat, .lo = 1.0f, .hi = 10.0f, .def_val = 5.0f,
              .comment = "Max simultaneous subtitle lines (1 - 10)", .i_mem = &Config::max_lines},
    FieldDesc{.section = "Appearance", .key = "max_wrapped_lines",
              .kind = FieldKind::IntFromFloat, .lo = 0.0f, .hi = 20.0f, .def_val = 0.0f,
              .comment = "Max visual wrapped lines on screen (0 = unlimited, 1 - 20)",
              .i_mem = &Config::max_wrapped_lines},
    make_bool("Appearance", "slide_animation", &Config::slide_animation, true, true,
              "Smooth slide-in/out motion (1 = on, 0 = off)"),
    make_hex("Appearance", "text_color", &Config::text_color, true, "Subtitle text hex color (#RRGGBB)"),
    make_hex("Appearance", "cc_color", &Config::cc_color, true, "Closed captions [CC] hex color (#RRGGBB)"),
    make_hex("Appearance", "source_color", &Config::source_color, true, "Quote source (...) hex color (#RRGGBB)"),
    make_hex("Appearance", "hud_color", &Config::hud_color, true, "HUD toast & doc title hex color (#RRGGBB)"),
    make_float("Appearance", "text_opacity", &Config::text_opacity, 0.96f, 0.10f, 1.00f, true,
               "Subtitle text opacity (0.10 - 1.00)"),
    make_bool("Appearance", "text_weathering", &Config::text_weathering, false, true,
              "Distressed/weathered glyph effect (1 = on, 0 = off)"),

    // [Banner]
    make_float("Banner", "bg_opacity", &Config::bg_opacity, 0.68f, 0.0f, 1.0f, true,
               "Background opacity (0.0 transparent - 1.0 solid)"),
    make_hex("Banner", "bg_color", &Config::banner_bg, true,
             "Hex color (#RRGGBB) — overridable by game profile", {"banner_bg", "banner_bg_color"}),
    make_hex("Banner", "border_top", &Config::banner_border_top, true,
             "Top border highlight (#RRGGBB)", {"banner_border_top"}),
    make_hex("Banner", "border_bottom", &Config::banner_border_bot, true,
             "Bottom border shadow (#RRGGBB)", {"banner_border_bot"}),
    make_float("Banner", "glow", &Config::banner_glow, 0.0f, 0.0f, 1.0f, true,
               "Outer glow intensity (0.0 off - 1.0 max)", {"banner_glow"}),
    make_bool("Banner", "soft_edges", &Config::banner_soft_edges, false, true,
              "Feathered banner edges (1 = on, 0 = off)", {"banner_soft_edges"}),
    make_float("Banner", "border_thickness", &Config::border_thickness, 0.0f, 0.0f, 4.0f, true,
               "Border width in px (0.0 off - 4.0)", {"banner_border_width"}),
    make_float("Banner", "border_roughness", &Config::border_roughness, 0.0f, 0.0f, 1.0f, true,
               "Organic border unevenness (0.0 solid - 1.0)"),
    make_float("Banner", "padding_x", &Config::banner_padding_x, 16.0f, 4.0f, 64.0f, true,
               "Horizontal inner padding in px (4.0 - 64.0)", {"banner_padding_x", "banner_pad_x"}),
    make_float("Banner", "padding_y", &Config::banner_padding_y, 9.0f, 2.0f, 32.0f, true,
               "Vertical inner padding in px (2.0 - 32.0)", {"banner_padding_y", "banner_pad_y"}),
    make_float("Banner", "max_width", &Config::banner_max_width, 1.04f, 0.50f, 1.60f, true,
               "Max subtitle wrap width as ratio of screen height (0.50 - 1.60; 1.04 ~ Source)",
               {"banner_max_width"}),
    make_float("Banner", "wing_ratio", &Config::banner_wing_ratio, 0.0f, 0.0f, 0.60f, true,
               "Feathered side-wing ratio (0.0 sharp - 0.60)", {"banner_wing_ratio"}),
    make_float("Banner", "rounding", &Config::banner_rounding, 6.0f, 0.0f, 16.0f, true,
               "Corner rounding in px for solid banners (0.0 - 16.0)", {"banner_rounding"}),
    make_float("Banner", "scanline_opacity", &Config::banner_scanline_opacity, 0.24f, 0.0f, 1.0f, true,
               "Retro scanline darkness (0.0 off - 1.0)", {"banner_scanline_opacity"}),

    // [Subtitles]
    make_bool("Subtitles", "enabled", &Config::enable_subtitles, true, false,
              "Master subtitle switch (1 = on, 0 = off)"),
    make_bool("Subtitles", "show_speaker", &Config::show_speaker, true, false,
              "Speaker name tag, e.g. [Hero] (1 = on, 0 = off)"),
    make_bool("Subtitles", "show_quote_sources", &Config::show_quote_sources, true, false,
              "Book/quote attributions (1 = on, 0 = off)"),
    make_bool("Subtitles", "enable_enemies", &Config::enable_enemies, true, false,
              "Enemy barks & ambient NPCs (1 = on, 0 = off)"),
    make_bool("Subtitles", "enable_announcer", &Config::enable_announcer, true, false,
              "System / announcer voiceovers (1 = on, 0 = off)"),
    make_bool("Subtitles", "enable_cc", &Config::enable_cc, true, false,
              "Closed captions [CC] cues (1 = on, 0 = off)"),
    FieldDesc{.section = "Subtitles", .key = "cc_position", .kind = FieldKind::EnumLower, .is_visual = true,
              .enum_vals = {"inline", "top_center", "top_left", "top_right"},
              .comment = "[CC] placement: inline | top_center | top_left | top_right",
              .s_mem = &Config::cc_position},
    make_bool("Subtitles", "enable_directional", &Config::enable_directional_cc, true, false,
              "Off-screen directional arrows < > (1 = on, 0 = off)", {"enable_directional_cc"}),
    make_bool("Subtitles", "enable_hud_pickups", &Config::enable_hud_pickups, true, false,
              "Item & weapon pickup alerts (1 = on, 0 = off)"),
    FieldDesc{.section = "Subtitles", .key = "tail_ms", .aliases = {"ttl_tail_ms"},
              .kind = FieldKind::IntFromFloat, .lo = 0.0f, .hi = 5000.0f, .def_val = 1200.0f,
              .comment = "Extra display time after speech ends in ms (0 - 5000)", .i_mem = &Config::ttl_tail_ms},

    // [Audio]
    make_float("Audio", "max_distance", &Config::max_audio_distance, 0.0f, 0.0f, 1000000.0f, false,
               "Max audible radius in units (0.0 = unlimited)", {"max_audio_distance"}),
    make_bool("Audio", "distance_fade", &Config::distance_fade, false, false,
              "Fade subtitle alpha for distant non-dialogue audio (1 = on, 0 = off)"),
    make_bool("Audio", "clear_on_stop", &Config::clear_on_audio_stop, true, false,
              "Hide text immediately when sound stops (1 = on, 0 = off)", {"clear_on_audio_stop"}),

    // [Controls]
    make_bool("Controls", "enable_f8_menu", &Config::enable_f8_menu, true, false,
              "In-game settings overlay (1 = on, 0 = off)"),
    make_bool("Controls", "enable_f10_reload", &Config::enable_f10_reload, true, false,
              "Hot-reload this INI file (1 = on, 0 = off)"),

    // [Input]
    FieldDesc{.section = "Input", .key = "overlay_cursor", .kind = FieldKind::EnumLower,
              .enum_vals = {"auto", "system", "software"}, .comment = "F8 cursor: auto | system | software",
              .s_mem = &Config::overlay_cursor},
    make_bool("Input", "restore_cursor_pos", &Config::restore_cursor_pos, true, false,
              "Return cursor to its pre-F8 position on close (1 = on, 0 = off)"),
    make_bool("Input", "block_game_mouse_buttons", &Config::block_game_mouse_buttons, true, false,
              "Hide mouse clicks from the game while F8 is open (1 = on, 0 = off)"),

    // [Debug]
    make_bool("Debug", "log_unmatched_crc", &Config::log_unmatched_crc, false, false,
              "Dump unknown audio CRC32 to retrocc.log (1 = on, 0 = off)"),
    make_bool("Debug", "mouse_debug_log", &Config::mouse_debug_log, false, false,
              "Log F8 mouse capture diagnostics (1 = on, 0 = off)"),
};

bool matches_key(const FieldDesc& f, std::string_view key) {
    if (key == f.key) return true;
    for (const char* a : f.aliases) {
        if (a && key == a) return true;
    }
    return false;
}

bool apply_field(const FieldDesc& f, std::string_view val, Config& dst) {
    switch (f.kind) {
    case FieldKind::Bool:
        dst.*(f.b_mem) = parse_bool(val, f.def_val >= 0.5f);
        return false;
    case FieldKind::Float:
        dst.*(f.f_mem) = parse_float(val, f.def_val, f.lo, f.hi);
        return false;
    case FieldKind::IntFromFloat:
        dst.*(f.i_mem) = static_cast<int>(parse_float(val, f.def_val, f.lo, f.hi));
        return false;
    case FieldKind::HexRgb:
        if (parse_hex_rgb(val)) dst.*(f.s_mem) = std::string(val);
        return false;
    case FieldKind::StringLower:
        if (!val.empty() || std::string_view(f.key) == "profile") {
            dst.*(f.s_mem) = to_lower_ascii(val);
        }
        return false;
    case FieldKind::StringRaw:
        dst.*(f.s_mem) = std::string(val);
        return false;
    case FieldKind::Style:
        dst.*(f.style_mem) = parse_style(val, SubStyle::Modern);
        return false;
    case FieldKind::EnumLower: {
        if (val.empty()) return false;
        const std::string low = to_lower_ascii(val);
        for (const char* allowed : f.enum_vals) {
            if (allowed && low == allowed) {
                dst.*(f.s_mem) = low;
                return true;
            }
        }
        return false;
    }
    }
    return false;
}

struct ParseResult {
    bool opened{false};
    bool saw_theme_mode{false};
};

ParseResult parse_ini_into(const std::filesystem::path& ini_path, Config& dst) {
    ParseResult res{};
    std::ifstream in(ini_path);
    if (!in) return res;
    res.opened = true;

    std::string raw;
    bool first = true;
    while (std::getline(in, raw)) {
        if (first) {
            first = false;
            if (raw.starts_with("\xEF\xBB\xBF")) raw.erase(0, 3);
        }
        std::string_view sv = trim(raw);
        if (sv.empty() || sv.front() == ';' || sv.front() == '#' || sv.front() == '[') continue;
        const auto eq = sv.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = trim(sv.substr(0, eq));
        const std::string_view val = strip_inline_comment(sv.substr(eq + 1));

        if (key == "banner_border_color" && parse_hex_rgb(val)) {
            dst.banner_border_top = std::string(val);
            dst.banner_border_bot = std::string(val);
            continue;
        }
        for (const auto& f : kFields) {
            if (matches_key(f, key)) {
                const bool applied_enum = apply_field(f, val, dst);
                if (applied_enum && std::string_view(f.key) == "theme_mode") {
                    res.saw_theme_mode = true;
                }
                break;
            }
        }
    }
    return res;
}

bool write_ini_file(const std::filesystem::path& p) {
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary);
    if (!out) return false;
    out.imbue(std::locale::classic());
    out << "; ==============================================================================\r\n"
           ";  RetroCC — Subtitle Overlay Configuration\r\n"
           ";  Hotkeys: [F8] Menu  |  [F10] Reload Config\r\n"
           "; ==============================================================================\r\n";

    std::string_view cur_section;
    for (const auto& f : kFields) {
        if (cur_section != f.section) {
            cur_section = f.section;
            out << "\r\n[" << cur_section << "]\r\n";
        }
        if (f.comment_when_empty && (g_cfg.*(f.s_mem)).empty()) {
            out << "; " << std::left << std::setw(18) << f.key << " = auto          ; " << f.comment << "\r\n";
            continue;
        }
        out << std::left << std::setw(20) << f.key << " = ";
        switch (f.kind) {
        case FieldKind::Bool: out << (g_cfg.*(f.b_mem) ? 1 : 0); break;
        case FieldKind::Float: out << g_cfg.*(f.f_mem); break;
        case FieldKind::IntFromFloat: out << g_cfg.*(f.i_mem); break;
        case FieldKind::HexRgb:
        case FieldKind::StringLower:
        case FieldKind::StringRaw:
        case FieldKind::EnumLower: out << g_cfg.*(f.s_mem); break;
        case FieldKind::Style: out << (g_cfg.*(f.style_mem) == SubStyle::Retro ? "retro" : "modern"); break;
        }
        out << " ; " << f.comment << "\r\n";
    }
    out.flush();
    return static_cast<bool>(out);
}

} // namespace

const Config& config() { return g_cfg; }
Config& mutable_config() { return g_cfg; }

const Config& default_config() { return g_default_cfg; }

Config& mutable_game_preset() {
    g_has_explicit_preset = true;
    return g_game_preset_cfg;
}

const Config& game_preset_config() { return g_game_preset_cfg; }

bool has_game_preset() {
    return g_has_explicit_preset || g_has_banner_hook || g_legacy_preset_captured;
}

void mark_game_banner_hook(bool registered) {
    g_has_banner_hook = registered;
    if (registered && !g_saw_explicit_theme_mode && g_cfg.theme_mode == "default") {
        apply_theme_mode("game");
    }
}

void reset_theme_presets_for_test() {
    g_cfg = Config{};
    g_cpp_preset_cfg = Config{};
    g_game_preset_cfg = Config{};
    g_has_cpp_preset = false;
    g_has_explicit_preset = false;
    g_has_banner_hook = false;
    g_legacy_preset_captured = false;
    g_first_init_done = false;
    g_saw_explicit_theme_mode = false;
}

void copy_visual_appearance(Config& dst, const Config& src) {
    for (const auto& f : kFields) {
        if (!f.is_visual) continue;
        switch (f.kind) {
        case FieldKind::Bool: dst.*(f.b_mem) = src.*(f.b_mem); break;
        case FieldKind::Float: dst.*(f.f_mem) = src.*(f.f_mem); break;
        case FieldKind::IntFromFloat: dst.*(f.i_mem) = src.*(f.i_mem); break;
        case FieldKind::Style: dst.*(f.style_mem) = src.*(f.style_mem); break;
        default: dst.*(f.s_mem) = src.*(f.s_mem); break;
        }
    }
}

void apply_theme_mode(std::string_view mode) {
    std::string low = to_lower_ascii(mode);
    if (low == "game" && !has_game_preset()) low = "default";
    if (low != "game" && low != "default" && low != "custom") {
        low = has_game_preset() ? "game" : "default";
    }
    g_cfg.theme_mode = low;
    if (low == "game") {
        if (g_has_explicit_preset || g_legacy_preset_captured) {
            copy_visual_appearance(g_cfg, g_game_preset_cfg);
        } else {
            copy_visual_appearance(g_cfg, g_default_cfg);
        }
    } else if (low == "default") {
        copy_visual_appearance(g_cfg, g_default_cfg);
    }
}

bool save_config(const std::filesystem::path& ini_path) {
    if (!write_ini_file(ini_path)) {
        log("config: failed to save {}", ini_path.string());
        return false;
    }
    log("config: saved {}", ini_path.string());
    return true;
}

void init_config(const std::filesystem::path& ini_path) {
    if (!g_first_init_done) {
        if (g_has_explicit_preset) {
            g_cpp_preset_cfg = g_game_preset_cfg;
            g_has_cpp_preset = true;
        } else if (!g_legacy_preset_captured && !g_cfg.profile.empty()) {
            g_cpp_preset_cfg = g_cfg;
            g_has_cpp_preset = true;
            g_legacy_preset_captured = true;
        }
    }

    g_game_preset_cfg = g_has_cpp_preset ? g_cpp_preset_cfg : g_default_cfg;
    g_has_explicit_preset = g_has_cpp_preset;

    std::error_code ec;
    const auto parent_dir = ini_path.parent_path();
    auto preset_path = parent_dir / "profile.ini";
    if (preset_path.empty() || !std::filesystem::exists(preset_path, ec)) {
        ec.clear();
        preset_path = parent_dir / "preset.ini";
    }
    if (!preset_path.empty() && std::filesystem::exists(preset_path, ec)) {
        if (parse_ini_into(preset_path, g_game_preset_cfg).opened) {
            g_has_explicit_preset = true;
            if (!g_first_init_done) {
                parse_ini_into(preset_path, g_cfg);
            }
            log("config: loaded game profile {}", preset_path.string());
        }
    }

    ec.clear();
    if (!std::filesystem::exists(ini_path, ec)) {
        g_saw_explicit_theme_mode = false;
        apply_theme_mode(has_game_preset() ? "game" : "default");
        const bool wrote = write_ini_file(ini_path);
        g_first_init_done = true;
        if (wrote) log("config: wrote default {}", ini_path.string());
        else log("config: failed to write default {}", ini_path.string());
        return;
    }

    const ParseResult parsed = parse_ini_into(ini_path, g_cfg);
    if (!parsed.opened) return;

    g_saw_explicit_theme_mode = parsed.saw_theme_mode;
    if (!parsed.saw_theme_mode) {
        g_cfg.theme_mode = has_game_preset() ? "game" : "default";
    }
    apply_theme_mode(g_cfg.theme_mode);
    g_first_init_done = true;

    log("config: lang={} theme={} style={} scale={:.2f} bg={:.2f} y={:.2f}/{:.2f}",
        g_cfg.lang, g_cfg.theme_mode, g_cfg.style == SubStyle::Retro ? "retro" : "modern",
        g_cfg.font_scale, g_cfg.bg_opacity, g_cfg.gameplay_y, g_cfg.movie_y);
}

} // namespace retrocc
