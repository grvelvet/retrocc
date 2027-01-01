#include "overlay_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "retrocc/config.hpp"
#include "retrocc/util.hpp"

namespace retrocc::overlay_detail {
namespace {

constexpr ImVec2 kRimOffsets[4] = {{-1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {0.0f, 1.0f}};

ImVec4 parse_hex_vec4(std::string_view hex, ImVec4 fallback) {
    if (const auto c = parse_hex_rgb(hex)) return {c->r, c->g, c->b, 1.0f};
    return fallback;
}

float noise_hash(int n) {
    auto x = static_cast<unsigned int>(n);
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = (x >> 16) ^ x;
    return static_cast<float>(x & 0xFFFFu) / 65535.0f;
}

float smooth_noise(float x) {
    const int i = static_cast<int>(std::floor(x));
    const float f = x - static_cast<float>(i);
    const float t = f * f * (3.0f - 2.0f * f);
    return noise_hash(i) * (1.0f - t) + noise_hash(i + 1) * t;
}

void draw_feathered_strip(ImDrawList* dl, float x0, float x1, float x2, float x3,
                          float y0, float y1, ImU32 mid, ImU32 out) {
    dl->AddRectFilledMultiColor({x0, y0}, {x1, y1}, out, mid, mid, out);
    dl->AddRectFilled({x1, y0}, {x2, y1}, mid);
    dl->AddRectFilledMultiColor({x2, y0}, {x3, y1}, mid, out, out, mid);
}

struct EdgeSeg {
    float dx0;
    float dx1;
    float dy;
    float thick;
    float lum;
    float feather;
};

struct EdgeCacheEntry {
    float span_w{0.0f};
    float wing_l{0.0f};
    float wing_r{0.0f};
    float thickness{0.0f};
    float roughness{0.0f};
    float step{0.0f};
    float dir{0.0f};
    float seed{0.0f};
    std::vector<EdgeSeg> segs;

    bool matches(float sw, float wl, float wr, float th, float rg, float st, float d, float sd) const {
        return std::abs(span_w - sw) < 0.5f && std::abs(wing_l - wl) < 0.5f &&
               std::abs(wing_r - wr) < 0.5f && std::abs(thickness - th) < 0.01f &&
               std::abs(roughness - rg) < 0.005f && std::abs(step - st) < 0.1f &&
               dir == d && seed == sd;
    }
};

const std::vector<EdgeSeg>& get_rough_edge_segs(float span_w, float wing_l, float wing_r,
                                                float thickness, float roughness,
                                                float step, float dir, float seed) {
    static std::array<EdgeCacheEntry, 8> cache{};
    static std::size_t next_slot = 0;

    for (const auto& entry : cache) {
        if (!entry.segs.empty() && entry.matches(span_w, wing_l, wing_r, thickness, roughness, step, dir, seed)) {
            return entry.segs;
        }
    }

    auto& dst = cache[next_slot];
    next_slot = (next_slot + 1) % cache.size();
    dst.span_w = span_w;
    dst.wing_l = wing_l;
    dst.wing_r = wing_r;
    dst.thickness = thickness;
    dst.roughness = roughness;
    dst.step = step;
    dst.dir = dir;
    dst.seed = seed;
    dst.segs.clear();

    const float body_end = span_w - wing_r;
    for (float sx = 0.0f; sx < span_w; sx += step) {
        const float sx_end = std::min(sx + step, span_w);
        float feather = 1.0f;
        if (sx < wing_l) feather = std::clamp(sx / wing_l, 0.0f, 1.0f);
        else if (sx > body_end) feather = std::clamp((span_w - sx) / wing_r, 0.0f, 1.0f);
        if (feather <= 0.01f) continue;

        const float n1 = smooth_noise(sx * 0.085f + seed);
        const float n2 = smooth_noise(sx * 0.19f + seed * 0.47f + 17.0f);
        const float jitter = (n1 - 0.5f) * 1.1f * roughness;
        const float thick = std::max(1.0f, thickness * (0.76f + 0.48f * n2));
        const float lum = 1.0f + (n1 - 0.5f) * 0.24f * roughness;
        const float dy = (dir >= 0.0f) ? jitter : (-thick + jitter);
        dst.segs.push_back({sx, sx_end, dy, thick, lum, feather});
    }
    return dst.segs;
}

void draw_banner_edge(ImDrawList* dl, float x0, float x1, float x2, float x3,
                      float edge_y, float dir, ImVec4 col, float base_alpha,
                      float thickness, float roughness, float seg_w, float seed) {
    if (thickness <= 0.01f || base_alpha <= 0.005f) return;
    if (roughness <= 0.01f) {
        const ImU32 mid = ImGui::ColorConvertFloat4ToU32({col.x, col.y, col.z, base_alpha});
        const ImU32 out = ImGui::ColorConvertFloat4ToU32({col.x, col.y, col.z, 0.0f});
        const float ey0 = (dir >= 0.0f) ? edge_y : (edge_y - thickness);
        const float ey1 = (dir >= 0.0f) ? (edge_y + thickness) : edge_y;
        draw_feathered_strip(dl, x0, x1, x2, x3, ey0, ey1, mid, out);
        return;
    }

    const float step = std::max(2.0f, seg_w);
    const float span_w = std::max(1.0f, x3 - x0);
    const float wing_l = std::max(1.0f, x1 - x0);
    const float wing_r = std::max(1.0f, x3 - x2);
    const auto& segs = get_rough_edge_segs(span_w, wing_l, wing_r, thickness, roughness, step, dir, seed);
    for (const auto& s : segs) {
        const ImU32 seg_col = ImGui::ColorConvertFloat4ToU32({
            std::clamp(col.x * s.lum, 0.0f, 1.0f),
            std::clamp(col.y * s.lum, 0.0f, 1.0f),
            std::clamp(col.z * s.lum, 0.0f, 1.0f),
            base_alpha * s.feather,
        });
        const float sy0 = edge_y + s.dy;
        dl->AddRectFilled({x0 + s.dx0, sy0}, {x0 + s.dx1, sy0 + s.thick}, seg_col);
    }
}

void draw_banner_glow(ImDrawList* dl, float x0, float x1, float x2, float x3,
                      float y0, float y1, float step, const BannerPalette& pal, float bg_a) {
    constexpr int kGlowSteps = 5;
    auto emit_glow = [&](float edge_y, float dir, ImVec4 col, float max_a) {
        if (max_a <= 0.005f) return;
        for (int i = 0; i < kGlowSteps; ++i) {
            const float t = 1.0f - static_cast<float>(i) / static_cast<float>(kGlowSteps);
            const float a = std::min(1.0f, bg_a * max_a * t * t);
            const ImU32 mid = ImGui::ColorConvertFloat4ToU32({col.x, col.y, col.z, a});
            const ImU32 out = ImGui::ColorConvertFloat4ToU32({col.x, col.y, col.z, 0.0f});
            const float gy0 = edge_y + dir * (static_cast<float>(i) * step);
            const float gy1 = edge_y + dir * (static_cast<float>(i + 1) * step);
            draw_feathered_strip(dl, x0, x1, x2, x3, std::min(gy0, gy1), std::max(gy0, gy1), mid, out);
        }
    };
    emit_glow(y0, -1.0f, pal.bevel_hi, pal.glow_top_a);
    emit_glow(y1, +1.0f, pal.bevel_lo, pal.glow_bot_a);
}

void draw_modern_banner(ImDrawList* dl, float center_x, float y0, float y1, float content_w, float alpha) {
    const float bg_a = config().bg_opacity * alpha;
    if (bg_a <= 0.005f) return;

    const BannerPalette pal = active_banner_palette();
    const float pad_x = pal.padding_x;
    const float wing_w = (pal.wing_ratio > 0.005f)
                             ? std::clamp(content_w * pal.wing_ratio, 32.0f, 180.0f)
                             : 0.0f;
    const float x1 = std::round(center_x - content_w * 0.5f - pad_x);
    const float x2 = std::round(center_x + content_w * 0.5f + pad_x);
    const float x0 = x1 - wing_w;
    const float x3 = x2 + wing_w;
    y0 = std::round(y0);
    y1 = std::round(y1);

    const ImU32 bg_mid = ImGui::ColorConvertFloat4ToU32({pal.fill.x, pal.fill.y, pal.fill.z, bg_a});
    if (wing_w <= 0.5f) {
        const ImDrawListFlags prev_flags = dl->Flags;
        if (pal.rounding <= 0.5f) dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        dl->AddRectFilled({x1, y0}, {x2, y1}, bg_mid, pal.rounding);
        dl->Flags = prev_flags;
        if (pal.border_thickness > 0.01f) {
            const float line_a = std::min(1.0f, bg_a * 0.92f);
            const ImU32 border_col = ImGui::ColorConvertFloat4ToU32({pal.bevel_hi.x, pal.bevel_hi.y, pal.bevel_hi.z, line_a});
            dl->AddRect({x1, y0}, {x2, y1}, border_col, pal.rounding, 0, pal.border_thickness);
        }
        return;
    }

    const ImU32 bg_out = ImGui::ColorConvertFloat4ToU32({pal.fill.x, pal.fill.y, pal.fill.z, 0.0f});
    draw_feathered_strip(dl, x0, x1, x2, x3, y0, y1, bg_mid, bg_out);

    if (pal.soft_feather) {
        draw_banner_glow(dl, x0, x1, x2, x3, y0, y1, 2.0f, pal, bg_a);
    }

    const float line_a = std::min(1.0f, bg_a * 0.92f);
    draw_banner_edge(dl, x0, x1, x2, x3, y0, +1.0f, pal.bevel_hi, line_a,
                     pal.border_thickness, pal.border_roughness, 2.0f, 0.0f);
    draw_banner_edge(dl, x0, x1, x2, x3, y1, -1.0f, pal.bevel_lo, line_a,
                     pal.border_thickness, pal.border_roughness, 2.0f, 91.0f);
}

void draw_retro_banner(ImDrawList* dl, float center_x, float y0, float y1, float content_w, float px_scale, float alpha) {
    const float bg_a = config().bg_opacity * alpha;
    if (bg_a <= 0.005f) return;

    const BannerPalette pal = active_banner_palette();
    const float s = px_scale;
    const float pad_x = pal.padding_x * 0.45f * s;
    const float wing_w = (pal.wing_ratio > 0.005f)
                             ? snap_px(std::clamp(content_w * pal.wing_ratio, 18.0f * s, 96.0f * s), s)
                             : 0.0f;
    const float x1 = snap_px(center_x - content_w * 0.5f - pad_x, s);
    const float x2 = snap_px(center_x + content_w * 0.5f + pad_x, s);
    const float x0 = x1 - wing_w;
    const float x3 = x2 + wing_w;
    y0 = snap_px(y0, s);
    y1 = snap_px(y1, s);

    const ImU32 outer_rim = ImGui::ColorConvertFloat4ToU32({0.01f, 0.01f, 0.01f, std::min(1.0f, bg_a * 1.15f)});
    const ImU32 outer_out = ImGui::ColorConvertFloat4ToU32({0.01f, 0.01f, 0.01f, 0.0f});
    const ImU32 fill_col = ImGui::ColorConvertFloat4ToU32({pal.fill.x, pal.fill.y, pal.fill.z, bg_a});
    const ImU32 fill_out = ImGui::ColorConvertFloat4ToU32({pal.fill.x, pal.fill.y, pal.fill.z, 0.0f});
    const ImU32 scan_col = ImGui::ColorConvertFloat4ToU32({0.0f, 0.0f, 0.0f, bg_a * pal.scanline_opacity});
    const ImU32 scan_out = ImGui::ColorConvertFloat4ToU32({0.0f, 0.0f, 0.0f, 0.0f});

    if (pal.soft_feather) {
        draw_banner_glow(dl, x0, x1, x2, x3, y0, y1, s, pal, bg_a);
    } else if (pal.border_thickness > 0.01f) {
        draw_feathered_strip(dl, x0, x1, x2, x3, y0 - s, y0, outer_rim, outer_out);
        draw_feathered_strip(dl, x0, x1, x2, x3, y1, y1 + s, outer_rim, outer_out);
    }
    draw_feathered_strip(dl, x0, x1, x2, x3, y0, y1, fill_col, fill_out);

    for (float sy = y0 + s; sy + s < y1; sy += 2.0f * s) {
        draw_feathered_strip(dl, x0, x1, x2, x3, sy, sy + s, scan_col, scan_out);
    }

    if (pal.border_thickness > 0.01f) {
        const float line_a = std::min(1.0f, bg_a * 1.10f);
        const float retro_thick = std::max(s, std::round(pal.border_thickness) * 1.0f);
        draw_banner_edge(dl, x0, x1, x2, x3, y0, +1.0f, pal.bevel_hi, line_a,
                         retro_thick, pal.border_roughness, std::max(2.0f, s), 0.0f);
        draw_banner_edge(dl, x0, x1, x2, x3, y1, -1.0f, pal.bevel_lo, line_a,
                         retro_thick, pal.border_roughness, std::max(2.0f, s), 91.0f);
    }
}

void apply_faux_italic_shear(ImDrawList* dl, int v0, int v1) noexcept {
    constexpr float kItalicShear = 0.20f;
    ImDrawVert* const vtx = dl->VtxBuffer.Data;
    for (int i = v0; i + 3 < v1; i += 4) {
        const float max_y = std::max({vtx[i].pos.y, vtx[i + 1].pos.y, vtx[i + 2].pos.y, vtx[i + 3].pos.y});
        for (int k = 0; k < 4; ++k) {
            vtx[i + k].pos.x += (max_y - vtx[i + k].pos.y) * kItalicShear;
        }
    }
}

void draw_modern_text(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImVec4 color,
                      std::string_view text, float wrap_w, TextStyle style) {
    if (text.empty() || color.w <= 0.005f) return;
    const char* b = text.data();
    const char* e = b + text.size();
    const float a = color.w;

    const ImU32 drop = ImGui::ColorConvertFloat4ToU32({0.0f, 0.0f, 0.0f, 0.58f * a});
    const ImU32 rim = ImGui::ColorConvertFloat4ToU32({0.0f, 0.0f, 0.0f, 0.90f * a});
    const ImU32 fg = ImGui::ColorConvertFloat4ToU32(color);

    const int all_v0 = dl->VtxBuffer.Size;
    dl->AddText(font, size, {pos.x + 2.0f, pos.y + 2.0f}, drop, b, e, wrap_w);
    if (style.faux_bold) dl->AddText(font, size, {pos.x + 3.0f, pos.y + 2.0f}, drop, b, e, wrap_w);
    for (const ImVec2& off : kRimOffsets) {
        dl->AddText(font, size, {pos.x + off.x, pos.y + off.y}, rim, b, e, wrap_w);
        if (style.faux_bold) dl->AddText(font, size, {pos.x + off.x + 1.0f, pos.y + off.y}, rim, b, e, wrap_w);
    }
    const int v0 = dl->VtxBuffer.Size;
    dl->AddText(font, size, pos, fg, b, e, wrap_w);
    if (style.faux_bold) {
        dl->AddText(font, size, {pos.x + 1.0f, pos.y}, fg, b, e, wrap_w);
    }
    const int v1 = dl->VtxBuffer.Size;
    if (style.faux_italic && v1 > all_v0) {
        apply_faux_italic_shear(dl, all_v0, v1);
    }

    if (config().text_weathering && v1 > v0) {
        ImDrawVert* const vtx = dl->VtxBuffer.Data;
        struct ScratchRect {
            float x0, y0, x1, y1;
        };
        std::vector<ScratchRect> scratches;
        scratches.reserve(static_cast<std::size_t>((v1 - v0) / 16 + 4));
        for (int i = v0; i + 3 < v1; i += 4) {
            const std::uint32_t h = static_cast<std::uint32_t>(i * 2654435761u);
            for (int k = 0; k < 4; ++k) {
                const std::uint32_t kh = h ^ static_cast<std::uint32_t>(k * 0x9e3779b9u);
                const float mul = 0.72f + 0.28f * static_cast<float>(kh & 0xFFu) / 255.0f;
                const std::uint32_t c = vtx[i + k].col;
                const std::uint32_t na = static_cast<std::uint32_t>(static_cast<float>((c >> 24) & 0xFFu) * mul);
                vtx[i + k].col = (c & 0x00FFFFFFu) | (na << 24);
            }
            if ((h & 3u) == 0u) {
                const float gx0 = vtx[i].pos.x;
                const float gy0 = vtx[i].pos.y;
                const float gx1 = vtx[i + 2].pos.x;
                const float gy1 = vtx[i + 2].pos.y;
                const float gw = gx1 - gx0;
                const float gh = gy1 - gy0;
                if (gw > 3.0f && gh > 6.0f) {
                    const float ny = gy0 + gh * (0.20f + 0.60f * static_cast<float>((h >> 8) & 0xFFu) / 255.0f);
                    const float nx = gx0 + gw * (0.15f + 0.45f * static_cast<float>((h >> 16) & 0xFFu) / 255.0f);
                    const float nw = std::max(1.5f, gw * 0.35f);
                    scratches.push_back({nx, ny, nx + nw, ny + 1.5f});
                }
            }
        }
        if (!scratches.empty()) {
            const ImU32 scratch_col = ImGui::ColorConvertFloat4ToU32({0.04f, 0.04f, 0.04f, 0.72f * a});
            for (const auto& r : scratches) {
                dl->AddRectFilled({r.x0, r.y0}, {r.x1, r.y1}, scratch_col);
            }
        }
    }
}

void emit_scaled_pass(ImDrawList* dl, ImFont* font, ImVec2 origin, float px_scale, ImU32 col_top, ImU32 col_bot,
                      const char* b, const char* e, float unscaled_wrap_w, bool faux_italic) {
    const int v0 = dl->VtxBuffer.Size;
    dl->AddText(font, kRetroBasePx, origin, col_top, b, e, unscaled_wrap_w);
    const int v1 = dl->VtxBuffer.Size;

    ImDrawVert* vtx = dl->VtxBuffer.Data;
    for (int i = v0; i < v1; ++i) {
        vtx[i].pos.x = std::round(origin.x + (vtx[i].pos.x - origin.x) * px_scale);
        vtx[i].pos.y = std::round(origin.y + (vtx[i].pos.y - origin.y) * px_scale);
    }
    if (faux_italic && v1 > v0) {
        apply_faux_italic_shear(dl, v0, v1);
    }
    if (col_top != col_bot) {
        for (int i = v0; i + 3 < v1; i += 4) {
            const float min_y = std::min({vtx[i].pos.y, vtx[i + 1].pos.y, vtx[i + 2].pos.y, vtx[i + 3].pos.y});
            const float max_y = std::max({vtx[i].pos.y, vtx[i + 1].pos.y, vtx[i + 2].pos.y, vtx[i + 3].pos.y});
            const float mid_y = (min_y + max_y) * 0.5f;
            for (int k = 0; k < 4; ++k) {
                vtx[i + k].col = (vtx[i + k].pos.y <= mid_y) ? col_top : col_bot;
            }
        }
    }
}

void draw_retro_text(ImDrawList* dl, ImFont* font, float px_scale, ImVec2 pos, ImVec4 color,
                     std::string_view text, float wrap_w, TextStyle style) {
    if (text.empty() || color.w <= 0.005f) return;
    const char* b = text.data();
    const char* e = b + text.size();
    const float a = color.w;
    const float s = px_scale;
    const float uw = (wrap_w > 0.0f) ? (wrap_w / px_scale) : 0.0f;

    pos.x = snap_px(pos.x, s);
    pos.y = snap_px(pos.y, s);

    const ImVec4 hi{
        std::min(1.0f, color.x * 1.12f + 0.05f),
        std::min(1.0f, color.y * 1.12f + 0.05f),
        std::min(1.0f, color.z * 1.12f + 0.05f),
        a,
    };
    const ImVec4 lo{color.x * 0.58f, color.y * 0.58f, color.z * 0.58f, a};

    const ImU32 drop = ImGui::ColorConvertFloat4ToU32({0.0f, 0.0f, 0.0f, 0.78f * a});
    const ImU32 rim = ImGui::ColorConvertFloat4ToU32({0.01f, 0.01f, 0.01f, 0.96f * a});
    const ImU32 col_top = ImGui::ColorConvertFloat4ToU32(hi);
    const ImU32 col_bot = ImGui::ColorConvertFloat4ToU32(lo);

    emit_scaled_pass(dl, font, {pos.x + 2.0f * s, pos.y + 2.0f * s}, s, drop, drop, b, e, uw, style.faux_italic);
    if (style.faux_bold) {
        emit_scaled_pass(dl, font, {pos.x + 3.0f * s, pos.y + 2.0f * s}, s, drop, drop, b, e, uw, style.faux_italic);
    }
    for (const ImVec2& off : kRimOffsets) {
        emit_scaled_pass(dl, font, {pos.x + off.x * s, pos.y + off.y * s}, s, rim, rim, b, e, uw, style.faux_italic);
        if (style.faux_bold) {
            emit_scaled_pass(dl, font, {pos.x + (off.x + 1.0f) * s, pos.y + off.y * s}, s, rim, rim, b, e, uw, style.faux_italic);
        }
    }
    emit_scaled_pass(dl, font, pos, s, col_top, col_bot, b, e, uw, style.faux_italic);
    if (style.faux_bold) {
        emit_scaled_pass(dl, font, {pos.x + s, pos.y}, s, col_top, col_bot, b, e, uw, style.faux_italic);
    }
}

} // namespace

BannerPalette active_banner_palette() {
    const auto& cfg = config();
    struct CachedColor {
        std::string hex;
        ImVec4 vec;
        const ImVec4& get(const std::string& src) {
            if (hex != src) {
                hex = src;
                vec = parse_hex_vec4(hex, vec);
            }
            return vec;
        }
    };
    struct Cache {
        CachedColor bg{{}, {0.063f, 0.071f, 0.078f, 1.0f}};
        CachedColor top{{}, {0.227f, 0.247f, 0.271f, 1.0f}};
        CachedColor bot{{}, {0.227f, 0.247f, 0.271f, 1.0f}};
        CachedColor text{{}, {0.949f, 0.929f, 0.894f, 1.0f}};
        CachedColor cc{{}, {0.722f, 0.737f, 0.769f, 1.0f}};
        CachedColor source{{}, {0.620f, 0.620f, 0.620f, 1.0f}};
        CachedColor hud{{}, {0.902f, 0.761f, 0.353f, 1.0f}};
    };
    static Cache c;
    return {
        c.bg.get(cfg.banner_bg),
        c.top.get(cfg.banner_border_top),
        c.bot.get(cfg.banner_border_bot),
        c.text.get(cfg.text_color),
        c.cc.get(cfg.cc_color),
        c.source.get(cfg.source_color),
        c.hud.get(cfg.hud_color),
        cfg.banner_glow,
        cfg.banner_glow * 0.43f,
        cfg.banner_soft_edges,
        cfg.border_thickness,
        cfg.border_roughness,
        cfg.banner_padding_x,
        cfg.banner_padding_y,
        cfg.banner_wing_ratio,
        cfg.banner_rounding,
        cfg.banner_scanline_opacity,
    };
}

void draw_styled_banner(ImDrawList* dl, bool retro, float center_x, float y0, float y1,
                        float content_w, float px_scale, float alpha) {
    if (retro) draw_retro_banner(dl, center_x, y0, y1, content_w, px_scale, alpha);
    else draw_modern_banner(dl, center_x, y0, y1, content_w, alpha);
}

void draw_styled_text(ImDrawList* dl, bool retro, ImFont* font, float font_px, float px_scale,
                      ImVec2 pos, ImVec4 color, std::string_view text, float wrap_w, TextStyle style) {
    if (retro) draw_retro_text(dl, font, px_scale, pos, color, text, wrap_w, style);
    else draw_modern_text(dl, font, font_px, pos, color, text, wrap_w, style);
}

} // namespace retrocc::overlay_detail
