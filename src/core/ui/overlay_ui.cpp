#include "retrocc/overlay_ui.hpp"
#include "retrocc/input_capture.hpp"
#include "overlay_internal.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>

#include <imgui.h>

#include "retrocc/config.hpp"
#include "retrocc/dictionary.hpp"
#include "retrocc/log.hpp"
#include "retrocc/subtitle_manager.hpp"

namespace retrocc {
namespace {

using overlay_detail::BannerPalette;
using overlay_detail::kRetroBasePx;
using overlay_detail::snap_px;

std::vector<std::string> scan_languages() {
    std::vector<std::string> langs;
    std::error_code ec;
    const auto dir = retrocc_dir() / "lang";
    if (!std::filesystem::exists(dir, ec)) return langs;
    for (const auto& ent : std::filesystem::directory_iterator(dir, ec)) {
        if (ent.is_directory(ec)) langs.push_back(ent.path().filename().string());
    }
    std::sort(langs.begin(), langs.end());
    return langs;
}

ImFont* try_load_font(ImGuiIO& io, const std::filesystem::path& p, float px, const ImWchar* ranges, bool retro) {
    std::error_code ec;
    if (!p.empty() && std::filesystem::exists(p, ec)) {
        ImFontConfig fc{};
        if (retro) {
            fc.OversampleH = 1;
            fc.OversampleV = 1;
            fc.PixelSnapH = true;
            fc.RasterizerMultiply = 1.42f;
        } else {
            fc.OversampleH = 2;
            fc.OversampleV = 2;
        }
        return io.Fonts->AddFontFromFileTTF(p.string().c_str(), px, &fc, ranges);
    }
    return nullptr;
}

ImVec4 speaker_color(std::string_view speaker, float alpha, const Dictionary* dict, const ImVec4& fallback) {
    if (dict) {
        if (const auto st = dict->find_speaker(speaker)) return {st->r, st->g, st->b, alpha};
    }
    if (speaker == "NPC") return {0.68f, 0.82f, 0.90f, alpha};
    return {fallback.x, fallback.y, fallback.z, alpha};
}

std::string_view speaker_label(std::string_view speaker, const Dictionary* dict, std::string& storage) {
    if (dict) {
        if (auto st = dict->find_speaker(speaker)) {
            storage = std::move(st->label);
            return storage;
        }
    }
    if (speaker == "NPC") return "Voice";
    if (speaker == "Announcer") return "Announcer";
    return speaker;
}

struct ScopeNearestSampler {
    ImDrawList* dl{};
    bool active{false};
    ScopeNearestSampler(ImDrawList* list, bool enable) : dl(list), active(enable) {
        if (active) {
            if (auto cb = ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest) dl->AddCallback(cb, nullptr);
        }
    }
    ~ScopeNearestSampler() {
        if (active) {
            if (auto cb = ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear) dl->AddCallback(cb, nullptr);
        }
    }
};

struct PreparedRow {
    bool is_cc{false};
    bool source_newline{false};
    std::string label;
    std::string body;
    std::string source;
    ImVec4 label_col{};
    ImVec4 body_col{};
    ImVec4 source_col{};
    float label_w{0.0f};
    float body_wrap_w{0.0f};
    ImVec2 body_sz{};
    ImVec2 source_sz{};
    float row_w{0.0f};
    float row_h{0.0f};
    float alpha{1.0f};
    float slide_px{0.0f};
};

std::pair<std::string_view, std::string_view> split_quote_source(std::string_view text) {
    if (!text.ends_with(')')) return {text, {}};
    const std::size_t pos = text.rfind(" (");
    if (pos == std::string_view::npos || pos == 0) return {text, {}};
    const std::string_view tail = text.substr(pos + 2, text.size() - pos - 3);
    if (tail.empty() || tail.find('(') != std::string_view::npos) return {text, {}};
    return {text.substr(0, pos), text.substr(pos)};
}

ImVec2 measure_text(ImFont* font, bool retro, float font_px, float px_scale, float wrap_w, std::string_view sv) {
    if (!retro) {
        return font->CalcTextSizeA(font_px, FLT_MAX, wrap_w, sv.data(), sv.data() + sv.size());
    }
    const float uw = (wrap_w > 0.0f) ? (wrap_w / px_scale) : 0.0f;
    const ImVec2 base = font->CalcTextSizeA(kRetroBasePx, FLT_MAX, uw, sv.data(), sv.data() + sv.size());
    return {std::ceil(base.x) * px_scale, std::ceil(base.y) * px_scale};
}

float retro_pixel_scale(float screen_h, float user_scale) {
    return std::clamp(std::round((screen_h / 1080.0f) * 2.0f * user_scale), 1.0f, 6.0f);
}

void draw_banner_with_hook(const OverlayHooks& hooks, const BannerDrawCtx& ctx) {
    const auto& cfg = config();
    const bool allow_game_hook =
        (cfg.theme_mode == "game") || (cfg.theme_mode == "custom" && cfg.custom_use_game_hooks);
    if (allow_game_hook && hooks.on_draw_banner && hooks.on_draw_banner(ctx)) return;
    overlay_detail::draw_styled_banner(ctx.dl, ctx.retro, ctx.center_x, ctx.top_y, ctx.bottom_y,
                                       ctx.content_w, ctx.px_scale, ctx.alpha);
}

} // namespace

void OverlayUI::set_hooks(OverlayHooks hooks) {
    hooks_ = std::move(hooks);
    mark_game_banner_hook(static_cast<bool>(hooks_.on_draw_banner));
}

ScopedOverlayInputFrame::ScopedOverlayInputFrame() : prev_in_overlay_(input_capture::enter_overlay_scope()) {}

ScopedOverlayInputFrame::~ScopedOverlayInputFrame() {
    input_capture::leave_overlay_scope(prev_in_overlay_);
}

void ScopedOverlayInputFrame::sync_before_new_frame() {
    input_capture::feed_imgui(ImGui::GetIO());
}

void OverlayUI::init_fonts(ImGuiIO& io, unsigned int screen_height) {
    static constexpr ImWchar kGlyphRanges[] = {
        0x0020, 0x00FF,
        0x0100, 0x017F, // Latin Extended-A (Polish, Czech, Hungarian, Baltic, etc.)
        0x0400, 0x052F,
        0x2010, 0x203A,
        0x2116, 0x2116,
        0x25BA, 0x25BA, // ► directional caption arrow
        0x25C4, 0x25C4, // ◄ directional caption arrow
        0,
    };

    const UINT h = screen_height ? screen_height : 1080u;
    // Bake Modern fonts with 1.35x headroom so raising font_scale in F8 stays crisp.
    const float bake_px = std::clamp(std::round(static_cast<float>(h) * 0.032f * std::max(config().font_scale, 1.35f)), 32.0f, 68.0f);
    const std::filesystem::path& win_fonts = windows_fonts_dir();

    auto load_ui_font = [&] {
        ui_font_ = try_load_font(io, win_fonts / "segoeui.ttf", 16.0f, kGlyphRanges, false);
        if (!ui_font_) ui_font_ = try_load_font(io, win_fonts / "arial.ttf", 16.0f, kGlyphRanges, false);
    };

    if (!config().custom_font.empty()) {
        std::filesystem::path custom(config().custom_font);
        if (custom.is_relative()) {
            const auto in_fonts = retrocc_dir() / "fonts" / custom;
            const auto in_game = game_dir() / custom;
            std::error_code ec;
            if (std::filesystem::exists(in_fonts, ec)) custom = in_fonts;
            else if (ec.clear(), std::filesystem::exists(in_game, ec)) custom = in_game;
            else custom = win_fonts / custom;
        }
        if (ImFont* f = try_load_font(io, custom, bake_px, kGlyphRanges, false)) {
            font_regular_ = font_bold_ = font_italic_ = f;
            ImFont* rf = try_load_font(io, custom, kRetroBasePx, kGlyphRanges, true);
            retro_regular_ = retro_bold_ = retro_italic_ = (rf ? rf : f);
            load_ui_font();
            log("overlay_ui: loaded custom font {}", custom.string());
            return;
        }
        log("overlay_ui: custom_font '{}' not found, falling back to system fonts", custom.string());
    }

    font_regular_ = try_load_font(io, win_fonts / "pala.ttf", bake_px, kGlyphRanges, false);
    font_bold_ = try_load_font(io, win_fonts / "palab.ttf", bake_px, kGlyphRanges, false);
    font_italic_ = try_load_font(io, win_fonts / "palai.ttf", bake_px, kGlyphRanges, false);

    if (!font_regular_) font_regular_ = try_load_font(io, win_fonts / "georgia.ttf", bake_px, kGlyphRanges, false);
    if (!font_bold_) font_bold_ = try_load_font(io, win_fonts / "georgiab.ttf", bake_px, kGlyphRanges, false);
    if (!font_italic_) font_italic_ = try_load_font(io, win_fonts / "georgiai.ttf", bake_px, kGlyphRanges, false);
    if (!font_regular_) font_regular_ = try_load_font(io, win_fonts / "arial.ttf", bake_px, kGlyphRanges, false);
    if (!font_regular_) font_regular_ = io.Fonts->AddFontDefault();
    if (!font_bold_) font_bold_ = font_regular_;
    if (!font_italic_) font_italic_ = font_regular_;

    retro_regular_ = try_load_font(io, win_fonts / "georgia.ttf", kRetroBasePx, kGlyphRanges, true);
    retro_bold_ = try_load_font(io, win_fonts / "georgiab.ttf", kRetroBasePx, kGlyphRanges, true);
    retro_italic_ = try_load_font(io, win_fonts / "georgiai.ttf", kRetroBasePx, kGlyphRanges, true);

    if (!retro_regular_) retro_regular_ = try_load_font(io, win_fonts / "pala.ttf", kRetroBasePx, kGlyphRanges, true);
    if (!retro_bold_) retro_bold_ = try_load_font(io, win_fonts / "palab.ttf", kRetroBasePx, kGlyphRanges, true);
    if (!retro_italic_) retro_italic_ = try_load_font(io, win_fonts / "palai.ttf", kRetroBasePx, kGlyphRanges, true);
    if (!retro_regular_) retro_regular_ = font_regular_;
    if (!retro_bold_) retro_bold_ = retro_regular_;
    if (!retro_italic_) retro_italic_ = retro_regular_;
    load_ui_font();
}

void OverlayUI::render_frame(const SubtitleSnapshot& subs, const std::vector<HudLine>& hud,
                             const std::optional<DocCard>& doc, SubtitleManager* toast_sink,
                             const Dictionary* dict, std::function<void()> on_reload) {
    input_capture::OverlayScope ui_guard;
    input_capture::ensure_hooks();

    if (config().enable_f10_reload && on_reload) {
        const bool down = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (down && !prev_f10_down_) {
            on_reload();
            cached_langs_ = scan_languages();
            if (toast_sink) {
                const bool ru = (config().ui_lang == "ru");
                toast_sink->push_hud(ru ? "Настройки и субтитры перезагружены (F10)" : "Settings & subtitles reloaded (F10)");
            }
        }
        prev_f10_down_ = down;
    }

    if (pending_menu_close_) {
        pending_menu_close_ = false;
        show_menu_ = false;
    }

    if (config().enable_f8_menu) {
        const bool down = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        if (down && !prev_f8_down_) {
            show_menu_ = !show_menu_;
            if (show_menu_) cached_langs_ = scan_languages();
        }
        prev_f8_down_ = down;
    }

    ImGuiIO& io = ImGui::GetIO();
    void* hwnd = ImGui::GetMainViewport()->PlatformHandle;
    const bool was_captured = input_capture::is_captured();
    input_capture::set_captured(show_menu_, hwnd);
    if (was_captured != show_menu_ && hooks_.on_input_capture) hooks_.on_input_capture(show_menu_);

    const auto& cfg = config();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;

    const bool retro = (cfg.style == SubStyle::Retro);
    const float px_scale = retro_pixel_scale(io.DisplaySize.y, cfg.font_scale);
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    SubtitleSnapshot preview_snap;
    const SubtitleSnapshot* active_subs = &subs;
    if (show_menu_ && overlay_detail::preview_banner_enabled() && subs.lines.empty()) {
        const bool ru = (cfg.ui_lang == "ru");
        preview_snap.movie_mode = false;
        preview_snap.lines.push_back({
            .speaker = "NPC",
            .text = ru ? "Пример субтитра для настройки размера шрифта и фона."
                       : "Sample subtitle line to adjust font size and background.",
            .alpha = 1.0f,
            .slide = 0.0f,
        });
        if (cfg.enable_cc) {
            preview_snap.lines.push_back({
                .speaker = "CC",
                .text = ru ? "[Звук окружения]" : "[Sound effect]",
                .alpha = 1.0f,
                .slide = 0.0f,
            });
        }
        active_subs = &preview_snap;
    }

    // 1. Subtitles (bottom-center)
    if (cfg.enable_subtitles && !active_subs->lines.empty()) {
        const float font_px = retro
                                  ? (kRetroBasePx * px_scale)
                                  : std::clamp(std::round(io.DisplaySize.y * 0.0265f * cfg.font_scale), 16.0f, 68.0f);
        ImFont* f_reg = retro ? retro_regular_ : font_regular_;
        ImFont* f_bold = retro ? retro_bold_ : font_bold_;
        ImFont* f_ital = retro ? retro_italic_ : font_italic_;

        const float max_wrap_w = io.DisplaySize.x * 0.68f;
        const float line_gap = retro ? (3.0f * px_scale) : std::round(font_px * 0.24f);
        const overlay_detail::BannerPalette pal = overlay_detail::active_banner_palette();
        const float pad_y = retro ? (pal.padding_y * 0.625f * px_scale) : pal.padding_y;

        std::vector<PreparedRow> rows;
        std::vector<const SubtitleLine*> top_cc;
        rows.reserve(active_subs->lines.size());
        const bool separate_cc = (cfg.cc_position != "inline");
        float max_row_w = 0.0f;
        float total_h = 0.0f;
        float max_alpha = 0.0f;

        for (const auto& l : active_subs->lines) {
            if (l.alpha <= 0.005f) continue;
            if (l.speaker == "CC" && separate_cc) {
                top_cc.push_back(&l);
                continue;
            }
            PreparedRow r{};
            r.alpha = l.alpha;
            r.slide_px = cfg.slide_animation
                             ? (retro ? snap_px(l.slide * 3.0f * px_scale, px_scale) : std::round(l.slide * 5.0f))
                             : 0.0f;
            max_alpha = std::max(max_alpha, l.alpha);
            const float text_a = l.alpha * std::clamp(cfg.text_opacity, 0.10f, 1.0f);

            if (l.speaker == "CC") {
                r.is_cc = true;
                r.body = l.text;
                r.body_col = {pal.cc.x, pal.cc.y, pal.cc.z, text_a};
                r.body_wrap_w = max_wrap_w;
                r.body_sz = measure_text(f_ital, retro, font_px, px_scale, r.body_wrap_w, r.body);
                r.row_w = r.body_sz.x;
                r.row_h = r.body_sz.y;
            } else {
                const auto [main_sv, src_sv] = split_quote_source(l.text);
                r.body = std::string(main_sv);
                if (cfg.show_quote_sources && !src_sv.empty()) {
                    r.source = std::string(src_sv);
                    r.source_col = {pal.source.x, pal.source.y, pal.source.z, text_a * 0.85f};
                }

                float label_h = 0.0f;
                if (cfg.show_speaker && !l.speaker.empty()) {
                    std::string label_buf;
                    r.label = std::format("{}: ", speaker_label(l.speaker, dict, label_buf));
                    r.label_col = speaker_color(l.speaker, text_a, dict, pal.text);
                    r.body_col = {pal.text.x, pal.text.y, pal.text.z, text_a};
                    const ImVec2 lsz = measure_text(f_bold, retro, font_px, px_scale, 0.0f, r.label);
                    r.label_w = lsz.x;
                    label_h = lsz.y;
                    r.body_wrap_w = std::max(120.0f, max_wrap_w - r.label_w);
                } else {
                    r.body_col = {pal.text.x, pal.text.y, pal.text.z, text_a};
                    r.body_wrap_w = max_wrap_w;
                }

                r.body_sz = measure_text(f_reg, retro, font_px, px_scale, r.body_wrap_w, r.body);
                float text_w = r.body_sz.x;
                float text_h = r.body_sz.y;

                if (!r.source.empty()) {
                    const float line_h = measure_text(f_reg, retro, font_px, px_scale, 0.0f, "A").y;
                    r.source_sz = measure_text(f_reg, retro, font_px, px_scale, 0.0f, r.source);
                    const bool fits_inline = (r.body_sz.y <= line_h * 1.25f) && (r.body_sz.x + r.source_sz.x <= r.body_wrap_w);
                    if (fits_inline) {
                        text_w += r.source_sz.x;
                        text_h = std::max(text_h, r.source_sz.y);
                    } else {
                        r.source_newline = true;
                        if (r.source.front() == ' ') r.source.erase(0, 1);
                        r.source_sz = measure_text(f_reg, retro, font_px, px_scale, r.body_wrap_w, r.source);
                        text_w = std::max(text_w, r.source_sz.x);
                        text_h += r.source_sz.y;
                    }
                }

                r.row_w = r.label_w + text_w;
                r.row_h = std::max(label_h, text_h);
            }

            max_row_w = std::max(max_row_w, r.row_w);
            if (!rows.empty()) total_h += line_gap;
            total_h += r.row_h;
            rows.push_back(std::move(r));
        }

        if (!rows.empty()) {
            const float center_x = std::round(io.DisplaySize.x * 0.5f);
            const float anchor_y = io.DisplaySize.y * (active_subs->movie_mode ? cfg.movie_y : cfg.gameplay_y);
            const float banner_bottom = retro ? snap_px(anchor_y, px_scale) : std::round(anchor_y);
            const float banner_top = banner_bottom - total_h - pad_y * 2.0f;

            draw_banner_with_hook(hooks_, {dl, BannerKind::Subtitle, retro, center_x, banner_top, banner_bottom, max_row_w, px_scale, max_alpha});

            ScopeNearestSampler sampler_guard(dl, retro);
            float cur_y = banner_top + pad_y;
            for (const auto& r : rows) {
                const float row_x = std::round(center_x - r.row_w * 0.5f);
                const float y = std::round(cur_y + r.slide_px);
                if (r.is_cc) {
                    overlay_detail::draw_styled_text(dl, retro, f_ital, font_px, px_scale, {row_x, y}, r.body_col, r.body, r.body_wrap_w);
                } else {
                    if (!r.label.empty()) {
                        overlay_detail::draw_styled_text(dl, retro, f_bold, font_px, px_scale, {row_x, y}, r.label_col, r.label);
                    }
                    overlay_detail::draw_styled_text(dl, retro, f_reg, font_px, px_scale, {row_x + r.label_w, y}, r.body_col, r.body, r.body_wrap_w);
                    if (!r.source.empty()) {
                        const ImVec2 sp = r.source_newline
                                              ? ImVec2{row_x + r.label_w, y + r.body_sz.y}
                                              : ImVec2{row_x + r.label_w + r.body_sz.x, y};
                        overlay_detail::draw_styled_text(dl, retro, f_reg, font_px, px_scale, sp, r.source_col, r.source,
                                                         r.source_newline ? r.body_wrap_w : 0.0f);
                    }
                }
                cur_y += r.row_h + line_gap;
            }
        }

        // 1b. Separate top SFX / [CC] cues (subtle, no side border, normal game font)
        if (!top_cc.empty()) {
            const float cc_px = retro ? (kRetroBasePx * px_scale) : std::max(12.0f, std::round(font_px * 0.85f));
            const float cc_wrap = io.DisplaySize.x * 0.48f;
            const float cc_pad_x = retro ? (6.0f * px_scale) : std::round(cc_px * 0.65f);
            const float cc_pad_y = retro ? (2.0f * px_scale) : std::round(cc_px * 0.25f);
            const float cc_gap = retro ? (3.0f * px_scale) : std::round(cc_px * 0.30f);
            float cy = retro
                           ? snap_px(io.DisplaySize.y * (cfg.cc_position == "top_left" ? 0.045f : 0.025f), px_scale)
                           : std::round(io.DisplaySize.y * (cfg.cc_position == "top_left" ? 0.045f : 0.025f));

            const BannerPalette cc_pal = overlay_detail::active_banner_palette();
            ScopeNearestSampler sampler_guard(dl, retro);
            for (const SubtitleLine* l : top_cc) {
                const ImVec2 sz = measure_text(f_reg, retro, cc_px, px_scale, cc_wrap, l->text);
                const float box_w = std::round(sz.x + cc_pad_x * 2.0f);
                const float box_h = std::round(sz.y + cc_pad_y * 2.0f);
                float bx = std::round(io.DisplaySize.x * 0.5f - box_w * 0.5f);
                if (cfg.cc_position == "top_left") {
                    bx = std::round(io.DisplaySize.x * 0.022f);
                } else if (cfg.cc_position == "top_right") {
                    bx = std::round(io.DisplaySize.x * 0.978f - box_w);
                }
                if (retro) {
                    bx = snap_px(bx, px_scale);
                    cy = snap_px(cy, px_scale);
                }

                const float a = l->alpha * 0.88f;
                const ImU32 bg = ImGui::ColorConvertFloat4ToU32({cc_pal.fill.x * 0.75f, cc_pal.fill.y * 0.75f, cc_pal.fill.z * 0.75f, 0.52f * a});
                dl->AddRectFilled({bx, cy}, {bx + box_w, cy + box_h}, bg, retro ? 0.0f : cc_pal.rounding);

                const ImVec4 col{cc_pal.cc.x, cc_pal.cc.y, cc_pal.cc.z, a * std::clamp(cfg.text_opacity, 0.10f, 1.0f)};
                overlay_detail::draw_styled_text(dl, retro, f_reg, cc_px, px_scale, {bx + cc_pad_x, cy + cc_pad_y}, col, l->text, cc_wrap);
                cy += box_h + cc_gap;
            }
        }
    }

    // 2. HUD pickup toasts (top-center)
    if (!hud.empty()) {
        const float font_px = retro
                                  ? (kRetroBasePx * px_scale)
                                  : std::clamp(std::round(io.DisplaySize.y * 0.0225f * cfg.font_scale), 14.0f, 56.0f);
        ImFont* font = retro ? retro_bold_ : font_bold_;
        const float line_gap = retro ? (2.0f * px_scale) : std::round(font_px * 0.20f);
        const float pad_y = retro ? (4.0f * px_scale) : std::round(font_px * 0.28f);
        const float wrap_w = io.DisplaySize.x * 0.65f;

        float max_w = 0.0f;
        float total_h = 0.0f;
        float max_alpha = 0.0f;
        std::vector<ImVec2> sizes;
        sizes.reserve(hud.size());
        for (const auto& l : hud) {
            const ImVec2 sz = measure_text(font, retro, font_px, px_scale, wrap_w, l.text);
            sizes.push_back(sz);
            max_w = std::max(max_w, sz.x);
            if (sizes.size() > 1) total_h += line_gap;
            total_h += sz.y;
            max_alpha = std::max(max_alpha, l.alpha);
        }

        if (max_alpha > 0.005f) {
            const float center_x = std::round(io.DisplaySize.x * 0.5f);
            const float top_y = retro ? snap_px(io.DisplaySize.y * 0.045f, px_scale) : std::round(io.DisplaySize.y * 0.045f);
            const float bottom_y = top_y + total_h + pad_y * 2.0f;

            draw_banner_with_hook(hooks_, {dl, BannerKind::Hud, retro, center_x, top_y, bottom_y, max_w, px_scale, max_alpha});

            const overlay_detail::BannerPalette hud_pal = overlay_detail::active_banner_palette();
            ScopeNearestSampler sampler_guard(dl, retro);
            float cur_y = top_y + pad_y;
            for (std::size_t i = 0; i < hud.size(); ++i) {
                const auto& l = hud[i];
                const ImVec2& sz = sizes[i];
                const float x = std::round(center_x - sz.x * 0.5f);
                const float y = std::round(cur_y - l.slide * 4.0f);
                const ImVec4 col{hud_pal.hud.x, hud_pal.hud.y, hud_pal.hud.z, l.alpha};
                overlay_detail::draw_styled_text(dl, retro, font, font_px, px_scale, {x, y}, col, l.text, wrap_w);
                cur_y += sz.y + line_gap;
            }
        }
    }

    // 3. Optional document card (upper-middle, when active)
    if (doc && !doc->body.empty()) {
        const float font_px = retro
                                  ? (kRetroBasePx * px_scale)
                                  : std::clamp(std::round(io.DisplaySize.y * 0.023f * cfg.font_scale), 14.0f, 56.0f);
        ImFont* f_reg = retro ? retro_regular_ : font_regular_;
        ImFont* f_bold = retro ? retro_bold_ : font_bold_;
        const float center_x = std::round(io.DisplaySize.x * 0.5f);
        const DocDrawCtx doc_ctx{dl, retro, center_x, io.DisplaySize.x, io.DisplaySize.y,
                                 font_px, px_scale, f_reg, f_bold, &*doc};
        if (!hooks_.on_draw_doc || !hooks_.on_draw_doc(doc_ctx)) {
            const float wrap_w = io.DisplaySize.x * 0.55f;
            const ImVec2 tsz = doc->title.empty() ? ImVec2{0, 0} : measure_text(f_bold, retro, font_px, px_scale, wrap_w, doc->title);
            const ImVec2 bsz = measure_text(f_reg, retro, font_px, px_scale, wrap_w, doc->body);
            const float max_w = std::max(tsz.x, bsz.x);
            const float gap = doc->title.empty() ? 0.0f : std::round(font_px * 0.35f);
            const float pad_y = std::round(font_px * 0.4f);
            const float top_y = std::round(io.DisplaySize.y * 0.16f);
            const float bottom_y = top_y + tsz.y + gap + bsz.y + pad_y * 2.0f;

            draw_banner_with_hook(hooks_, {dl, BannerKind::Document, retro, center_x, top_y, bottom_y, max_w, px_scale, doc->alpha});

            const overlay_detail::BannerPalette doc_pal = overlay_detail::active_banner_palette();
            ScopeNearestSampler sampler_guard(dl, retro);
            float cy = top_y + pad_y;
            if (!doc->title.empty()) {
                const float tx = std::round(center_x - tsz.x * 0.5f);
                overlay_detail::draw_styled_text(dl, retro, f_bold, font_px, px_scale, {tx, cy}, {doc_pal.hud.x, doc_pal.hud.y, doc_pal.hud.z, doc->alpha}, doc->title, wrap_w);
                cy += tsz.y + gap;
            }
            const float bx = std::round(center_x - bsz.x * 0.5f);
            overlay_detail::draw_styled_text(dl, retro, f_reg, font_px, px_scale, {bx, cy}, {doc_pal.text.x, doc_pal.text.y, doc_pal.text.z, doc->alpha}, doc->body, wrap_w);
        }
    }

    // 4. Optional modder settings & live CRC32 feed (F8)
    if (show_menu_) {
        bool menu_open = true;
        overlay_detail::draw_settings_menu(menu_open, cached_langs_, toast_sink, on_reload, ui_font_);
        if (!menu_open) {
            pending_menu_close_ = true;
        }
    }
}

} // namespace retrocc
