#include "overlay_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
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

constexpr float kSliderW = 135.0f;
constexpr float kInputW = 64.0f;
constexpr float kControlW = kSliderW + 4.0f + kInputW; // 203 px

bool compact_slider_float(const char* label, float* v, float lo, float hi, const char* fmt) {
    bool changed = false;
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(kSliderW);
    if (ImGui::SliderFloat("##sld", v, lo, hi, "", ImGuiSliderFlags_AlwaysClamp)) changed = true;
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(kInputW);
    if (ImGui::InputFloat(label, v, 0.0f, 0.0f, fmt, ImGuiInputTextFlags_CharsDecimal)) {
        *v = std::clamp(*v, lo, hi);
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

bool compact_slider_int(const char* label, int* v, int lo, int hi) {
    bool changed = false;
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(kSliderW);
    if (ImGui::SliderInt("##sld", v, lo, hi, "", ImGuiSliderFlags_AlwaysClamp)) changed = true;
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(kInputW);
    if (ImGui::InputInt(label, v, 0, 0, ImGuiInputTextFlags_CharsDecimal)) {
        *v = std::clamp(*v, lo, hi);
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

bool compact_color_hex(const char* label, std::string& hex, float dr, float dg, float db) {
    bool changed = false;
    float col[3]{dr, dg, db};
    if (const auto c = parse_hex_rgb(hex)) {
        col[0] = c->r;
        col[1] = c->g;
        col[2] = c->b;
    }
    ImGui::SetNextItemWidth(kControlW);
    if (ImGui::ColorEdit3(label, col, ImGuiColorEditFlags_NoAlpha)) {
        auto to_byte = [](float f) {
            return static_cast<unsigned>(std::clamp(std::lround(f * 255.0f), 0L, 255L));
        };
        char buf[16];
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", to_byte(col[0]), to_byte(col[1]), to_byte(col[2]));
        hex = buf;
        changed = true;
    }
    return changed;
}

} // namespace

bool& preview_banner_enabled() {
    static bool enabled = true;
    return enabled;
}

void draw_settings_menu(bool& show_menu, const std::vector<std::string>& cached_langs,
                        SubtitleManager* toast_sink, const std::function<void()>& on_reload,
                        ImFont* ui_font) {
    const bool ru = (config().ui_lang == "ru");
    auto tr = [ru](const char* en, const char* r) -> const char* { return ru ? r : en; };

    const BannerPalette pal = active_banner_palette();
    const ImVec4 win_bg{std::clamp(pal.fill.x * 0.92f, 0.04f, 0.14f),
                        std::clamp(pal.fill.y * 0.92f, 0.04f, 0.14f),
                        std::clamp(pal.fill.z * 0.92f, 0.04f, 0.16f), 0.95f};
    const ImVec4 ctrl_bg{std::min(1.0f, win_bg.x + 0.06f), std::min(1.0f, win_bg.y + 0.06f),
                         std::min(1.0f, win_bg.z + 0.07f), 1.0f};
    const ImVec4 ctrl_hi{std::min(1.0f, ctrl_bg.x + 0.07f), std::min(1.0f, ctrl_bg.y + 0.07f),
                         std::min(1.0f, ctrl_bg.z + 0.08f), 1.0f};
    const ImVec4 accent{pal.hud.x * 0.86f, pal.hud.y * 0.84f, pal.hud.z * 0.90f, 0.90f};
    const ImVec4 accent_hi{std::min(1.0f, pal.hud.x), std::min(1.0f, pal.hud.y), std::min(1.0f, pal.hud.z), 1.0f};
    const ImVec4 border_col{pal.bevel_hi.x, pal.bevel_hi.y, pal.bevel_hi.z, 0.72f};

    if (ui_font) ImGui::PushFont(ui_font);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, win_bg);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, ctrl_bg);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ctrl_hi);
    ImGui::PushStyleColor(ImGuiCol_Border, border_col);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ctrl_bg);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ctrl_hi);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ctrl_hi);
    ImGui::PushStyleColor(ImGuiCol_Tab, ctrl_bg);
    ImGui::PushStyleColor(ImGuiCol_TabHovered, accent);
    ImGui::PushStyleColor(ImGuiCol_TabSelected, accent);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, accent);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, accent_hi);
    ImGui::PushStyleColor(ImGuiCol_CheckMark, accent_hi);
    ImGui::PushStyleColor(ImGuiCol_Button, ctrl_bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, accent_hi);
    ImGui::PushStyleColor(ImGuiCol_Header, ctrl_hi);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, accent);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, accent_hi);
    ImGui::PushStyleColor(ImGuiCol_Text, {0.94f, 0.92f, 0.88f, 1.0f});

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14.0f, 12.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8.0f, 6.0f});

    ImGui::SetNextWindowSize({600.0f, 460.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({480.0f, 360.0f}, {980.0f, 840.0f});

    const auto& pv = pack_version();
    const std::string title = pv.empty()
        ? std::format("RetroCC v{} — {}###RetroCCSettings", engine_version(),
                      tr("Settings (F8)", "Настройки (F8)"))
        : std::format("RetroCC v{} | Pack v{} — {}###RetroCCSettings", engine_version(), pv,
                      tr("Settings (F8)", "Настройки (F8)"));

    if (ImGui::Begin(title.c_str(), &show_menu, ImGuiWindowFlags_NoCollapse)) {
        auto& mcfg = mutable_config();
        const float footer_h = ImGui::GetFrameHeightWithSpacing() + 10.0f;

        if (ImGui::BeginTabBar("##retrocc_tabs")) {
            if (ImGui::BeginTabItem(tr("Subtitles", "Субтитры"))) {
                if (ImGui::BeginChild("##sub_scroll", {0.0f, -footer_h}, false)) {
                    ImGui::SeparatorText(tr("Subtitles", "Субтитры"));
                    ImGui::Checkbox(tr("Enable", "Включить"), &mcfg.enable_subtitles);
                    if (!cached_langs.empty()) {
                        ImGui::SetNextItemWidth(kControlW);
                        if (ImGui::BeginCombo(tr("Language", "Язык"), mcfg.lang.c_str())) {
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
                    ImGui::Checkbox(tr("Character Name", "Имя персонажа"), &mcfg.show_speaker);
                    ImGui::Checkbox(tr("Quote Sources", "Источники цитат"), &mcfg.show_quote_sources);
                    ImGui::Checkbox(tr("NPC Dialogue", "Реплики NPC"), &mcfg.enable_enemies);
                    ImGui::Checkbox(tr("Announcer", "Диктор"), &mcfg.enable_announcer);
                    compact_slider_int(tr("Fade Delay (ms)", "Задержка (мс)"), &mcfg.ttl_tail_ms, 0, 5000);

                    ImGui::Spacing();
                    ImGui::SeparatorText(tr("Sound Effects", "Звуки и эффекты"));
                    ImGui::Checkbox(tr("Sound Effects", "Звуки окружения"), &mcfg.enable_cc);
                    ImGui::BeginDisabled(!mcfg.enable_cc);
                    {
                        const char* cc_opts[] = {"inline", "top_center", "top_left", "top_right"};
                        const char* cc_labels = ru
                                                    ? "Снизу\0Сверху по центру\0Сверху слева\0Сверху справа\0"
                                                    : "Bottom\0Top Center\0Top Left\0Top Right\0";
                        int cc_idx = 0;
                        for (int i = 0; i < 4; ++i) {
                            if (mcfg.cc_position == cc_opts[i]) {
                                cc_idx = i;
                                break;
                            }
                        }
                        ImGui::SetNextItemWidth(kControlW);
                        if (ImGui::Combo(tr("Position", "Позиция"), &cc_idx, cc_labels)) {
                            mcfg.cc_position = cc_opts[cc_idx];
                        }
                    }
                    ImGui::EndDisabled();

                    ImGui::Spacing();
                    ImGui::SeparatorText(tr("Other", "Прочее"));
                    ImGui::Checkbox(tr("Item Pickups", "Подбор предметов"), &mcfg.enable_hud_pickups);
                    ImGui::Checkbox(tr("Clear on Stop", "Скрывать по стоп-сигналу"), &mcfg.clear_on_audio_stop);
                    ImGui::SetNextItemWidth(kControlW);
                    const float dist_step = (mcfg.max_audio_distance < 100.0f) ? 5.0f
                                            : (mcfg.max_audio_distance < 500.0f) ? 25.0f
                                                                               : 100.0f;
                    const float dist_fast = (mcfg.max_audio_distance < 100.0f) ? 25.0f
                                            : (mcfg.max_audio_distance < 500.0f) ? 100.0f
                                                                               : 500.0f;
                    if (ImGui::InputFloat(tr("Max Distance", "Макс. дистанция"),
                                          &mcfg.max_audio_distance, dist_step, dist_fast, "%.0f")) {
                        mcfg.max_audio_distance = std::clamp(mcfg.max_audio_distance, 0.0f, 1000000.0f);
                    }
                    {
                        const char* cur_opts[] = {"auto", "system", "software"};
                        const char* cur_labels = ru
                                                     ? "Авто\0Системный\0Программный\0"
                                                     : "Auto\0System\0Software\0";
                        int cur_idx = 0;
                        for (int i = 0; i < 3; ++i) {
                            if (mcfg.overlay_cursor == cur_opts[i]) {
                                cur_idx = i;
                                break;
                            }
                        }
                        ImGui::SetNextItemWidth(kControlW);
                        if (ImGui::Combo(tr("Overlay Cursor", "Курсор оверлея"), &cur_idx, cur_labels)) {
                            mcfg.overlay_cursor = cur_opts[cur_idx];
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem(tr("Appearance", "Внешний вид"))) {
                if (ImGui::BeginChild("##app_scroll", {0.0f, -footer_h}, false)) {
                    auto on_visual_edit = [&]() {
                        if (mcfg.theme_mode != "custom") {
                            mcfg.custom_use_game_hooks = (mcfg.theme_mode == "game");
                            mcfg.theme_mode = "custom";
                        }
                    };

                    ImGui::SeparatorText(tr("Theme", "Тема оформления"));
                    const bool has_game = has_game_preset();
                    if (has_game) {
                        if (ImGui::RadioButton(tr("Game", "Игра"), mcfg.theme_mode == "game")) {
                            apply_theme_mode("game");
                        }
                        ImGui::SameLine();
                    }
                    if (ImGui::RadioButton(tr("Default", "Стандартная"), mcfg.theme_mode == "default")) {
                        apply_theme_mode("default");
                    }
                    ImGui::SameLine();
                    if (ImGui::RadioButton(tr("Custom", "Своя"), mcfg.theme_mode == "custom")) {
                        on_visual_edit();
                    }
                    if (mcfg.theme_mode == "custom") {
                        if (has_game) {
                            if (ImGui::Button(tr("Reset to Game Profile", "Сбросить к профилю игры"))) {
                                copy_visual_appearance(mcfg, game_preset_config());
                                mcfg.custom_use_game_hooks = true;
                            }
                            ImGui::SameLine();
                        }
                        if (ImGui::Button(tr("Reset to Default", "Сбросить к стандартной"))) {
                            copy_visual_appearance(mcfg, default_config());
                            mcfg.custom_use_game_hooks = false;
                        }
                    }

                    ImGui::Spacing();
                    ImGui::SeparatorText(tr("Layout & Font", "Шрифт и позиция"));
                    ImGui::Checkbox(tr("Preview", "Тестовая плашка"), &preview_banner_enabled());
                    bool retro_px = (mcfg.style == SubStyle::Retro);
                    if (ImGui::Checkbox(tr("Retro Style", "Ретро-стиль"), &retro_px)) {
                        mcfg.style = retro_px ? SubStyle::Retro : SubStyle::Modern;
                        on_visual_edit();
                    }
                    if (compact_slider_float(tr("Font Scale", "Масштаб шрифта"), &mcfg.font_scale, 0.5f, 3.0f, "%.2f")) on_visual_edit();
                    if (compact_slider_float(tr("Gameplay Y", "Позиция в игре (Y)"), &mcfg.gameplay_y, 0.40f, 0.98f, "%.2f")) on_visual_edit();
                    if (compact_slider_float(tr("Movie Y", "Позиция в роликах (Y)"), &mcfg.movie_y, 0.40f, 0.98f, "%.2f")) on_visual_edit();
                    compact_slider_int(tr("Max Lines", "Макс. реплик"), &mcfg.max_lines, 1, 10);
                    compact_slider_int(tr("Max Rows (0=all)", "Макс. строк (0=все)"), &mcfg.max_wrapped_lines, 0, 20);
                    {
                        const char* align_opts[] = {"center", "left"};
                        const char* align_labels = ru ? "По центру\0По левому краю\0" : "Center\0Left\0";
                        int align_idx = (mcfg.text_align == "left") ? 1 : 0;
                        ImGui::SetNextItemWidth(kControlW);
                        if (ImGui::Combo(tr("Text Align", "Выравнивание"), &align_idx, align_labels)) {
                            mcfg.text_align = align_opts[align_idx];
                            on_visual_edit();
                        }
                    }
                    if (ImGui::Checkbox(tr("Slide-In", "Плавное появление"), &mcfg.slide_animation)) on_visual_edit();

                    ImGui::Spacing();
                    ImGui::SeparatorText(tr("Banner", "Плашка"));
                    if (compact_slider_float(tr("Background", "Прозрачность фона"), &mcfg.bg_opacity, 0.0f, 1.0f, "%.2f")) on_visual_edit();
                    if (compact_slider_float(tr("Outer Glow", "Свечение краёв"), &mcfg.banner_glow, 0.0f, 1.0f, "%.2f")) on_visual_edit();
                    if (ImGui::Checkbox(tr("Soft Edges", "Мягкие края"), &mcfg.banner_soft_edges)) on_visual_edit();
                    if (compact_slider_float(tr("Rough Border", "Неровность рамки"), &mcfg.border_roughness, 0.0f, 1.0f, "%.2f")) on_visual_edit();
                    if (compact_slider_float(tr("Padding X", "Отступ X"), &mcfg.banner_padding_x, 4.0f, 64.0f, "%.0f")) on_visual_edit();
                    if (compact_slider_float(tr("Padding Y", "Отступ Y"), &mcfg.banner_padding_y, 2.0f, 32.0f, "%.0f")) on_visual_edit();
                    if (compact_slider_float(tr("Side Wings", "Боковые поля"), &mcfg.banner_wing_ratio, 0.0f, 0.6f, "%.2f")) on_visual_edit();
                    if (compact_slider_float(tr("Rounding", "Скругление"), &mcfg.banner_rounding, 0.0f, 16.0f, "%.0f")) on_visual_edit();
                    if (compact_slider_float(tr("Scanlines", "Сканлайны"), &mcfg.banner_scanline_opacity, 0.0f, 1.0f, "%.2f")) on_visual_edit();

                    ImGui::Spacing();
                    ImGui::SeparatorText(tr("Colors", "Цвета"));
                    if (compact_slider_float(tr("Text Opacity", "Прозрачность текста"), &mcfg.text_opacity, 0.10f, 1.00f, "%.2f")) on_visual_edit();
                    if (compact_color_hex(tr("Text", "Цвет текста"), mcfg.text_color, 0.95f, 0.93f, 0.89f)) on_visual_edit();
                    if (compact_color_hex(tr("Effects", "Цвет эффектов"), mcfg.cc_color, 0.72f, 0.74f, 0.77f)) on_visual_edit();
                    if (compact_color_hex(tr("Source", "Цвет источника"), mcfg.source_color, 0.62f, 0.62f, 0.62f)) on_visual_edit();
                    if (compact_color_hex(tr("Headers", "Цвет заголовков"), mcfg.hud_color, 0.90f, 0.76f, 0.35f)) on_visual_edit();
                    if (compact_color_hex(tr("Banner Fill", "Фон плашки"), mcfg.banner_bg, 0.06f, 0.07f, 0.08f)) on_visual_edit();
                    if (compact_slider_float(tr("Border Width", "Толщина рамки"), &mcfg.border_thickness, 0.0f, 4.0f, "%.1f")) on_visual_edit();
                    if (compact_color_hex(tr("Top Border", "Верх рамки"), mcfg.banner_border_top, 0.23f, 0.25f, 0.27f)) on_visual_edit();
                    if (compact_color_hex(tr("Bottom Border", "Низ рамки"), mcfg.banner_border_bot, 0.23f, 0.25f, 0.27f)) on_visual_edit();
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem(tr("Audio Log", "Диагностика звука"))) {
                static int filter_idx = 0; // 0 = All, 1 = Matched, 2 = Missed
                static char search_buf[64]{};

                ImGui::Checkbox(tr("Log Unmatched Audio", "Лог неизвестных звуков"), &mcfg.log_unmatched_crc);
                if (toast_sink) {
                    const auto& recent = toast_sink->recent_audio();
                    ImGui::SameLine();
                    ImGui::TextDisabled(ru ? "(%zu записей)" : "(%zu entries)", recent.size());

                    ImGui::SetNextItemWidth(130.0f);
                    const char* flt_labels = ru ? "Все\0Совпадения\0Пропуски\0" : "All\0Matched\0Missed\0";
                    ImGui::Combo("##audio_flt", &filter_idx, flt_labels);
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(220.0f);
                    ImGui::InputTextWithHint("##audio_search", tr("Search CRC / ID / FP / text...", "Поиск CRC / ID / FP / текст..."),
                                             search_buf, sizeof(search_buf));
                    ImGui::SameLine();
                    if (ImGui::Button(tr("Clear", "Очистить"))) {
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
                        ImGui::TableSetupColumn(tr("Key", "Ключ"), ImGuiTableColumnFlags_WidthFixed, 96.0f);
                        ImGui::TableSetupColumn(tr("Match", "Метод"), ImGuiTableColumnFlags_WidthFixed, 54.0f);
                        ImGui::TableSetupColumn(tr("Character", "Персонаж"), ImGuiTableColumnFlags_WidthFixed, 88.0f);
                        ImGui::TableSetupColumn(tr("Text / Resource / Dist.", "Текст / Ресурс / Дист."));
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
                                    ImGui::Text(ru ? "%s (дист.=%.0f)" : "%s (dist=%.0f)", item.resource.c_str(), item.distance);
                                } else {
                                    ImGui::Text(ru ? "дист.=%.0f" : "dist=%.0f", item.distance);
                                }
                                if (ImGui::IsItemHovered()) {
                                    ImGui::BeginTooltip();
                                    ImGui::Text("CRC32: %s | ID: %u | FP: %s", crc_str, item.sfx_id, fp_str);
                                    if (!item.resource.empty()) ImGui::Text("%s: %s", tr("Resource", "Ресурс"), item.resource.c_str());
                                    ImGui::Text(ru ? "Относит.=%d | Дист.=%.0f | Панорама=%.2f" : "Rel=%d | Dist=%.0f | Pan=%.2f",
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

        ImGui::Separator();
        if (ImGui::Button(tr("Save", "Сохранить"))) {
            const bool ok = save_config(retrocc_dir() / "config.ini");
            if (toast_sink) {
                toast_sink->push_hud(ok ? tr("Settings saved", "Настройки сохранены")
                                        : tr("Failed to save config.ini", "Ошибка сохранения config.ini"));
            }
        }
        if (on_reload) {
            ImGui::SameLine();
            if (ImGui::Button(tr("Reload (F10)", "Перезагрузить (F10)"))) {
                on_reload();
                if (toast_sink) toast_sink->push_hud(tr("Settings & subtitles reloaded", "Настройки и субтитры перезагружены"));
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(ru ? "UI: RU" : "UI: EN")) {
            mcfg.ui_lang = ru ? "en" : "ru";
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Close (F8)", "Закрыть (F8)"))) {
            show_menu = false;
        }
    }
    ImGui::End();

    ImGui::PopStyleVar(6);
    ImGui::PopStyleColor(20);
    if (ui_font) ImGui::PopFont();
}

} // namespace retrocc::overlay_detail
