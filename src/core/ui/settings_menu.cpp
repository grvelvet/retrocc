#include "overlay_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "retrocc/config.hpp"
#include "retrocc/log.hpp"
#include "retrocc/subtitle_manager.hpp"
#include "retrocc/util.hpp"

namespace retrocc::overlay_detail {

namespace {

std::string format_profile_label(std::string_view raw, bool ru) {
    if (raw.empty()) return ru ? "Игра" : "Game";
    std::string out;
    out.reserve(raw.size());
    bool cap_next = true;
    for (unsigned char ch : raw) {
        if (ch == '_' || ch == '-') {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            cap_next = true;
        } else {
            out.push_back(static_cast<char>(cap_next ? std::toupper(ch) : ch));
            cap_next = false;
        }
    }
    return out.empty() ? (ru ? std::string("Игра") : std::string("Game")) : out;
}

bool begin_kv_table(const char* id, float label_w) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit)) {
        return false;
    }
    ImGui::TableSetupColumn("##lbl", ImGuiTableColumnFlags_WidthFixed, label_w);
    ImGui::TableSetupColumn("##ctrl", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

void kv_label(const char* label) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored({0.84f, 0.82f, 0.78f, 0.98f}, "%s", label);
    ImGui::TableNextColumn();
}

bool kv_checkbox(const char* id, const char* label, bool* v) {
    kv_label(label);
    return ImGui::Checkbox(id, v);
}

float kv_combo_w(const char* items_nul) {
    float max_w = 0.0f;
    for (const char* p = items_nul; *p; p += std::strlen(p) + 1) {
        max_w = std::max(max_w, ImGui::CalcTextSize(p).x);
    }
    const float w = max_w + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.5f;
    return std::min(ImGui::GetContentRegionAvail().x, std::ceil(w));
}

bool kv_slider_float(const char* id, const char* label, float* v, float lo, float hi, const char* fmt, float ui_s) {
    bool changed = false;
    kv_label(label);
    ImGui::PushID(id);
    const float input_w = std::round(62.0f * ui_s);
    const float gap = std::round(6.0f * ui_s);
    const float row_w = std::min(ImGui::GetContentRegionAvail().x, std::round(200.0f * ui_s));
    const float sld_w = std::max(std::round(80.0f * ui_s), row_w - input_w - gap);
    ImGui::SetNextItemWidth(sld_w);
    if (ImGui::SliderFloat("##sld", v, lo, hi, "", ImGuiSliderFlags_AlwaysClamp)) changed = true;
    ImGui::SameLine(0.0f, gap);
    ImGui::SetNextItemWidth(input_w);
    if (ImGui::InputFloat("##in", v, 0.0f, 0.0f, fmt, ImGuiInputTextFlags_CharsDecimal)) {
        *v = std::clamp(*v, lo, hi);
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

bool kv_slider_int(const char* id, const char* label, int* v, int lo, int hi, float ui_s) {
    bool changed = false;
    kv_label(label);
    ImGui::PushID(id);
    const float input_w = std::round(62.0f * ui_s);
    const float gap = std::round(6.0f * ui_s);
    const float row_w = std::min(ImGui::GetContentRegionAvail().x, std::round(200.0f * ui_s));
    const float sld_w = std::max(std::round(80.0f * ui_s), row_w - input_w - gap);
    ImGui::SetNextItemWidth(sld_w);
    if (ImGui::SliderInt("##sld", v, lo, hi, "", ImGuiSliderFlags_AlwaysClamp)) changed = true;
    ImGui::SameLine(0.0f, gap);
    ImGui::SetNextItemWidth(input_w);
    if (ImGui::InputInt("##in", v, 0, 0, ImGuiInputTextFlags_CharsDecimal)) {
        *v = std::clamp(*v, lo, hi);
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

bool kv_color_hex(const char* id, const char* label, std::string& hex, float dr, float dg, float db, float ui_s) {
    bool changed = false;
    float col[3]{dr, dg, db};
    if (const auto c = parse_hex_rgb(hex)) {
        col[0] = c->r;
        col[1] = c->g;
        col[2] = c->b;
    }
    kv_label(label);
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, {1.0f, 1.0f, 1.0f, 0.42f});
    if (ImGui::ColorEdit3("##swatch", col, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoInputs)) {
        auto to_byte = [](float f) {
            return static_cast<unsigned>(std::clamp(std::lround(f * 255.0f), 0L, 255L));
        };
        char buf[16];
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", to_byte(col[0]), to_byte(col[1]), to_byte(col[2]));
        hex = buf;
        changed = true;
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::SameLine(0.0f, std::round(6.0f * ui_s));
    ImGui::SetNextItemWidth(std::round(92.0f * ui_s));
    char hex_buf[16];
    std::snprintf(hex_buf, sizeof(hex_buf), "%s", hex.c_str());
    ImGui::InputText("##hex", hex_buf, sizeof(hex_buf), ImGuiInputTextFlags_ReadOnly);
    ImGui::PopID();
    return changed;
}

void same_line_right(float right_w, float ui_s) {
    const float target_x = ImGui::GetWindowContentRegionMax().x - right_w;
    if (target_x > ImGui::GetCursorPosX() + std::round(12.0f * ui_s)) {
        ImGui::SameLine(target_x);
    } else {
        ImGui::SameLine();
    }
}

bool collapsible_section(const char* label, bool default_open) {
    ImGui::Spacing();
    const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth |
                                     (default_open ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
    return ImGui::CollapsingHeader(label, flags);
}

} // namespace

void draw_settings_menu(bool& show_menu, bool& preview_enabled, int& active_tab,
                        const std::vector<std::string>& cached_langs,
                        SubtitleManager* toast_sink, const std::function<void()>& on_reload,
                        ImFont* ui_font) {
    const bool ru = (config().ui_lang == "ru");
    auto tr = [ru](const char* en, const char* r) -> const char* { return ru ? r : en; };

    const BannerPalette pal = active_banner_palette();
    const ImVec4 win_bg{std::clamp(pal.fill.x * 0.92f, 0.045f, 0.12f),
                        std::clamp(pal.fill.y * 0.92f, 0.050f, 0.13f),
                        std::clamp(pal.fill.z * 0.92f, 0.058f, 0.15f), 0.96f};
    const ImVec4 hdr_bg{std::min(1.0f, win_bg.x + 0.068f), std::min(1.0f, win_bg.y + 0.072f),
                        std::min(1.0f, win_bg.z + 0.082f), 1.0f};
    const ImVec4 hdr_hi{std::min(1.0f, hdr_bg.x + 0.050f), std::min(1.0f, hdr_bg.y + 0.050f),
                        std::min(1.0f, hdr_bg.z + 0.055f), 1.0f};
    const ImVec4 ctrl_bg{std::min(1.0f, win_bg.x + 0.058f), std::min(1.0f, win_bg.y + 0.060f),
                         std::min(1.0f, win_bg.z + 0.068f), 1.0f};
    const ImVec4 ctrl_hi{std::min(1.0f, ctrl_bg.x + 0.070f), std::min(1.0f, ctrl_bg.y + 0.070f),
                         std::min(1.0f, ctrl_bg.z + 0.075f), 1.0f};
    const ImVec4 accent{pal.hud.x * 0.86f, pal.hud.y * 0.84f, pal.hud.z * 0.90f, 0.94f};
    const ImVec4 accent_hi{std::min(1.0f, pal.hud.x), std::min(1.0f, pal.hud.y), std::min(1.0f, pal.hud.z), 1.0f};
    const float acc_lum = 0.299f * accent.x + 0.587f * accent.y + 0.114f * accent.z;
    const ImVec4 on_accent = (acc_lum > 0.45f) ? ImVec4{0.06f, 0.06f, 0.08f, 1.0f} : ImVec4{0.96f, 0.95f, 0.92f, 1.0f};
    // Two-tier divider hierarchy: subtle structural hairlines and one accent line under tabs.
    const ImVec4 border_col{1.0f, 1.0f, 1.0f, 0.10f};

    if (ui_font) ImGui::PushFont(ui_font);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, win_bg);              // 1
    ImGui::PushStyleColor(ImGuiCol_TitleBg, hdr_bg);               // 2
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, hdr_hi);         // 3
    ImGui::PushStyleColor(ImGuiCol_Border, border_col);            // 4
    ImGui::PushStyleColor(ImGuiCol_Separator, border_col);         // 5
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ctrl_bg);              // 6
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ctrl_hi);       // 7
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ctrl_hi);        // 8
    ImGui::PushStyleColor(ImGuiCol_Tab, ctrl_bg);                  // 9
    ImGui::PushStyleColor(ImGuiCol_TabHovered, accent);            // 10
    ImGui::PushStyleColor(ImGuiCol_TabSelected, accent);           // 11
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, accent);            // 12
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, accent_hi);   // 13
    ImGui::PushStyleColor(ImGuiCol_CheckMark, accent_hi);          // 14
    ImGui::PushStyleColor(ImGuiCol_Button, ctrl_bg);               // 15
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ctrl_hi);        // 16
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, accent);          // 17
    ImGui::PushStyleColor(ImGuiCol_Header, hdr_bg);                // 18
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, hdr_hi);         // 19
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, hdr_hi);          // 20
    ImGui::PushStyleColor(ImGuiCol_Text, {0.94f, 0.92f, 0.88f, 1.0f}); // 21

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float ui_s = std::clamp(disp.y / 1080.0f, 1.0f, 1.6f);
    auto px = [ui_s](float v) { return std::round(v * ui_s); };
    const float label_w = px(235.0f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(6.0f));          // 1
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, px(4.0f));           // 2
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, px(3.0f));            // 3
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, px(4.0f));             // 4
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(16.0f), px(12.0f)}); // 5
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {px(8.0f), px(4.0f)});    // 6
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {px(8.0f), px(5.0f)});     // 7
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {px(6.0f), px(2.5f)});     // 8

    const float max_w = std::max(520.0f, disp.x - 32.0f);
    const float max_h = std::max(360.0f, disp.y - 32.0f);
    ImGui::SetNextWindowSize({std::min(px(660.0f), max_w), std::min(px(520.0f), max_h)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({std::min(px(520.0f), max_w), std::min(px(360.0f), max_h)},
                                        {max_w, max_h});

    const auto& pv = pack_version();
    const std::string title = pv.empty()
        ? std::format("RetroCC v{} — {}###RetroCCSettings", engine_version(),
                      tr("Settings (F8)", "Настройки (F8)"))
        : std::format("RetroCC v{} | Pack v{} — {}###RetroCCSettings", engine_version(), pv,
                      tr("Settings (F8)", "Настройки (F8)"));

    if (ImGui::Begin(title.c_str(), &show_menu, ImGuiWindowFlags_NoCollapse)) {
        auto& mcfg = mutable_config();
        const float footer_h = ImGui::GetFrameHeightWithSpacing() + px(12.0f);

        if (ImGui::BeginTabBar("##retrocc_tabs")) {
            auto begin_tab = [&](const char* label, int idx) -> bool {
                const bool is_sel = (active_tab == idx);
                if (is_sel) ImGui::PushStyleColor(ImGuiCol_Text, on_accent);
                const bool open = ImGui::BeginTabItem(label);
                if (is_sel) ImGui::PopStyleColor();
                if (open) active_tab = idx;
                return open;
            };

            // ================= TAB 1: SUBTITLES =================
            if (begin_tab(tr("Subtitles", "Субтитры"), 0)) {
                if (ImGui::BeginChild("##sub_scroll", {0.0f, -footer_h}, ImGuiChildFlags_None)) {
                    if (collapsible_section(tr("Subtitles", "Субтитры"), true)) {
                        if (begin_kv_table("##kv_sub_main", label_w)) {
                            kv_checkbox("##en_sub", tr("Enable subtitles", "Включить субтитры"), &mcfg.enable_subtitles);
                            if (!cached_langs.empty()) {
                                kv_label(tr("Subtitle language", "Язык субтитров"));
                                float lang_max = 0.0f;
                                for (const auto& l : cached_langs) lang_max = std::max(lang_max, ImGui::CalcTextSize(l.c_str()).x);
                                const float lang_w = std::min(ImGui::GetContentRegionAvail().x,
                                                              std::max(px(90.0f), std::ceil(lang_max + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.5f)));
                                ImGui::SetNextItemWidth(lang_w);
                                if (ImGui::BeginCombo("##lang", mcfg.lang.c_str())) {
                                    for (const auto& l : cached_langs) {
                                        const bool sel = (l == mcfg.lang);
                                        if (ImGui::Selectable(l.c_str(), sel) && !sel) {
                                            mcfg.lang = l;
                                            save_config(retrocc_dir() / "config.ini");
                                            if (on_reload) on_reload();
                                        }
                                        if (sel) ImGui::SetItemDefaultFocus();
                                    }
                                    ImGui::EndCombo();
                                }
                            }
                            {
                                kv_label(tr("Menu language", "Язык меню"));
                                int ui_idx = ru ? 1 : 0;
                                const char* ui_labels = "English\0Русский\0";
                                ImGui::SetNextItemWidth(kv_combo_w(ui_labels));
                                if (ImGui::Combo("##ui_lang", &ui_idx, ui_labels)) {
                                    mcfg.ui_lang = (ui_idx == 1) ? "ru" : "en";
                                }
                            }
                            kv_checkbox("##spk", tr("Speaker names", "Имена говорящих"), &mcfg.show_speaker);
                            kv_checkbox("##src", tr("Line source", "Источник реплики"), &mcfg.show_quote_sources);
                            kv_checkbox("##npc", tr("Enemy barks", "Выкрики врагов"), &mcfg.enable_enemies);
                            kv_checkbox("##ann", tr("Announcer", "Диктор"), &mcfg.enable_announcer);
                            kv_slider_int("tail_ms", tr("Subtitle hold (ms)", "Удержание субтитра"), &mcfg.ttl_tail_ms, 0, 5000, ui_s);
                            ImGui::EndTable();
                        }
                    }

                    if (collapsible_section(tr("Sound effects & audio", "Звуки и аудио"), true)) {
                        if (begin_kv_table("##kv_sub_audio", label_w)) {
                            kv_checkbox("##en_cc", tr("Sound effects", "Звуковые эффекты"), &mcfg.enable_cc);
                            if (mcfg.enable_cc) {
                                kv_label(tr("Effects position", "Расположение эффектов"));
                                const char* cc_opts[] = {"inline", "top_center", "top_left", "top_right"};
                                const char* cc_labels = ru
                                                            ? "Снизу\0Сверху по центру\0Сверху слева\0Сверху справа\0"
                                                            : "Bottom\0Top center\0Top left\0Top right\0";
                                int cc_idx = 0;
                                for (int i = 0; i < 4; ++i) {
                                    if (mcfg.cc_position == cc_opts[i]) {
                                        cc_idx = i;
                                        break;
                                    }
                                }
                                ImGui::SetNextItemWidth(kv_combo_w(cc_labels));
                                if (ImGui::Combo("##cc_pos", &cc_idx, cc_labels)) {
                                    mcfg.cc_position = cc_opts[cc_idx];
                                }
                            }
                            kv_checkbox("##hud_pk", tr("Item pickups", "Подбор предметов"), &mcfg.enable_hud_pickups);
                            kv_checkbox("##clr_stop", tr("Hide when sound stops", "Скрывать при остановке звука"), &mcfg.clear_on_audio_stop);
                            {
                                kv_label(tr("Maximum distance", "Максимальная дистанция"));
                                const float dist_step = (mcfg.max_audio_distance < 100.0f) ? 5.0f
                                                        : (mcfg.max_audio_distance < 500.0f) ? 25.0f
                                                                                           : 100.0f;
                                const float dist_fast = (mcfg.max_audio_distance < 100.0f) ? 25.0f
                                                        : (mcfg.max_audio_distance < 500.0f) ? 100.0f
                                                                                           : 500.0f;
                                ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, px(120.0f)));
                                if (ImGui::InputFloat("##max_dist", &mcfg.max_audio_distance, dist_step, dist_fast, "%.0f")) {
                                    mcfg.max_audio_distance = std::clamp(mcfg.max_audio_distance, 0.0f, 1000000.0f);
                                }
                            }
                            if (mcfg.max_audio_distance > 0.0f) {
                                kv_checkbox("##dist_fade", tr("Distance fade", "Затухание вдали"), &mcfg.distance_fade);
                            }
                            ImGui::EndTable();
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }

            // ================= TAB 2: APPEARANCE =================
            if (begin_tab(tr("Appearance", "Внешний вид"), 1)) {
                if (ImGui::BeginChild("##app_scroll", {0.0f, -footer_h}, ImGuiChildFlags_None)) {
                    auto on_visual_edit = [&]() {
                        if (mcfg.theme_mode != "custom") {
                            mcfg.custom_use_game_hooks = (mcfg.theme_mode == "game");
                            mcfg.theme_mode = "custom";
                        }
                    };

                    if (collapsible_section(tr("Theme", "Тема оформления"), true)) {
                        const bool has_game = has_game_preset();
                        const std::string game_lbl = format_profile_label(mcfg.profile, ru);
                        ImGui::Indent(px(6.0f));
                        if (has_game) {
                            if (ImGui::RadioButton(game_lbl.c_str(), mcfg.theme_mode == "game")) {
                                apply_theme_mode("game");
                            }
                            ImGui::SameLine(0.0f, px(16.0f));
                        }
                        if (ImGui::RadioButton(tr("Custom", "Своя"), mcfg.theme_mode == "custom")) {
                            on_visual_edit();
                        }
                        ImGui::SameLine(0.0f, px(16.0f));
                        ImGui::PushStyleColor(ImGuiCol_Text, {0.64f, 0.66f, 0.69f, 1.0f});
                        if (ImGui::RadioButton(tr("Default (debug)", "Стандартная (отладка)"), mcfg.theme_mode == "default")) {
                            apply_theme_mode("default");
                        }
                        ImGui::PopStyleColor();
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", tr("Used for debugging and porting",
                                                       "Используется при отладке и портировании"));
                        }

                        if (mcfg.theme_mode == "custom") {
                            ImGui::Spacing();
                            if (has_game) {
                                const std::string reset_game = std::format("{} {}", tr("Reset to", "Сбросить к"), game_lbl);
                                if (ImGui::Button(reset_game.c_str())) {
                                    copy_visual_appearance(mcfg, game_preset_config());
                                    mcfg.custom_use_game_hooks = true;
                                }
                                ImGui::SameLine();
                            }
                            if (ImGui::Button(tr("Reset to default", "Сбросить к стандартной"))) {
                                copy_visual_appearance(mcfg, default_config());
                                mcfg.custom_use_game_hooks = false;
                            }
                        }
                        ImGui::Unindent(px(6.0f));
                    }

                    if (collapsible_section(tr("Text & layout", "Шрифт и позиция"), true)) {
                        if (begin_kv_table("##kv_typo", label_w)) {
                            kv_checkbox("##prev", tr("Preview", "Предпросмотр"), &preview_enabled);
                            bool retro_px = (mcfg.style == SubStyle::Retro);
                            if (kv_checkbox("##retro", tr("Retro style", "Ретро-стиль"), &retro_px)) {
                                mcfg.style = retro_px ? SubStyle::Retro : SubStyle::Modern;
                                on_visual_edit();
                            }
                            if (kv_slider_float("fscale", tr("Font scale", "Масштаб шрифта"), &mcfg.font_scale, 0.5f, 3.0f, "%.2f", ui_s)) on_visual_edit();
                            if (kv_slider_float("gy", tr("Gameplay height", "Высота в игре"), &mcfg.gameplay_y, 0.40f, 0.98f, "%.2f", ui_s)) on_visual_edit();
                            if (kv_slider_float("my", tr("Cutscene height", "Высота в роликах"), &mcfg.movie_y, 0.40f, 0.98f, "%.2f", ui_s)) on_visual_edit();
                            kv_slider_int("mlines", tr("Maximum lines", "Максимум реплик"), &mcfg.max_lines, 1, 10, ui_s);
                            kv_slider_int("mrows", tr("Maximum rows (0 = unlimited)", "Максимум строк (0 = без лимита)"), &mcfg.max_wrapped_lines, 0, 20, ui_s);
                            {
                                kv_label(tr("Alignment", "Выравнивание"));
                                const char* align_opts[] = {"center", "left"};
                                const char* align_labels = ru ? "По центру\0По левому краю\0" : "Center\0Left\0";
                                int align_idx = (mcfg.text_align == "left") ? 1 : 0;
                                ImGui::SetNextItemWidth(kv_combo_w(align_labels));
                                if (ImGui::Combo("##align", &align_idx, align_labels)) {
                                    mcfg.text_align = align_opts[align_idx];
                                    on_visual_edit();
                                }
                            }
                            if (kv_slider_float("topac", tr("Text opacity", "Прозрачность текста"), &mcfg.text_opacity, 0.10f, 1.00f, "%.2f", ui_s)) on_visual_edit();
                            if (kv_checkbox("##slide", tr("Slide animation", "Плавное появление"), &mcfg.slide_animation)) on_visual_edit();
                            if (kv_checkbox("##wthr", tr("Weathered text", "Потёртый текст"), &mcfg.text_weathering)) on_visual_edit();
                            ImGui::EndTable();
                        }
                    }

                    const bool has_wings = (mcfg.banner_wing_ratio > 0.005f) || (mcfg.style == SubStyle::Retro);
                    if (collapsible_section(tr("Subtitle background", "Фон субтитров"), false)) {
                        if (begin_kv_table("##kv_banner", label_w)) {
                            if (kv_slider_float("bgop", tr("Background opacity", "Прозрачность фона"), &mcfg.bg_opacity, 0.0f, 1.0f, "%.2f", ui_s)) on_visual_edit();
                            if (kv_slider_float("px", tr("Horizontal padding", "Отступ по горизонтали"), &mcfg.banner_padding_x, 4.0f, 64.0f, "%.0f", ui_s)) on_visual_edit();
                            if (kv_slider_float("py", tr("Vertical padding", "Отступ по вертикали"), &mcfg.banner_padding_y, 2.0f, 32.0f, "%.0f", ui_s)) on_visual_edit();
                            if (kv_slider_float("mw", tr("Max width", "Макс. ширина"), &mcfg.banner_max_width, 0.50f, 1.60f, "%.2f", ui_s)) on_visual_edit();
                            if (kv_slider_float("bwid", tr("Border width", "Толщина рамки"), &mcfg.border_thickness, 0.0f, 4.0f, "%.1f", ui_s)) on_visual_edit();
                            if (kv_checkbox("##soft", tr("Soft edges", "Мягкие края"), &mcfg.banner_soft_edges)) on_visual_edit();
                            if (mcfg.banner_soft_edges || has_wings) {
                                if (kv_slider_float("wing", tr("Side wings", "Боковые поля"), &mcfg.banner_wing_ratio, 0.0f, 0.6f, "%.2f", ui_s)) on_visual_edit();
                            }
                            if (mcfg.style == SubStyle::Modern && !mcfg.banner_soft_edges && mcfg.banner_wing_ratio <= 0.005f) {
                                if (kv_slider_float("rnd", tr("Rounding", "Скругление"), &mcfg.banner_rounding, 0.0f, 16.0f, "%.0f", ui_s)) on_visual_edit();
                            }
                            if (mcfg.border_thickness > 0.01f && has_wings) {
                                if (kv_slider_float("brgh", tr("Border roughness", "Неровность рамки"), &mcfg.border_roughness, 0.0f, 1.0f, "%.2f", ui_s)) on_visual_edit();
                            }
                            if (mcfg.banner_soft_edges) {
                                if (kv_slider_float("glow", tr("Outer glow", "Свечение краёв"), &mcfg.banner_glow, 0.0f, 1.0f, "%.2f", ui_s)) on_visual_edit();
                            }
                            if (mcfg.style == SubStyle::Retro) {
                                if (kv_slider_float("scan", tr("Scanlines", "Сканлайны"), &mcfg.banner_scanline_opacity, 0.0f, 1.0f, "%.2f", ui_s)) on_visual_edit();
                            }
                            ImGui::EndTable();
                        }
                    }

                    if (collapsible_section(tr("Colors", "Цвета"), false)) {
                        if (begin_kv_table("##kv_colors", label_w)) {
                            if (kv_color_hex("c_txt", tr("Text", "Текст"), mcfg.text_color, 0.95f, 0.93f, 0.89f, ui_s)) on_visual_edit();
                            if (kv_color_hex("c_cc", tr("Sound effects", "Звуковые эффекты"), mcfg.cc_color, 0.72f, 0.74f, 0.77f, ui_s)) on_visual_edit();
                            if (kv_color_hex("c_src", tr("Source", "Источник"), mcfg.source_color, 0.62f, 0.62f, 0.62f, ui_s)) on_visual_edit();
                            if (kv_color_hex("c_hud", tr("Headers", "Заголовки"), mcfg.hud_color, 0.90f, 0.76f, 0.35f, ui_s)) on_visual_edit();
                            if (kv_color_hex("c_bg", tr("Background color", "Цвет фона"), mcfg.banner_bg, 0.06f, 0.07f, 0.08f, ui_s)) on_visual_edit();
                            if (mcfg.border_thickness > 0.01f) {
                                if (kv_color_hex("c_bt", tr("Top border", "Верх рамки"), mcfg.banner_border_top, 0.23f, 0.25f, 0.27f, ui_s)) on_visual_edit();
                                if (has_wings) {
                                    if (kv_color_hex("c_bb", tr("Bottom border", "Низ рамки"), mcfg.banner_border_bot, 0.23f, 0.25f, 0.27f, ui_s)) on_visual_edit();
                                }
                            }
                            ImGui::EndTable();
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }

            // ================= TAB 3: AUDIO LOG / DIAGNOSTICS =================
            if (begin_tab(tr("Audio Log", "Диагностика звука"), 2)) {
                static int filter_idx = 0; // 0 = All, 1 = Matched, 2 = Missed
                static char search_buf[64]{};

                ImGui::Spacing();
                ImGui::Checkbox(tr("Log unmatched audio", "Лог неизвестных звуков"), &mcfg.log_unmatched_crc);
                if (toast_sink) {
                    const auto& recent = toast_sink->recent_audio();
                    ImGui::SameLine();
                    ImGui::TextDisabled("(%zu)", recent.size());
                }

                // Right-aligned cursor mode + Reload (F10)
                {
                    const char* reload_lbl = tr("Reload (F10)", "Перезагрузить (F10)");
                    const float rel_w = on_reload ? (ImGui::CalcTextSize(reload_lbl).x + px(20.0f)) : 0.0f;
                    const float cur_w = px(128.0f);
                    const char* cur_title = tr("Cursor", "Курсор");
                    const float gap = px(6.0f);
                    const float right_w = ImGui::CalcTextSize(cur_title).x + gap + cur_w + (on_reload ? (px(8.0f) + rel_w) : 0.0f);
                    same_line_right(right_w, ui_s);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextDisabled("%s", cur_title);
                    ImGui::SameLine(0.0f, gap);
                    const char* cur_opts[] = {"auto", "system", "software"};
                    const char* cur_labels = ru ? "Авто\0Системный\0Программный\0" : "Auto\0System\0Software\0";
                    int cur_idx = 0;
                    for (int i = 0; i < 3; ++i) {
                        if (mcfg.overlay_cursor == cur_opts[i]) {
                            cur_idx = i;
                            break;
                        }
                    }
                    ImGui::SetNextItemWidth(cur_w);
                    if (ImGui::Combo("##ov_cur", &cur_idx, cur_labels)) {
                        mcfg.overlay_cursor = cur_opts[cur_idx];
                    }
                    if (on_reload) {
                        ImGui::SameLine();
                        if (ImGui::Button(reload_lbl, {rel_w, 0.0f})) {
                            on_reload();
                            if (toast_sink) toast_sink->push_hud(tr("Settings & subtitles reloaded", "Настройки и субтитры перезагружены"));
                        }
                    }
                }

                if (toast_sink) {
                    const auto& recent = toast_sink->recent_audio();
                    const char* clear_lbl = tr("Clear", "Очистить");
                    const float flt_w = std::round(130.0f * ui_s);
                    const float clr_w = ImGui::CalcTextSize(clear_lbl).x + std::round(20.0f * ui_s);
                    const float search_w = std::max(std::round(120.0f * ui_s),
                                                    ImGui::GetContentRegionAvail().x - flt_w - clr_w - std::round(16.0f * ui_s));

                    ImGui::SetNextItemWidth(flt_w);
                    const char* flt_labels = ru ? "Все\0Совпадения\0Пропуски\0" : "All\0Matched\0Missed\0";
                    ImGui::Combo("##audio_flt", &filter_idx, flt_labels);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(search_w);
                    ImGui::InputTextWithHint("##audio_search", tr("Search CRC / ID / text...", "Поиск CRC / ID / текст..."),
                                             search_buf, sizeof(search_buf));
                    ImGui::SameLine();
                    if (ImGui::Button(clear_lbl, {clr_w, 0.0f})) {
                        toast_sink->clear_recent_audio();
                    }

                    std::string q(search_buf);
                    for (char& c : q) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

                    auto icontains = [&](std::string_view hay) -> bool {
                        if (q.empty()) return true;
                        if (hay.size() < q.size()) return false;
                        return std::search(hay.begin(), hay.end(), q.begin(), q.end(), [](char a, char b) {
                            return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b);
                        }) != hay.end();
                    };

                    static std::vector<int> visible_indices;
                    visible_indices.clear();
                    for (int idx = 0; idx < static_cast<int>(recent.size()); ++idx) {
                        const auto& item = recent[idx];
                        if (filter_idx == 1 && !item.matched) continue;
                        if (filter_idx == 2 && item.matched) continue;
                        if (!q.empty()) {
                            char crc_str[16];
                            char id_str[16];
                            char fp_str[24];
                            std::snprintf(crc_str, sizeof(crc_str), "0x%08x", item.crc32);
                            std::snprintf(id_str, sizeof(id_str), "%u", item.sfx_id);
                            std::snprintf(fp_str, sizeof(fp_str), "0x%016llx", static_cast<unsigned long long>(item.audio_fp));
                            if (!icontains(crc_str) && !icontains(id_str) && !icontains(fp_str) &&
                                !icontains(item.speaker) && !icontains(item.text) && !icontains(item.resource)) {
                                continue;
                            }
                        }
                        visible_indices.push_back(idx);
                    }

                    if (ImGui::BeginTable("##audio_tbl", 4,
                                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                                          {0.0f, -footer_h})) {
                        ImGui::TableSetupColumn(tr("Key", "Ключ"), ImGuiTableColumnFlags_WidthFixed, std::round(120.0f * ui_s));
                        ImGui::TableSetupColumn(tr("Match", "Метод"), ImGuiTableColumnFlags_WidthFixed, std::round(56.0f * ui_s));
                        ImGui::TableSetupColumn(tr("Speaker", "Персонаж"), ImGuiTableColumnFlags_WidthFixed, std::round(96.0f * ui_s));
                        ImGui::TableSetupColumn(tr("Text / Resource / Distance", "Текст / Ресурс / Дистанция"));
                        ImGui::TableHeadersRow();

                        ImGuiListClipper clipper;
                        clipper.Begin(static_cast<int>(visible_indices.size()));
                        while (clipper.Step()) {
                            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                                const auto& item = recent[visible_indices[row]];
                                char crc_str[16];
                                char fp_str[24];
                                char key_buf[32];
                                std::snprintf(crc_str, sizeof(crc_str), "0x%08x", item.crc32);
                                std::snprintf(fp_str, sizeof(fp_str), "0x%016llx", static_cast<unsigned long long>(item.audio_fp));
                                const char* key_display = crc_str;
                                if (!item.resource.empty()) {
                                    key_display = item.resource.c_str();
                                } else if (item.sfx_id != 0 && item.crc32 == 0) {
                                    std::snprintf(key_buf, sizeof(key_buf), "#%u", item.sfx_id);
                                    key_display = key_buf;
                                } else if (item.crc32 == 0 && item.audio_fp != 0) {
                                    key_display = fp_str;
                                }

                                ImGui::TableNextRow();
                                ImGui::TableNextColumn();
                                ImGui::TextUnformatted(key_display);
                                ImGui::TableNextColumn();
                                if (item.matched) ImGui::TextColored({0.55f, 0.88f, 0.55f, 1.0f}, "%s", item.match_kind ? item.match_kind : "OK");
                                else ImGui::TextColored({0.90f, 0.48f, 0.44f, 1.0f}, "MISS");
                                ImGui::TableNextColumn();
                                ImGui::TextUnformatted(item.matched ? item.speaker.c_str() : "-");
                                ImGui::TableNextColumn();
                                if (item.matched) {
                                    ImGui::TextUnformatted(item.text.c_str());
                                } else if (!item.resource.empty()) {
                                    ImGui::Text(ru ? "%s (дистанция %.0f)" : "%s (distance %.0f)", item.resource.c_str(), item.distance);
                                } else {
                                    ImGui::Text(ru ? "дистанция %.0f" : "distance %.0f", item.distance);
                                }
                                if (ImGui::IsItemHovered()) {
                                    ImGui::BeginTooltip();
                                    ImGui::Text("CRC32: %s | ID: %u | FP: %s", crc_str, item.sfx_id, fp_str);
                                    if (!item.resource.empty()) ImGui::Text("%s: %s", tr("Resource", "Ресурс"), item.resource.c_str());
                                    ImGui::Text(ru ? "Относительный=%d | Дистанция=%.0f | Панорама=%.2f" : "Rel=%d | Distance=%.0f | Pan=%.2f",
                                                item.is_relative ? 1 : 0, item.distance, item.pan);
                                    if (!item.text.empty()) ImGui::TextWrapped("%s", item.text.c_str());
                                    ImGui::EndTooltip();
                                }
                            }
                        }
                        ImGui::EndTable();
                    }
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        // ================= SYSTEM DIALOG FOOTER =================
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", tr("F10: reload", "F10: перезагрузить"));

        const char* save_lbl = tr("Save", "Сохранить");
        const char* close_lbl = tr("Close", "Закрыть");
        const float save_w = std::max(px(90.0f), ImGui::CalcTextSize(save_lbl).x + px(28.0f));
        const float close_w = std::max(px(84.0f), ImGui::CalcTextSize(close_lbl).x + px(24.0f));
        same_line_right(save_w + px(8.0f) + close_w, ui_s);

        ImGui::PushStyleColor(ImGuiCol_Button, accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accent_hi);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, accent_hi);
        ImGui::PushStyleColor(ImGuiCol_Text, on_accent);
        if (ImGui::Button(save_lbl, {save_w, 0.0f})) {
            const bool ok = save_config(retrocc_dir() / "config.ini");
            if (toast_sink) {
                toast_sink->push_hud(ok ? tr("Settings saved", "Настройки сохранены")
                                        : tr("Failed to save config.ini", "Ошибка сохранения config.ini"));
            }
        }
        ImGui::PopStyleColor(4);

        ImGui::SameLine();
        if (ImGui::Button(close_lbl, {close_w, 0.0f})) {
            show_menu = false;
        }
    }
    ImGui::End();

    ImGui::PopStyleVar(8);
    ImGui::PopStyleColor(21);
    if (ui_font) ImGui::PopFont();
}

} // namespace retrocc::overlay_detail
