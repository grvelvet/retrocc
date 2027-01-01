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
#include "retrocc/util.hpp"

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

std::filesystem::path find_font_variant(const std::filesystem::path& regular_path, bool bold) {
    std::error_code ec;
    const auto parent = regular_path.parent_path();
    if (parent.empty() || !std::filesystem::is_directory(parent, ec)) return {};

    std::string base = to_lower_ascii(regular_path.stem().string());
    for (const std::string_view reg_sfx : {"-regular", "_regular", " regular", "regular"}) {
        if (base.size() > reg_sfx.size() && base.ends_with(reg_sfx)) {
            base.resize(base.size() - reg_sfx.size());
            break;
        }
    }

    const std::string ext_orig = to_lower_ascii(regular_path.extension().string());
    const std::vector<std::string_view> suffixes =
        bold ? std::vector<std::string_view>{"-bold", "_bold", " bold", "bold", "-semibold", "_semibold", "-medium", "bd", "b"}
             : std::vector<std::string_view>{"-italic", "_italic", " italic", "italic", "-oblique", "_oblique", "oblique", "i"};

    std::vector<std::string> targets;
    targets.reserve(suffixes.size() * 2);
    for (const auto sfx : suffixes) {
        const std::string stem = base + std::string(sfx);
        if (!ext_orig.empty()) targets.push_back(stem + ext_orig);
        if (ext_orig != ".ttf") targets.push_back(stem + ".ttf");
        if (ext_orig != ".otf") targets.push_back(stem + ".otf");
    }

    std::vector<std::pair<std::string, std::filesystem::path>> files;
    for (const auto& de : std::filesystem::directory_iterator(parent, ec)) {
        if (ec || !de.is_regular_file(ec)) continue;
        files.emplace_back(to_lower_ascii(de.path().filename().string()), de.path());
    }
    for (const auto& wanted : targets) {
        for (const auto& [low_name, full_path] : files) {
            if (low_name == wanted) return full_path;
        }
    }
    return {};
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
            fc.OversampleH = (px >= 24.0f) ? 1 : 2;
            fc.OversampleV = 1;
            fc.PixelSnapH = true;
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
    bool body_italic{false};
    std::string label;
    std::string line1;
    std::string source_inline;
    std::vector<std::string> rest_lines;
    std::vector<float> rest_widths;
    std::vector<bool> rest_is_source;
    ImVec4 label_col{};
    ImVec4 body_col{};
    ImVec4 source_col{};
    float label_w{0.0f};
    float label_y_off{0.0f};
    float body_y_off{0.0f};
    float line1_body_w{0.0f};
    float line1_w{0.0f};
    float line1_h{0.0f};
    float line_h{0.0f};
    float wrap_w{0.0f};
    float row_w{0.0f};
    float row_h{0.0f};
    float h_scale{1.0f};
    float alpha{1.0f};
    float slide_px{0.0f};
};

ImVec2 measure_text(ImFont* font, bool retro, float font_px, float px_scale, float wrap_w, std::string_view sv) {
    if (!retro) {
        return font->CalcTextSizeA(font_px, FLT_MAX, wrap_w, sv.data(), sv.data() + sv.size());
    }
    const float uw = (wrap_w > 0.0f) ? (wrap_w / px_scale) : 0.0f;
    const ImVec2 base = font->CalcTextSizeA(kRetroBasePx, FLT_MAX, uw, sv.data(), sv.data() + sv.size());
    return {std::ceil(base.x) * px_scale, std::ceil(base.y) * px_scale};
}

// Greedily wraps UTF-8 text on ASCII whitespace into lines fitting `max_w`.
// On line 0, uses `first_w`; if even the first word does not fit and `allow_empty_first` is true,
// leaves line 0 empty so the text starts beneath the speaker label.
std::vector<std::string> wrap_text_lines(ImFont* font, bool retro, float font_px, float px_scale,
                                         std::string_view text, float first_w, float max_w,
                                         bool allow_empty_first) {
    std::vector<std::string> lines;
    if (text.empty()) return lines;

    auto width_of = [&](std::string_view sv) {
        return measure_text(font, retro, font_px, px_scale, 0.0f, sv).x;
    };

    std::size_t pos = 0;
    bool is_first = true;
    while (pos <= text.size()) {
        const float limit = is_first ? first_w : max_w;
        const std::size_t nl = text.find('\n', pos);
        const std::size_t seg_end = (nl == std::string_view::npos) ? text.size() : nl;
        std::string_view seg = text.substr(pos, seg_end - pos);
        while (!seg.empty() && seg.front() == ' ' && !lines.empty()) {
            seg.remove_prefix(1);
            ++pos;
        }
        if (seg.empty()) {
            if (is_first && allow_empty_first) lines.emplace_back();
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
            is_first = false;
            continue;
        }
        if (is_first && allow_empty_first && limit <= 0.0f) {
            lines.emplace_back();
            is_first = false;
            continue;
        }
        if (limit <= 0.0f || width_of(seg) <= limit) {
            lines.emplace_back(seg);
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
            is_first = false;
            continue;
        }

        // Find the longest prefix ending at a word boundary that fits within `limit`.
        std::size_t best_break = 0;
        std::size_t cur = 0;
        while (cur < seg.size()) {
            const std::size_t sp = seg.find(' ', cur);
            const std::size_t word_end = (sp == std::string_view::npos) ? seg.size() : sp;
            if (width_of(seg.substr(0, word_end)) <= limit) {
                best_break = word_end;
                if (sp == std::string_view::npos) break;
                cur = sp + 1;
            } else {
                break;
            }
        }

        if (best_break == 0) {
            if (is_first && allow_empty_first) {
                lines.emplace_back();
                is_first = false;
                continue;
            }
            // Single word wider than limit: keep the whole word together so we never split UTF-8.
            const std::size_t sp = seg.find(' ');
            best_break = (sp == std::string_view::npos) ? seg.size() : sp;
        }

        std::string_view out_line = seg.substr(0, best_break);
        while (!out_line.empty() && out_line.back() == ' ') out_line.remove_suffix(1);
        lines.emplace_back(out_line);

        pos += best_break;
        while (pos < seg_end && text[pos] == ' ') ++pos;
        if (pos == seg_end && nl != std::string_view::npos) ++pos;
        else if (pos >= text.size()) break;
        is_first = false;
    }
    return lines;
}

// Wraps text into balanced lines (minimizing ragged right edge / orphan words) without increasing line count.
std::vector<std::string> wrap_text_balanced(ImFont* font, bool retro, float font_px, float px_scale,
                                            std::string_view text, float label_w, float max_w,
                                            bool allow_empty_first) {
    const float first_w = std::max(0.0f, max_w - label_w);
    auto best = wrap_text_lines(font, retro, font_px, px_scale, text, first_w, max_w, allow_empty_first);
    if (best.size() < 2 || text.find('\n') != std::string_view::npos || best.front().empty()) {
        return best;
    }

    const std::size_t target_n = best.size();
    float lo = std::max(max_w * 0.45f, label_w + 80.0f);
    float hi = max_w;
    if (lo >= hi) return best;

    for (int iter = 0; iter < 8; ++iter) {
        const float mid = (lo + hi) * 0.5f;
        const float mid_first = mid - label_w;
        auto cand = wrap_text_lines(font, retro, font_px, px_scale, text, mid_first, mid, false);
        if (cand.size() == target_n && !cand.front().empty()) {
            best = std::move(cand);
            hi = mid;
        } else {
            lo = mid;
        }
    }
    return best;
}

float scaled_ascent(ImFont* font, bool retro, float font_px, float px_scale) {
    if (!font) return 0.0f;
    const float target_px = retro ? kRetroBasePx : font_px;
    ImFontBaked* baked = font->GetFontBaked(target_px);
    if (!baked) return 0.0f;
    return baked->Ascent * (retro ? px_scale : 1.0f);
}

std::pair<std::string_view, std::string_view> split_quote_source(std::string_view text) {
    if (!text.ends_with(')')) return {text, {}};
    const std::size_t pos = text.rfind(" (");
    if (pos == std::string_view::npos || pos == 0) return {text, {}};
    const std::string_view tail = text.substr(pos + 2, text.size() - pos - 3);
    if (tail.empty() || tail.find('(') != std::string_view::npos) return {text, {}};
    return {text.substr(0, pos), text.substr(pos)};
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
    const float bake_px = std::clamp(std::round(static_cast<float>(h) * 0.032f * std::max(config().font_scale, 1.35f)), 32.0f, 128.0f);
    const std::filesystem::path& win_fonts = windows_fonts_dir();

    const float ui_px = std::clamp(std::round(static_cast<float>(h) * 0.0145f), 16.0f, 24.0f);
    auto load_ui_font = [&] {
        ui_font_ = try_load_font(io, win_fonts / "segoeui.ttf", ui_px, kGlyphRanges, false);
        if (!ui_font_) ui_font_ = try_load_font(io, win_fonts / "arial.ttf", ui_px, kGlyphRanges, false);
    };

    faux_bold_ = faux_italic_ = false;
    retro_faux_bold_ = retro_faux_italic_ = false;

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
            const auto bold_path = find_font_variant(custom, true);
            const auto italic_path = find_font_variant(custom, false);
            ImFont* fb = bold_path.empty() ? nullptr : try_load_font(io, bold_path, bake_px, kGlyphRanges, false);
            ImFont* fi = italic_path.empty() ? nullptr : try_load_font(io, italic_path, bake_px, kGlyphRanges, false);

            font_regular_ = f;
            font_bold_ = fb ? fb : f;
            font_italic_ = fi ? fi : f;
            faux_bold_ = (fb == nullptr);
            faux_italic_ = (fi == nullptr);

            ImFont* rf = try_load_font(io, custom, kRetroBasePx, kGlyphRanges, true);
            ImFont* rfb = bold_path.empty() ? nullptr : try_load_font(io, bold_path, kRetroBasePx, kGlyphRanges, true);
            ImFont* rfi = italic_path.empty() ? nullptr : try_load_font(io, italic_path, kRetroBasePx, kGlyphRanges, true);
            retro_regular_ = rf ? rf : f;
            retro_bold_ = rfb ? rfb : retro_regular_;
            retro_italic_ = rfi ? rfi : retro_regular_;
            retro_faux_bold_ = (rfb == nullptr);
            retro_faux_italic_ = (rfi == nullptr);

            load_ui_font();
            log("overlay_ui: loaded custom font {} (bold={}, italic={})",
                custom.string(),
                fb ? bold_path.filename().string() : "faux",
                fi ? italic_path.filename().string() : "faux");
            return;
        }
        log("overlay_ui: custom_font '{}' not found, falling back to system fonts", custom.string());
    }

    font_regular_ = try_load_font(io, win_fonts / "segoeui.ttf", bake_px, kGlyphRanges, false);
    font_bold_ = try_load_font(io, win_fonts / "segoeuib.ttf", bake_px, kGlyphRanges, false);
    font_italic_ = try_load_font(io, win_fonts / "segoeuii.ttf", bake_px, kGlyphRanges, false);

    if (!font_regular_) font_regular_ = try_load_font(io, win_fonts / "arial.ttf", bake_px, kGlyphRanges, false);
    if (!font_bold_) font_bold_ = try_load_font(io, win_fonts / "arialbd.ttf", bake_px, kGlyphRanges, false);
    if (!font_italic_) font_italic_ = try_load_font(io, win_fonts / "ariali.ttf", bake_px, kGlyphRanges, false);
    if (!font_regular_) font_regular_ = io.Fonts->AddFontDefault();
    if (!font_bold_) {
        font_bold_ = font_regular_;
        faux_bold_ = true;
    }
    if (!font_italic_) {
        font_italic_ = font_regular_;
        faux_italic_ = true;
    }

    retro_regular_ = try_load_font(io, win_fonts / "georgia.ttf", kRetroBasePx, kGlyphRanges, true);
    retro_bold_ = try_load_font(io, win_fonts / "georgiab.ttf", kRetroBasePx, kGlyphRanges, true);
    retro_italic_ = try_load_font(io, win_fonts / "georgiai.ttf", kRetroBasePx, kGlyphRanges, true);

    if (!retro_regular_) retro_regular_ = try_load_font(io, win_fonts / "pala.ttf", kRetroBasePx, kGlyphRanges, true);
    if (!retro_bold_) retro_bold_ = try_load_font(io, win_fonts / "palab.ttf", kRetroBasePx, kGlyphRanges, true);
    if (!retro_italic_) retro_italic_ = try_load_font(io, win_fonts / "palai.ttf", kRetroBasePx, kGlyphRanges, true);
    if (!retro_regular_) retro_regular_ = font_regular_;
    if (!retro_bold_) {
        retro_bold_ = retro_regular_;
        retro_faux_bold_ = true;
    }
    if (!retro_italic_) {
        retro_italic_ = retro_regular_;
        retro_faux_italic_ = true;
    }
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
    if (show_menu_ && preview_banner_ && active_tab_ != 2 && subs.lines.empty()) {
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
                                  : std::clamp(std::round(io.DisplaySize.y * 0.0265f * cfg.font_scale), 16.0f, 128.0f);
        ImFont* f_reg = retro ? retro_regular_ : font_regular_;
        ImFont* f_bold = retro ? retro_bold_ : font_bold_;
        ImFont* f_ital = retro ? retro_italic_ : font_italic_;
        const overlay_detail::TextStyle bold_style{.faux_bold = retro ? retro_faux_bold_ : faux_bold_};
        const overlay_detail::TextStyle ital_style{.faux_italic = retro ? retro_faux_italic_ : faux_italic_};

        const float max_wrap_w = std::min(io.DisplaySize.x * 0.90f, io.DisplaySize.y * cfg.banner_max_width);
        const float line_gap = retro ? (3.0f * px_scale) : std::round(font_px * 0.24f);
        const overlay_detail::BannerPalette pal = overlay_detail::active_banner_palette();
        const float pad_y = retro ? (pal.padding_y * 0.625f * px_scale) : pal.padding_y;

        std::vector<PreparedRow> rows;
        std::vector<const SubtitleLine*> top_cc;
        rows.reserve(active_subs->lines.size());
        const bool separate_cc = (cfg.cc_position != "inline");
        const bool align_left = (cfg.text_align == "left");
        const float reg_line_h = measure_text(f_reg, retro, font_px, px_scale, 0.0f, "A").y;
        const float bold_asc = scaled_ascent(f_bold, retro, font_px, px_scale);
        const float reg_asc = scaled_ascent(f_reg, retro, font_px, px_scale);
        const float base_asc = std::max(bold_asc, reg_asc);
        const float slide_cap = retro ? snap_px(std::min(3.0f * px_scale, pad_y * 0.85f), px_scale)
                                      : std::min(6.0f, std::max(2.0f, pad_y * 0.8f));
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
            const float ht = std::clamp(l.alpha, 0.0f, 1.0f);
            r.h_scale = ht * ht * (3.0f - 2.0f * ht);
            r.slide_px = cfg.slide_animation
                             ? (retro ? snap_px(l.slide * slide_cap, px_scale) : (l.slide * slide_cap))
                             : 0.0f;
            r.wrap_w = max_wrap_w;
            r.line_h = reg_line_h;
            max_alpha = std::max(max_alpha, l.alpha);
            const float text_a = l.alpha * std::clamp(cfg.text_opacity, 0.10f, 1.0f);

            if (l.speaker == "CC") {
                r.is_cc = true;
                r.body_col = {pal.cc.x, pal.cc.y, pal.cc.z, text_a};
                r.line_h = measure_text(f_ital, retro, font_px, px_scale, 0.0f, "A").y;
                r.rest_lines = wrap_text_balanced(f_ital, retro, font_px, px_scale, l.text, 0.0f, max_wrap_w, false);
                r.rest_widths.reserve(r.rest_lines.size());
                for (const auto& ln : r.rest_lines) {
                    const float w = measure_text(f_ital, retro, font_px, px_scale, 0.0f, ln).x;
                    r.rest_widths.push_back(w);
                    r.row_w = std::max(r.row_w, w);
                }
                r.row_h = r.rest_lines.empty() ? r.line_h : (r.line_h * static_cast<float>(r.rest_lines.size()));
            } else {
                const bool is_radio = (l.layer == SubtitleLayer::Radio);
                r.body_italic = is_radio || l.offscreen;
                ImFont* f_body = r.body_italic ? f_ital : f_reg;
                r.line_h = measure_text(f_body, retro, font_px, px_scale, 0.0f, "A").y;

                const auto [main_sv, src_sv] = split_quote_source(l.text);
                std::string source_str;
                if (cfg.show_quote_sources && !src_sv.empty()) {
                    source_str = std::string(src_sv);
                    r.source_col = {pal.source.x, pal.source.y, pal.source.z, text_a * 0.85f};
                }

                if (is_radio) {
                    // Subtle cool tint for radio/intercom transmissions (language-agnostic).
                    r.body_col = {
                        pal.text.x * 0.72f + 0.74f * 0.28f,
                        pal.text.y * 0.72f + 0.88f * 0.28f,
                        pal.text.z * 0.72f + 0.96f * 0.28f,
                        text_a,
                    };
                } else {
                    r.body_col = {pal.text.x, pal.text.y, pal.text.z, text_a};
                }
                float label_h = 0.0f;
                if (cfg.show_speaker && !l.speaker.empty()) {
                    std::string label_buf;
                    r.label = std::format("{}: ", speaker_label(l.speaker, dict, label_buf));
                    r.label_col = speaker_color(l.speaker, text_a, dict, pal.text);
                    const ImVec2 lsz = measure_text(f_bold, retro, font_px, px_scale, 0.0f, r.label);
                    r.label_w = lsz.x + (bold_style.faux_bold ? (retro ? px_scale : 1.0f) : 0.0f);
                    label_h = lsz.y;
                    const float body_asc = scaled_ascent(f_body, retro, font_px, px_scale);
                    const float row_base_asc = std::max(bold_asc, body_asc);
                    r.label_y_off = std::round(row_base_asc - bold_asc);
                    r.body_y_off = std::round(row_base_asc - body_asc);
                }

                // First line shares space with speaker label; subsequent lines wrap full width beneath it.
                const float rem_w = max_wrap_w - r.label_w;
                const bool allow_empty_first = !r.label.empty() && rem_w < 120.0f;
                auto wrapped = wrap_text_balanced(f_body, retro, font_px, px_scale, main_sv,
                                                  r.label_w, max_wrap_w, allow_empty_first);
                if (!wrapped.empty()) {
                    r.line1 = std::move(wrapped.front());
                    r.line1_body_w = r.line1.empty() ? 0.0f : measure_text(f_body, retro, font_px, px_scale, 0.0f, r.line1).x;
                    for (std::size_t i = 1; i < wrapped.size(); ++i) {
                        r.rest_lines.push_back(std::move(wrapped[i]));
                        r.rest_is_source.push_back(false);
                    }
                }
                r.line1_w = r.label_w + r.line1_body_w;

                if (!source_str.empty()) {
                    const float src_w = measure_text(f_body, retro, font_px, px_scale, 0.0f, source_str).x;
                    if (r.rest_lines.empty() && r.line1_w + src_w <= max_wrap_w) {
                        r.source_inline = std::move(source_str);
                        r.line1_w += src_w;
                    } else {
                        if (source_str.front() == ' ') source_str.erase(0, 1);
                        auto src_lines = wrap_text_lines(f_body, retro, font_px, px_scale, source_str,
                                                         max_wrap_w, max_wrap_w, false);
                        for (auto& sl : src_lines) {
                            r.rest_lines.push_back(std::move(sl));
                            r.rest_is_source.push_back(true);
                        }
                    }
                }

                r.rest_widths.reserve(r.rest_lines.size());
                r.row_w = r.line1_w;
                for (const auto& ln : r.rest_lines) {
                    const float w = measure_text(f_body, retro, font_px, px_scale, 0.0f, ln).x;
                    r.rest_widths.push_back(w);
                    r.row_w = std::max(r.row_w, w);
                }
                const float line1_h_val = std::max(label_h, r.line_h) + r.body_y_off;
                r.line1_h = line1_h_val;
                r.row_h = line1_h_val + r.line_h * static_cast<float>(r.rest_lines.size());
            }

            rows.push_back(std::move(r));
        }

        // Enforce hard cap on total visual wrapped lines (keeps newest rows; truncates the newest row with "…" if it alone exceeds cap).
        if (cfg.max_wrapped_lines > 0 && !rows.empty()) {
            const std::size_t cap = static_cast<std::size_t>(std::clamp(cfg.max_wrapped_lines, 1, 20));
            std::vector<PreparedRow> kept;
            kept.reserve(rows.size());
            std::size_t used = 0;
            for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
                const std::size_t row_lines = it->is_cc
                                                  ? std::max<std::size_t>(1, it->rest_lines.size())
                                                  : (1 + it->rest_lines.size());
                if (used >= cap) break;
                if (used + row_lines <= cap) {
                    used += row_lines;
                    kept.push_back(std::move(*it));
                } else if (kept.empty() || !it->is_cc) {
                    PreparedRow trimmed = std::move(*it);
                    const std::size_t allow = cap - used;
                    constexpr const char* kEllipsis = "\xE2\x80\xA6";
                    if (trimmed.is_cc) {
                        if (trimmed.rest_lines.size() > allow) {
                            trimmed.rest_lines.resize(allow);
                            trimmed.rest_widths.resize(allow);
                            trimmed.rest_lines.back() += kEllipsis;
                            trimmed.rest_widths.back() = measure_text(f_ital, retro, font_px, px_scale, 0.0f, trimmed.rest_lines.back()).x;
                            trimmed.row_w = 0.0f;
                            for (float w : trimmed.rest_widths) trimmed.row_w = std::max(trimmed.row_w, w);
                            trimmed.row_h = trimmed.line_h * static_cast<float>(trimmed.rest_lines.size());
                        }
                    } else if (allow == 1) {
                        const bool had_more = !trimmed.rest_lines.empty();
                        trimmed.rest_lines.clear();
                        trimmed.rest_widths.clear();
                        trimmed.rest_is_source.clear();
                        trimmed.source_inline.clear();
                        if (!trimmed.line1.empty()) trimmed.line1 += kEllipsis;
                        else if (had_more) trimmed.line1 = kEllipsis;
                        if (!trimmed.line1.empty()) {
                            trimmed.line1_body_w = measure_text(f_reg, retro, font_px, px_scale, 0.0f, trimmed.line1).x;
                        }
                        trimmed.line1_w = trimmed.label_w + trimmed.line1_body_w;
                        trimmed.row_w = trimmed.line1_w;
                        trimmed.row_h = trimmed.line1_h;
                    } else {
                        const std::size_t keep_rest = allow - 1;
                        if (trimmed.rest_lines.size() > keep_rest) {
                            trimmed.rest_lines.resize(keep_rest);
                            trimmed.rest_widths.resize(keep_rest);
                            if (trimmed.rest_is_source.size() > keep_rest) trimmed.rest_is_source.resize(keep_rest);
                            trimmed.rest_lines.back() += kEllipsis;
                            trimmed.rest_widths.back() = measure_text(f_reg, retro, font_px, px_scale, 0.0f, trimmed.rest_lines.back()).x;
                            trimmed.row_w = trimmed.line1_w;
                            for (float w : trimmed.rest_widths) trimmed.row_w = std::max(trimmed.row_w, w);
                            trimmed.row_h = trimmed.line1_h + trimmed.line_h * static_cast<float>(trimmed.rest_lines.size());
                        }
                    }
                    used = cap;
                    kept.push_back(std::move(trimmed));
                }
            }
            std::reverse(kept.begin(), kept.end());
            rows = std::move(kept);
        }

        // Hide repeated speaker labels on consecutive visible lines from the same speaker (keeps label on first visible row and after CC/speaker change).
        {
            std::string last_label;
            for (auto& r : rows) {
                if (r.is_cc) {
                    last_label.clear();
                    continue;
                }
                if (!r.label.empty() && r.label == last_label && !r.line1.empty()) {
                    r.line1_w = std::max(0.0f, r.line1_w - r.label_w);
                    r.label_w = 0.0f;
                    r.label.clear();
                    r.label_y_off = 0.0f;
                    r.body_y_off = 0.0f;
                    r.line1_h = r.line_h;
                    r.row_w = r.line1_w;
                    for (float w : r.rest_widths) r.row_w = std::max(r.row_w, w);
                    r.row_h = r.line1_h + r.line_h * static_cast<float>(r.rest_lines.size());
                } else {
                    last_label = r.label;
                }
            }
        }

        max_row_w = 0.0f;
        total_h = 0.0f;
        max_alpha = 0.0f;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            max_row_w = std::max(max_row_w, r.row_w);
            max_alpha = std::max(max_alpha, r.alpha);
            if (i > 0) total_h += line_gap * r.h_scale;
            total_h += r.row_h * r.h_scale;
        }

        if (!rows.empty()) {
            const float center_x = std::round(io.DisplaySize.x * 0.5f);
            const float content_left = std::round(center_x - max_row_w * 0.5f);
            const float anchor_y = io.DisplaySize.y * (active_subs->movie_mode ? cfg.movie_y : cfg.gameplay_y);
            const float banner_bottom = retro ? snap_px(anchor_y, px_scale) : std::round(anchor_y);
            const float banner_top = retro ? (banner_bottom - total_h - pad_y * 2.0f) : std::round(banner_bottom - total_h - pad_y * 2.0f);

            draw_banner_with_hook(hooks_, {dl, BannerKind::Subtitle, retro, center_x, banner_top, banner_bottom, max_row_w, px_scale, max_alpha});

            ScopeNearestSampler sampler_guard(dl, retro);
            float cur_y = banner_top + pad_y;
            for (const auto& r : rows) {
                const float base_y = retro ? snap_px(cur_y + r.slide_px, px_scale) : std::round(cur_y + r.slide_px);
                if (r.is_cc) {
                    float ly = base_y;
                    for (std::size_t i = 0; i < r.rest_lines.size(); ++i) {
                        const float lx = align_left ? content_left : std::round(center_x - r.rest_widths[i] * 0.5f);
                        overlay_detail::draw_styled_text(dl, retro, f_ital, font_px, px_scale, {lx, retro ? ly : std::round(ly)}, r.body_col, r.rest_lines[i], 0.0f, ital_style);
                        ly += r.line_h;
                    }
                } else {
                    ImFont* f_body = r.body_italic ? f_ital : f_reg;
                    const overlay_detail::TextStyle body_style = r.body_italic ? ital_style : overlay_detail::TextStyle{};
                    const float l1_x = align_left ? content_left : std::round(center_x - r.line1_w * 0.5f);
                    if (!r.label.empty()) {
                        overlay_detail::draw_styled_text(dl, retro, f_bold, font_px, px_scale,
                                                         {l1_x, base_y + r.label_y_off}, r.label_col, r.label, 0.0f, bold_style);
                    }
                    if (!r.line1.empty()) {
                        overlay_detail::draw_styled_text(dl, retro, f_body, font_px, px_scale,
                                                         {std::round(l1_x + r.label_w), base_y + r.body_y_off}, r.body_col, r.line1, 0.0f, body_style);
                    }
                    if (!r.source_inline.empty()) {
                        overlay_detail::draw_styled_text(dl, retro, f_body, font_px, px_scale,
                                                         {std::round(l1_x + r.label_w + r.line1_body_w), base_y + r.body_y_off},
                                                         r.source_col, r.source_inline, 0.0f, body_style);
                    }
                    float ly = base_y + r.line1_h;
                    for (std::size_t i = 0; i < r.rest_lines.size(); ++i) {
                        const float lx = align_left ? content_left : std::round(center_x - r.rest_widths[i] * 0.5f);
                        const ImVec4& col = (i < r.rest_is_source.size() && r.rest_is_source[i]) ? r.source_col : r.body_col;
                        overlay_detail::draw_styled_text(dl, retro, f_body, font_px, px_scale, {lx, retro ? ly : std::round(ly)}, col, r.rest_lines[i], 0.0f, body_style);
                        ly += r.line_h;
                    }
                }
                cur_y += (r.row_h + line_gap) * r.h_scale;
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

                const float cc_slide = cfg.slide_animation
                                           ? (retro ? snap_px(l->slide * 2.0f * px_scale, px_scale) : (l->slide * 5.0f))
                                           : 0.0f;
                const float draw_cy = retro ? (cy - cc_slide) : std::round(cy - cc_slide);
                const float a = l->alpha * 0.88f;
                const ImU32 bg = ImGui::ColorConvertFloat4ToU32({cc_pal.fill.x * 0.75f, cc_pal.fill.y * 0.75f, cc_pal.fill.z * 0.75f, 0.52f * a});
                dl->AddRectFilled({bx, draw_cy}, {bx + box_w, draw_cy + box_h}, bg, retro ? 0.0f : cc_pal.rounding);

                const ImVec4 col{cc_pal.cc.x, cc_pal.cc.y, cc_pal.cc.z, a * std::clamp(cfg.text_opacity, 0.10f, 1.0f)};
                overlay_detail::draw_styled_text(dl, retro, f_reg, cc_px, px_scale, {bx + cc_pad_x, draw_cy + cc_pad_y}, col, l->text, cc_wrap);
                cy += box_h + cc_gap;
            }
        }
    }

    // 2. HUD pickup toasts (top-center)
    if (!hud.empty()) {
        const float font_px = retro
                                  ? (kRetroBasePx * px_scale)
                                  : std::clamp(std::round(io.DisplaySize.y * 0.0225f * cfg.font_scale), 14.0f, 96.0f);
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
                const float hud_slide = cfg.slide_animation ? (l.slide * 4.0f) : 0.0f;
                const float y = retro ? snap_px(cur_y - hud_slide, px_scale) : std::round(cur_y - hud_slide);
                const ImVec4 col{hud_pal.hud.x, hud_pal.hud.y, hud_pal.hud.z, l.alpha};
                const overlay_detail::TextStyle hud_bold{.faux_bold = retro ? retro_faux_bold_ : faux_bold_};
                overlay_detail::draw_styled_text(dl, retro, font, font_px, px_scale, {x, y}, col, l.text, wrap_w, hud_bold);
                cur_y += sz.y + line_gap;
            }
        }
    }

    // 3. Optional document card (upper-middle, when active)
    if (doc && !doc->body.empty()) {
        const float font_px = retro
                                  ? (kRetroBasePx * px_scale)
                                  : std::clamp(std::round(io.DisplaySize.y * 0.023f * cfg.font_scale), 14.0f, 96.0f);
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
                overlay_detail::draw_styled_text(dl, retro, f_bold, font_px, px_scale, {tx, retro ? cy : std::round(cy)}, {doc_pal.hud.x, doc_pal.hud.y, doc_pal.hud.z, doc->alpha}, doc->title, wrap_w);
                cy += tsz.y + gap;
            }
            const float bx = std::round(center_x - bsz.x * 0.5f);
            overlay_detail::draw_styled_text(dl, retro, f_reg, font_px, px_scale, {bx, retro ? cy : std::round(cy)}, {doc_pal.text.x, doc_pal.text.y, doc_pal.text.z, doc->alpha}, doc->body, wrap_w);
        }
    }

    // 4. Optional modder settings & live CRC32 feed (F8)
    if (show_menu_) {
        bool menu_open = true;
        std::function<void()> menu_reload;
        if (on_reload) {
            menu_reload = [&] {
                on_reload();
                cached_langs_ = scan_languages();
            };
        }
        overlay_detail::draw_settings_menu(menu_open, preview_banner_, active_tab_,
                                           cached_langs_, toast_sink, menu_reload, ui_font_);
        if (!menu_open) {
            pending_menu_close_ = true;
        }
    }
}

} // namespace retrocc
