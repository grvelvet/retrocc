#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

#include "retrocc/config.hpp"
#include "retrocc/event_bus.hpp"
#include "retrocc/profile_host.hpp"
#include "retrocc/dictionary.hpp"
#include "retrocc/doc_manager.hpp"
#include "retrocc/fingerprint.hpp"
#include "retrocc/log.hpp"
#include "retrocc/srt_player.hpp"
#include "retrocc/subtitle_manager.hpp"
#include "retrocc/util.hpp"
#include "retrocc/input_capture_logic.hpp"

using namespace retrocc;

namespace {

// Unlike assert(), stays active in Release builds.
void expect(bool cond, const char* what) {
    if (!cond) {
        std::cerr << "EXPECT FAILED: " << what << "\n";
        std::abort();
    }
}

void test_input_capture_logic(const std::filesystem::path& dir) {
    namespace ic = retrocc::input_capture;

    expect(ic::parse_cursor_mode("system") == ic::CursorMode::System, "parse system");
    expect(ic::parse_cursor_mode("software") == ic::CursorMode::Software, "parse software");
    expect(ic::parse_cursor_mode("bogus") == ic::CursorMode::Auto, "parse fallback auto");

    // VirtualMouse: clamping, motion and wheel accounting
    ic::VirtualMouse vm;
    vm.set_bounds(800.0f, 600.0f);
    vm.reset(400.0f, 300.0f);
    vm.add_delta(1000.0f, -1000.0f);
    expect(vm.x() == 799.0f && vm.y() == 0.0f, "virtual mouse clamps to client area");
    expect(vm.take_motion() == 2000.0f && vm.take_motion() == 0.0f, "motion is consumed once");
    vm.add_wheel(1.0f);
    vm.add_wheel(-0.5f);
    expect(vm.take_wheel() == 0.5f && vm.take_wheel() == 0.0f, "wheel is consumed once");
    vm.set_bounds(0.0f, 0.0f);
    expect(vm.width() == 800.0f, "invalid bounds ignored");

    // Auto: tracking visible system cursor -> hardware cursor
    ic::CursorModeResolver r(ic::CursorMode::Auto);
    expect(r.update(true, true, false, 10.0f) == ic::CursorOwner::System, "auto: system tracks");
    // Relative motion while system cursor is pinned at the screen edge must not switch
    for (int i = 0; i < 10; ++i) r.update(false, true, true, 50.0f);
    expect(r.system_tracks() && r.owner() == ic::CursorOwner::System, "auto: edge does not switch");
    // Frozen system cursor (exclusive DI8) -> relative position + software cursor
    r.update(false, true, false, 40.0f);
    expect(r.owner() == ic::CursorOwner::System, "auto: below threshold stays system");
    r.update(false, true, false, 40.0f);
    expect(!r.system_tracks() && r.owner() == ic::CursorOwner::Software, "auto: frozen cursor -> software");
    // System cursor moves again -> back to hardware cursor
    expect(r.update(true, true, false, 0.0f) == ic::CursorOwner::System, "auto: recovers to system");
    // Hidden system cursor -> software
    expect(r.update(true, false, false, 0.0f) == ic::CursorOwner::Software, "auto: hidden -> software");

    ic::CursorModeResolver forced_sys(ic::CursorMode::System);
    expect(forced_sys.update(false, false, false, 500.0f) == ic::CursorOwner::System, "forced system");
    expect(!forced_sys.system_tracks(), "forced system still reports relative position source");
    ic::CursorModeResolver forced_sw(ic::CursorMode::Software);
    expect(forced_sw.update(true, true, false, 0.0f) == ic::CursorOwner::Software, "forced software");

    // [Input] config roundtrip
    const auto ini = dir / "input_config.ini";
    reset_theme_presets_for_test();
    auto& cfg = mutable_config();
    cfg.overlay_cursor = "software";
    cfg.restore_cursor_pos = false;
    cfg.block_game_mouse_buttons = false;
    cfg.mouse_debug_log = true;
    save_config(ini);
    reset_theme_presets_for_test();
    expect(config().overlay_cursor == "auto" && config().restore_cursor_pos, "input defaults");
    init_config(ini);
    expect(config().overlay_cursor == "software", "overlay_cursor roundtrip");
    expect(!config().restore_cursor_pos, "restore_cursor_pos roundtrip");
    expect(!config().block_game_mouse_buttons, "block_game_mouse_buttons roundtrip");
    expect(config().mouse_debug_log, "mouse_debug_log roundtrip");
    {
        std::ofstream out(ini, std::ios::binary);
        out << "[Input]\noverlay_cursor = nonsense\n";
    }
    reset_theme_presets_for_test();
    init_config(ini);
    expect(config().overlay_cursor == "auto", "invalid overlay_cursor ignored");
    reset_theme_presets_for_test();
}

std::filesystem::path make_temp_lang_dir() {
    const auto dir = std::filesystem::temp_directory_path() / "retrocc_core_tests_lang";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "movies");

    {
        std::ofstream out(dir / "subtitles.tsv", std::ios::binary);
        out << "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\n";
        out << "11223344\t100\tSFX_HERO_1\tHero\t2.0\t10\tHello\tПривет\n";
        out << "55667788\t101\tSFX_HERO_2\tHero\t2.0\t10\tBye\tПока\n";
        out << "-\t200\tSFX_BY_ID\tHero\t2.0\t10\tBy ID\tПо ID\n";
        out << "0\t0\tSFX_BY_NAME\tNPC\t2.0\t5\tBy Name\tПо имени\n";
        out << "aaaa0001\t300\tSFX_CC_A\tCC\t2.0\t1\t\t[Взрыв]\n";
        out << "aaaa0002\t301\tSFX_CC_B\tCC\t2.0\t1\t\t[Взрыв]\n";
        out << "bbbb0001\t302\tSFX_CC_1\tCC\t2.0\t1\t\t[Сигнал 1]\n";
        out << "bbbb0002\t303\tSFX_CC_2\tCC\t2.0\t1\t\t[Сигнал 2]\n";
        out << "bbbb0003\t304\tSFX_CC_3\tCC\t2.0\t1\t\t[Сигнал 3]\n";
        out << "bbbb0004\t305\tSFX_CC_4\tCC\t2.0\t1\t\t[Сигнал 4]\n";
        out << "bbbb0005\t306\tSFX_CC_5\tCC\t2.0\t1\t\t[Сигнал 5]\n";
        out << "cccc0001\t400\tSFX_EN_ONLY\tHero\t2.0\t10\tEnglish fallback\t\n";
        out << "dddd0001\t500\tSFX_PATROL\tGuard\t2.0\t5\tPatrol\tПатруль\n";
        out << "dddd0002\t501\tSFX_ALERT\tGuard\t2.0\t6\tAlert!\tТревога!\n";
        out << "dddd0003\t502\tSFX_STORY\tNPC\t2.0\t7\tStory line\tСюжетная реплика\n";
    }
    {
        std::ofstream out(dir / "docs.tsv", std::ios::binary);
        out << "doc_id\tkind\ttitle\ttext_ru\n";
        out << "note_01\tcard\tDiary\tGuard patrol at midnight.\n";
    }
    {
        std::ofstream out(dir / "speakers.tsv", std::ios::binary);
        out << "speaker_id\tdisplay_label\tcolor_hex\n";
        out << "Hero\tГерой\t#FF4444\n";
    }
    {
        std::ofstream out(dir / "movies" / "intro.srt", std::ios::binary);
        out << "1\n00:00:00,000 --> 00:00:05,000\nГерой: Начинаем.\n\n";
    }
    return dir;
}

void test_dictionary_multi_mode(const std::filesystem::path& dir) {
    Dictionary dict;
    const auto res = dict.load(dir);
    assert(res.has_value());

    // 1. Match by CRC32
    assert(dict.find_sound(AudioEvent{.crc32 = 0x11223344})->text == "Привет");
    // 2. Match by sfx_id when crc32 is absent
    assert(dict.find_sound(AudioEvent{.sfx_id = 200})->text == "По ID");
    // 3. Match by resource_name (case-insensitive + stem)
    assert(dict.find_sound(AudioEvent{.resource_name = "sfx_by_name.ogg"})->text == "По имени");

    // 4. Speakers lookup by ID and display label
    auto sp = dict.find_speaker("Hero");
    assert(sp.has_value() && sp->label == "Герой");
    assert(dict.find_speaker_by_label("Герой") == "Hero");

    // 5. Fallback to text_en when text_ru is empty
    assert(dict.find_sound(AudioEvent{.crc32 = 0xcccc0001})->text == "English fallback");
}

void test_subtitle_manager_eviction_and_pan(const std::filesystem::path& dir) {
    Dictionary dict;
    assert(dict.load(dir).has_value());

    SubtitleManager mgr;
    mutable_config().max_audio_distance = 1000.0f;
    mutable_config().enable_directional_cc = true;

    // Fill all 5 slots with P1 CC lines, testing directional pan
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0001, .distance = 100.0f, .is_relative = false, .pan = -0.8f}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0002, .distance = 100.0f, .is_relative = false, .pan = 0.8f}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0003, .distance = 100.0f, .is_relative = false, .pan = 0.0f}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0004, .distance = 100.0f, .is_relative = false, .pan = 0.0f}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0005, .distance = 100.0f, .is_relative = false, .pan = 0.0f}, dict);

    auto lines = mgr.active_lines();
    assert(lines.size() == 5);
    assert(lines[0].text == "◄ [Сигнал 1]");
    assert(lines[1].text == "[Сигнал 2] ►");

    // P10 Hero line must evict one P1 line, not get dropped
    mgr.on_audio(AudioEvent{.crc32 = 0x11223344}, dict);
    lines = mgr.active_lines();
    assert(lines.size() == 5);
    assert(lines.back().speaker == "Hero");

    // Different P10 Hero line is NOT blocked by cooldown
    mgr.on_audio(AudioEvent{.crc32 = 0x55667788}, dict);
    lines = mgr.active_lines();
    assert(lines.size() == 5);
    assert(lines.back().text == "Пока");

    // Distance culling applies to barks/CC (< 7) but preserves story dialogue (>= 7).
    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0001, .distance = 1500.0f, .is_relative = false}, dict);
    assert(mgr.active_lines().empty());
    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0003, .distance = 1500.0f, .is_relative = false}, dict); // P7
    assert(mgr.active_lines().size() == 1);

    // Distance fade dims distant non-dialogue lines (0.75 * max_dist -> ~0.675 alpha) while P7 stays at 1.0.
    mgr.clear_gameplay_lines();
    mutable_config().distance_fade = true;
    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0002, .distance = 750.0f, .is_relative = false}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0003, .distance = 750.0f, .is_relative = false}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    lines = mgr.active_lines();
    assert(lines.size() == 2);
    assert(lines[0].alpha > 0.60f && lines[0].alpha < 0.75f);
    assert(lines[1].alpha > 0.99f);
    mutable_config().distance_fade = false;
    mgr.clear_gameplay_lines();

    // Identical text cooldown across different CRCs (SFX_CC_A vs SFX_CC_B)
    mgr.on_audio(AudioEvent{.crc32 = 0xaaaa0001}, dict);
    assert(mgr.active_lines().size() == 1);
    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xaaaa0002}, dict); // same text "[Взрыв]" within 3.5s
    assert(mgr.active_lines().empty());
}

void test_srt_player_dynamic_speaker(const std::filesystem::path& dir) {
    Dictionary dict;
    assert(dict.load(dir).has_value());

    SrtPlayer srt;
    srt.on_media(MediaEvent{
        .kind = MediaEvent::Kind::Open,
        .name = "intro",
        .srt_path = dir / "movies" / "intro.srt",
    }, &dict);
    assert(srt.is_active());

    std::vector<SubtitleLine> out;
    srt.update(out);
    assert(out.size() == 1);
    assert(out[0].speaker == "Hero");
    assert(out[0].text == "Начинаем.");
}

void test_audio_stop_clears_only_stopped_source(const std::filesystem::path& dir) {
    Dictionary dict;
    assert(dict.load(dir).has_value());

    SubtitleManager mgr;
    mutable_config().clear_on_audio_stop = true;
    mgr.on_audio(AudioEvent{.crc32 = 0x11223344, .source_id = 42}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0x55667788, .source_id = 43}, dict);
    assert(mgr.active_lines().size() == 2);

    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 42}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    const auto remaining = mgr.active_lines();
    assert(remaining.size() == 1);
    assert(remaining[0].text == "Пока");

    // Distinct source_ids sharing the same speaker must NOT fade each other out.
    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0x11223344, .source_id = 10}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0x55667788, .source_id = 11}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    assert(mgr.active_lines().size() == 2);
}

void test_subtitle_manager_dialogue_focus(const std::filesystem::path& dir) {
    Dictionary dict;
    assert(dict.load(dir).has_value());

    SubtitleManager mgr;
    mutable_config().clear_on_audio_stop = true;

    // 1. Background (P5) and CC (P1) appear normally, then P7 scripted dialogue softly clears P5 but keeps CC.
    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0001}, dict); // P5 Guard: Патруль
    mgr.on_audio(AudioEvent{.crc32 = 0xaaaa0001}, dict); // P1 CC: [Взрыв]
    assert(mgr.active_lines().size() == 2);

    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0003, .source_id = 77}, dict); // P7 NPC: Сюжетная реплика
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    auto lines = mgr.active_lines();
    assert(lines.size() == 2); // CC + P7 remain; P5 faded out
    assert(lines[0].speaker == "CC");
    assert(lines[1].text == "Сюжетная реплика");

    // 2. While P7 is active (not fading), incoming P5 and P6 (bark_tactical) are blocked, while CC is allowed.
    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0001}, dict); // P5 blocked
    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0002}, dict); // P6 blocked
    assert(mgr.active_lines().size() == 2);

    mgr.on_audio(AudioEvent{.crc32 = 0xbbbb0001}, dict); // P1 CC allowed
    assert(mgr.active_lines().size() == 3);

    // 3. Once P7 enters fade-out phase (via Stop), incoming P5/P6 are no longer blocked.
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 77}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xdddd0001}, dict); // P5 now allowed
    assert(mgr.active_lines().size() == 4);

    // 4. Dialogue focus stops blocking once speech_dur ends, even while ttl tail window keeps the line visible.
    SubtitleManager tail_mgr;
    tail_mgr.push_line("Crow", "Order", 8, std::chrono::milliseconds(2000), 1, 1.0f, std::chrono::milliseconds(400));
    tail_mgr.push_line("Merc", "Can do!", 2, std::chrono::milliseconds(1500));
    assert(tail_mgr.active_lines().size() == 1); // blocked during speech
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    tail_mgr.push_line("Merc", "Can do!", 2, std::chrono::milliseconds(1500));
    assert(tail_mgr.active_lines().size() == 2); // allowed near end / tail window while Crow is still visible
}

void test_util_doc_and_config_roundtrip(const std::filesystem::path& dir) {
    assert(to_lower_ascii("HeLLo_123.OGV") == "hello_123.ogv");
    const auto rgb = parse_hex_rgb("#FF8000");
    assert(rgb.has_value());
    assert(std::abs(rgb->r - 1.0f) < 0.01f);
    assert(std::abs(rgb->g - 128.0f / 255.0f) < 0.01f);
    assert(std::abs(rgb->b - 0.0f) < 0.01f);
    assert(!parse_hex_rgb("bad").has_value());

    DocManager docs;
    docs.load(dir / "docs.tsv");
    assert(docs.count() == 1);
    assert(!docs.active_card().has_value());
    docs.on_document(DocumentEvent{.doc_id = "note_01", .open = true});
    const auto card = docs.active_card();
    assert(card.has_value() && card->title == "Diary" && card->body == "Guard patrol at midnight.");
    docs.on_document(DocumentEvent{.doc_id = "note_01", .open = false});
    assert(!docs.active_card().has_value());

    const auto ini = dir / "test_config.ini";
    reset_theme_presets_for_test();
    auto& cfg = mutable_config();
    cfg.theme_mode = "custom";
    cfg.custom_use_game_hooks = false;
    cfg.ui_lang = "ru";
    cfg.border_thickness = 2.5f;
    cfg.border_roughness = 0.75f;
    cfg.cc_position = "top_right";
    cfg.text_color = "#AABBCC";
    cfg.cc_color = "#112233";
    cfg.source_color = "#445566";
    cfg.hud_color = "#778899";
    cfg.text_opacity = 0.65f;
    cfg.text_weathering = true;
    cfg.banner_padding_x = 34.0f;
    cfg.banner_padding_y = 12.0f;
    cfg.banner_wing_ratio = 0.35f;
    cfg.banner_rounding = 6.0f;
    cfg.banner_scanline_opacity = 0.42f;
    save_config(ini);

    cfg.theme_mode = "default";
    cfg.custom_use_game_hooks = true;
    cfg.ui_lang = "en";
    cfg.border_thickness = 1.0f;
    cfg.border_roughness = 0.0f;
    cfg.cc_position = "inline";
    cfg.text_color = "#000000";
    cfg.cc_color = "#000000";
    cfg.source_color = "#000000";
    cfg.hud_color = "#000000";
    cfg.text_opacity = 1.0f;
    cfg.text_weathering = false;
    cfg.banner_padding_x = 10.0f;
    cfg.banner_padding_y = 4.0f;
    cfg.banner_wing_ratio = 0.0f;
    cfg.banner_rounding = 0.0f;
    cfg.banner_scanline_opacity = 0.0f;
    init_config(ini);

    assert(config().theme_mode == "custom");
    assert(config().custom_use_game_hooks == false);
    assert(config().ui_lang == "ru");
    assert(std::abs(config().border_thickness - 2.5f) < 0.01f);
    assert(std::abs(config().border_roughness - 0.75f) < 0.01f);
    assert(config().cc_position == "top_right");
    assert(config().text_color == "#AABBCC");
    assert(config().cc_color == "#112233");
    assert(config().source_color == "#445566");
    assert(config().hud_color == "#778899");
    assert(std::abs(config().text_opacity - 0.65f) < 0.01f);
    assert(config().text_weathering == true);
    assert(std::abs(config().banner_padding_x - 34.0f) < 0.01f);
    assert(std::abs(config().banner_padding_y - 12.0f) < 0.01f);
    assert(std::abs(config().banner_wing_ratio - 0.35f) < 0.01f);
    assert(std::abs(config().banner_rounding - 6.0f) < 0.01f);
    assert(std::abs(config().banner_scanline_opacity - 0.42f) < 0.01f);
}

std::vector<std::byte> make_synth_pcm16(std::uint32_t sr, double sec, double f1, double f2, int sample_shift = 0) {
    const std::size_t n = static_cast<std::size_t>(sr * sec);
    std::vector<std::byte> buf((n + static_cast<std::size_t>(sample_shift)) * 2, std::byte{0});
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sr);
        const double env = (0.3 + 0.7 * std::sin(std::numbers::pi * t / sec)) * (1.0 + 0.4 * std::sin(2.0 * std::numbers::pi * 3.5 * t));
        const double sig = 0.55 * std::sin(2.0 * std::numbers::pi * (f1 + 220.0 * t) * t) +
                           0.35 * std::sin(2.0 * std::numbers::pi * f2 * t);
        const auto s = static_cast<std::int16_t>(std::clamp(sig * env, -1.0, 1.0) * 26000.0);
        const std::size_t out_i = i + static_cast<std::size_t>(sample_shift);
        buf[out_i * 2] = static_cast<std::byte>(s & 0xFF);
        buf[out_i * 2 + 1] = static_cast<std::byte>((s >> 8) & 0xFF);
    }
    return buf;
}

std::vector<std::byte> pcm16_to_u8(const std::vector<std::byte>& pcm16) {
    std::vector<std::byte> out(pcm16.size() / 2);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto s = static_cast<std::int16_t>(
            std::to_integer<std::uint8_t>(pcm16[i * 2]) |
            (std::to_integer<std::uint8_t>(pcm16[i * 2 + 1]) << 8));
        out[i] = static_cast<std::byte>(static_cast<std::uint8_t>(std::clamp((s >> 8) + 128, 0, 255)));
    }
    return out;
}

void test_audio_fingerprint_and_lookup(const std::filesystem::path& dir) {
    const auto base_44k = make_synth_pcm16(44100, 0.85, 380.0, 1150.0, 0);
    const auto shifted_44k = make_synth_pcm16(44100, 0.85, 380.0, 1150.0, 3);
    const auto resamp_22k = make_synth_pcm16(22050, 0.85, 380.0, 1150.0, 0);
    const auto u8_22k = pcm16_to_u8(resamp_22k);
    const auto distinct_44k = make_synth_pcm16(44100, 0.85, 2400.0, 600.0, 0);

    const std::uint64_t fp_base = compute_audio_fingerprint(base_44k, 44100, 1, 16);
    const std::uint64_t fp_shift = compute_audio_fingerprint(shifted_44k, 44100, 1, 16);
    const std::uint64_t fp_22k = compute_audio_fingerprint(resamp_22k, 22050, 1, 16);
    const std::uint64_t fp_u8 = compute_audio_fingerprint(u8_22k, 22050, 1, 8);
    const std::uint64_t fp_other = compute_audio_fingerprint(distinct_44k, 44100, 1, 16);

    assert(fp_base != 0);
    assert(fingerprint_distance(fp_base, fp_shift) <= 3);
    assert(fingerprint_distance(fp_base, fp_22k) <= 4);
    assert(fingerprint_distance(fp_base, fp_u8) <= 6);
    assert(fingerprint_distance(fp_base, fp_other) > 10);

    {
        std::ofstream out(dir / "fingerprints.tsv", std::ios::binary);
        out << "sfx_define\tfingerprint\n";
        out << std::format("SFX_HERO_1\t{:016x}\n", fp_base);
    }
    Dictionary dict;
    assert(dict.load(dir).has_value());
    assert(dict.fingerprint_count() == 1);

    const auto hit = dict.find_sound(AudioEvent{.crc32 = 0xDEADBEEF, .audio_fp = fp_u8, .duration_ms = 850});
    assert(hit.has_value() && hit->text == "Привет");

    const auto miss = dict.find_sound(AudioEvent{.crc32 = 0xDEADBEEF, .audio_fp = fp_other, .duration_ms = 850});
    assert(!miss.has_value());
}

void test_theme_modes_and_functional_preservation(const std::filesystem::path& dir) {
    reset_theme_presets_for_test();
    assert(!has_game_preset());

    // Register a game preset and verify default theme_mode becomes "game"
    auto& preset = mutable_game_preset();
    preset.style = SubStyle::Retro;
    preset.text_color = "#F5EDE0";
    preset.banner_bg = "#201010";
    preset.banner_rounding = 0.0f;
    assert(has_game_preset());

    const auto ini = dir / "theme_test.ini";
    {
        std::ofstream out(ini, std::ios::binary);
        out << "[General]\r\nlang = ru\r\n"
               "[Appearance]\r\ntheme_mode = game\r\ntext_color = #111111\r\n"
               "[Audio]\r\nmax_distance = 42.5\r\n"
               "[Debug]\r\nlog_unmatched_crc = 1\r\n";
    }
    init_config(ini);
    assert(config().theme_mode == "game");
    assert(config().style == SubStyle::Retro);
    assert(config().text_color == "#F5EDE0");
    assert(config().banner_bg == "#201010");
    // Functional settings must be preserved
    assert(config().lang == "ru");
    assert(std::abs(config().max_audio_distance - 42.5f) < 0.01f);
    assert(config().log_unmatched_crc == true);

    // Switching to "default" must restore core default visuals without touching functional settings
    apply_theme_mode("default");
    assert(config().theme_mode == "default");
    assert(config().style == SubStyle::Modern);
    assert(config().text_color == "#F2EDE4");
    assert(std::abs(config().banner_rounding - 6.0f) < 0.01f);
    assert(std::abs(config().border_thickness - 0.0f) < 0.01f);
    assert(config().lang == "ru");
    assert(std::abs(config().max_audio_distance - 42.5f) < 0.01f);
    assert(config().log_unmatched_crc == true);

    // Custom mode preserves border_thickness = 0.0f across config.ini round-trip
    mutable_config().theme_mode = "custom";
    mutable_config().border_thickness = 0.0f;
    save_config(ini);
    mutable_config().border_thickness = 3.0f;
    init_config(ini);
    assert(std::abs(config().border_thickness - 0.0f) < 0.01f);

    // Banner hook registration alone also enables "game" theme availability
    reset_theme_presets_for_test();
    assert(!has_game_preset());
    mark_game_banner_hook(true);
    assert(has_game_preset());
    reset_theme_presets_for_test();
}

void test_audit_fixes(const std::filesystem::path& dir) {
    // 1. NaN / Inf in config.ini must fall back to finite defaults
    reset_theme_presets_for_test();
    const auto nan_ini = dir / "nan_config.ini";
    {
        std::ofstream out(nan_ini, std::ios::binary);
        out << "[Appearance]\r\ntheme_mode = custom\r\nfont_scale = NaN\r\ntext_opacity = inf\r\n"
               "[Banner]\r\nbg_opacity = -inf\r\n"
               "[Subtitles]\r\ntail_ms = NaN\r\n";
    }
    init_config(nan_ini);
    assert(std::isfinite(config().font_scale) && std::abs(config().font_scale - 1.0f) < 0.01f);
    assert(std::isfinite(config().text_opacity) && std::abs(config().text_opacity - 0.96f) < 0.01f);
    assert(std::isfinite(config().bg_opacity) && std::abs(config().bg_opacity - 0.68f) < 0.01f);
    assert(config().ttl_tail_ms == 1200);

    // 2. Short 128-sample (16ms at 8kHz) clips must retain spectral/temporal bits (0..59)
    const auto short_a = make_synth_pcm16(8000, 0.016, 300.0, 900.0);
    const auto short_b = make_synth_pcm16(8000, 0.016, 2200.0, 400.0);
    assert(short_a.size() == 128 * 2);
    const auto fp_a = compute_audio_fingerprint(short_a, 8000, 1, 16);
    const auto fp_b = compute_audio_fingerprint(short_b, 8000, 1, 16);
    assert(fp_a != 0 && fp_b != 0);
    assert((fp_a & ((1ull << 60) - 1)) != 0);
    assert((fp_b & ((1ull << 60) - 1)) != 0);
    assert(fp_a != fp_b);

    // 3. UTF-8 BOM in subtitles.tsv / speakers.tsv + NaN duration_sec
    const auto bom_dir = dir / "bom_lang";
    std::filesystem::create_directories(bom_dir);
    {
        std::ofstream out(bom_dir / "subtitles.tsv", std::ios::binary);
        out << "\xEF\xBB\xBF"
            << "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\n"
            << "11223344\t10\tSFX_BOM\tHero\tNaN\t9\tHi\tПривет\n";
    }
    {
        std::ofstream out(bom_dir / "speakers.tsv", std::ios::binary);
        out << "\xEF\xBB\xBF"
            << "speaker_id\tdisplay_label\tcolor_hex\n"
            << "Hero\tГерой\t#FFFFFF\n";
    }
    Dictionary bom_dict;
    assert(bom_dict.load(bom_dir).has_value());
    assert(!bom_dict.find_speaker("speaker_id").has_value());
    assert(bom_dict.find_speaker("Hero").has_value());
    const auto bom_hit = bom_dict.find_sound(0x11223344u);
    assert(bom_hit.has_value() && bom_hit->ttl.count() >= 1500);

    // 4. Duplicate priority>=8 line replayed on a new source_id updates source_id
    reset_theme_presets_for_test();
    SubtitleManager sm;
    sm.on_audio(AudioEvent{.kind = AudioEvent::Kind::Play, .crc32 = 0x11223344u, .source_id = 101}, bom_dict);
    sm.push_line("Hero", "Привет", 9, std::chrono::milliseconds(5000), 202);
    // Old source_id=101 stop must NOT clear the line now owned by source_id=202
    sm.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 101}, bom_dict);
    auto lines = sm.active_lines();
    assert(lines.size() == 1 && lines[0].alpha > 0.0f);
    // New source_id=202 stop marks it for fade-out
    sm.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 202}, bom_dict);
    lines = sm.active_lines();
    assert(lines.size() == 1 && lines[0].alpha <= 1.0f);

    // 5. SRT invalid timecodes (negative / mm>=60) rejected; long Cyrillic speaker (>40 bytes) parsed
    {
        std::ofstream out(dir / "bad_times.srt", std::ios::binary);
        out << "1\n-1:00:00,000 --> 00:00:02,000\nBad negative\n\n"
            << "2\n00:65:00,000 --> 00:66:00,000\nBad minutes\n";
    }
    SrtPlayer srt;
    srt.on_media(MediaEvent{.kind = MediaEvent::Kind::Open, .name = "bad", .srt_path = dir / "bad_times.srt"}, &bom_dict);
    assert(!srt.is_active());

    {
        std::ofstream out(bom_dir / "speakers.tsv", std::ios::binary | std::ios::app);
        out << "LongGuard\tОхранник Восточного Сектора\t#FFFFFF\n";
    }
    assert(bom_dict.load(bom_dir).has_value());
    {
        std::ofstream out(dir / "long_speaker.srt", std::ios::binary);
        out << "1\n00:00:00,000 --> 00:00:05,000\nОхранник Восточного Сектора: Стой на месте!\n";
    }
    srt.on_media(MediaEvent{.kind = MediaEvent::Kind::Open, .name = "long", .srt_path = dir / "long_speaker.srt"}, &bom_dict);
    assert(srt.is_active());
    std::vector<SubtitleLine> srt_lines;
    srt.update(srt_lines);
    assert(srt_lines.size() == 1);
    assert(srt_lines[0].speaker == "LongGuard");
    assert(srt_lines[0].text == "Стой на месте!");
}

void test_fallback_resolver_and_preset_ini(const std::filesystem::path& dir) {
    // 1. Engine version is embedded from VERSION
    expect(!engine_version().empty() && engine_version() != "unknown", "engine_version embedded");

    // 2. SubtitleManager::set_fallback_resolver resolves resource_name on CRC/FP miss cleanly
    Dictionary dict;
    expect(dict.load(dir).has_value(), "load dict for fallback resolver test");
    SubtitleManager mgr;
    int calls = 0;
    mgr.set_fallback_resolver([&](const AudioEvent& ev) -> std::optional<std::string> {
        ++calls;
        if (ev.crc32 == 0xCAFEBABEu) return std::string("sfx_by_name.ogg");
        return std::nullopt;
    });
    mgr.on_audio(AudioEvent{.crc32 = 0xCAFEBABEu, .source_id = 9001}, dict);
    expect(calls == 1, "fallback resolver called once on miss");
    expect(mgr.recent_audio().size() == 1, "single recent_audio entry on resolved miss");
    expect(mgr.recent_audio().front().matched, "resolved entry marked HIT");
    expect(mgr.recent_audio().front().resource == "sfx_by_name.ogg", "resolved resource recorded");
    const auto lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "По имени", "resolved subtitle shown");

    // Unresolved miss still records single MISS
    mgr.on_audio(AudioEvent{.crc32 = 0xBAD00001u}, dict);
    expect(calls == 2, "fallback resolver called for unknown CRC");
    expect(mgr.recent_audio().size() == 2 && !mgr.recent_audio().front().matched, "unresolved stays MISS");

    // 3. profile.ini (and legacy preset.ini fallback) layering before config.ini (with F10 reload support)
    const auto cfg_dir = dir / "preset_layer";
    std::filesystem::create_directories(cfg_dir);
    const auto profile_ini = cfg_dir / "profile.ini";
    const auto user_ini = cfg_dir / "config.ini";
    {
        std::ofstream out(profile_ini, std::ios::binary);
        out << "[General]\r\nlang = ru\r\n"
               "[Appearance]\r\nstyle = retro\r\ntext_color = #112233\r\n"
               "[Audio]\r\nmax_distance = 55.0\r\n";
    }
    reset_theme_presets_for_test();
    init_config(user_ini);
    expect(has_game_preset(), "profile.ini enables game preset");
    expect(config().theme_mode == "game", "profile.ini sets default theme_mode=game");
    expect(config().style == SubStyle::Retro, "profile.ini style applied");
    expect(config().text_color == "#112233", "profile.ini text_color applied");
    expect(config().lang == "ru", "profile.ini lang applied");
    expect(std::abs(config().max_audio_distance - 55.0f) < 0.01f, "profile.ini max_distance applied");
    expect(std::filesystem::exists(user_ini), "default config.ini generated from profile.ini");

    // User functional override in config.ini survives profile.ini reload, while updated profile.ini visuals apply
    {
        std::ofstream out(user_ini, std::ios::binary);
        out << "[General]\r\nlang = en\r\n[Audio]\r\nmax_distance = 99.0\r\n";
    }
    {
        std::ofstream out(profile_ini, std::ios::binary);
        out << "[General]\r\nlang = ru\r\n"
               "[Appearance]\r\nstyle = modern\r\ntext_color = #445566\r\n"
               "[Audio]\r\nmax_distance = 55.0\r\n";
    }
    init_config(user_ini);
    expect(config().lang == "en", "config.ini lang overrides profile.ini");
    expect(std::abs(config().max_audio_distance - 99.0f) < 0.01f, "config.ini max_distance overrides profile.ini");
    expect(config().text_color == "#445566", "reloaded profile.ini visuals apply in game theme");
    expect(config().style == SubStyle::Modern, "reloaded profile.ini style applies in game theme");

    // Legacy preset.ini fallback when profile.ini is absent
    const auto legacy_dir = dir / "legacy_preset_layer";
    std::filesystem::create_directories(legacy_dir);
    {
        std::ofstream out(legacy_dir / "preset.ini", std::ios::binary);
        out << "[Appearance]\r\ntext_color = #778899\r\n";
    }
    reset_theme_presets_for_test();
    init_config(legacy_dir / "config.ini");
    expect(has_game_preset(), "legacy preset.ini fallback enables game preset");
    expect(config().text_color == "#778899", "legacy preset.ini fallback applied");
    reset_theme_presets_for_test();
}

void test_event_bus_fifo_and_eviction() {
    EventBus bus;
    expect(bus.drain().empty(), "empty EventBus drains to empty vector");

    // Push kMaxQueueSize + 5 events; oldest 5 must be evicted.
    for (std::size_t i = 0; i < EventBus::kMaxQueueSize + 5; ++i) {
        bus.push(AudioEvent{.kind = AudioEvent::Kind::Play, .crc32 = static_cast<std::uint32_t>(i)});
    }
    const auto drained = bus.drain();
    expect(drained.size() == EventBus::kMaxQueueSize, "EventBus caps queue at kMaxQueueSize");
    const auto* first = std::get_if<AudioEvent>(&drained.front());
    const auto* last = std::get_if<AudioEvent>(&drained.back());
    expect(first && first->crc32 == 5, "EventBus evicts oldest events first");
    expect(last && last->crc32 == EventBus::kMaxQueueSize + 4, "EventBus preserves newest event");
    expect(bus.drain().empty(), "EventBus is empty after drain()");
}

void test_profile_host_shutdown_hooks() {
    static std::vector<int> order;
    order.clear();

    struct DummySensor final : ISensor {
        int id;
        explicit DummySensor(int i) : id(i) {}
        std::string_view name() const noexcept override { return "Dummy"; }
        std::expected<void, std::string> init() override { return {}; }
        void shutdown() override { order.push_back(id); }
    };

    ProfileHost host;
    host.sensors.push_back(std::make_unique<DummySensor>(1));
    host.sensors.push_back(std::make_unique<DummySensor>(2));
    host.shutdown();
    expect(order == std::vector<int>({2, 1}), "ProfileHost::shutdown tears down sensors in reverse order");

    order.clear();
    ProfileHost::register_shutdown_hook([] { order.push_back(10); });
    ProfileHost::register_shutdown_hook([] { order.push_back(20); });
    ProfileHost::run_shutdown_hooks();
    expect(order == std::vector<int>({20, 10}), "ProfileHost::run_shutdown_hooks executes hooks in LIFO order");

    order.clear();
    ProfileHost::run_shutdown_hooks();
    expect(order.empty(), "ProfileHost::run_shutdown_hooks clears hooks after running");
}

void test_core_hardening_fixes(const std::filesystem::path& dir) {
    // 1. Dictionary::sound_count() counts unique entries, not 3x index maps
    const auto ddir = dir / "count_test";
    std::filesystem::create_directories(ddir);
    {
        std::ofstream out(ddir / "subtitles.tsv", std::ios::binary);
        out << "crc32\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\r\n"
            << "11223344\t101\tSFX_ONE\tHero\t2.5\t8\tHello\tПривет\r\n";
    }
    Dictionary dict;
    expect(dict.load(ddir).has_value(), "count_test dictionary loads");
    expect(dict.sound_count() == 1, "sound_count returns unique row count (not 3x)");

    // 2. DocManager::load clears stale entries when target file does not exist
    const auto docs_file = ddir / "docs.tsv";
    {
        std::ofstream out(docs_file, std::ios::binary);
        out << "doc_id\tkind\ttitle\ttext_ru\r\n"
            << "d1\tnote\tTitle\tBody\r\n";
    }
    DocManager dm;
    dm.load(docs_file);
    expect(dm.count() == 1, "DocManager loaded 1 doc");
    dm.load(ddir / "missing_docs.tsv");
    expect(dm.count() == 0, "DocManager clears stale docs on missing file");

    // 3. save_config returns true on writable file and false on directory path
    const auto cfg_file = ddir / "save_ok.ini";
    expect(save_config(cfg_file), "save_config succeeds on writable path");
    expect(!save_config(ddir), "save_config returns false when target is a directory");

    // 4. SRT whitespace-only separator line splits cues cleanly
    const auto srt_file = ddir / "ws_sep.srt";
    {
        std::ofstream out(srt_file, std::ios::binary);
        out << "1\r\n00:00:00,000 --> 00:00:05,000\r\nFirst\r\n"
            << "   \t  \r\n"
            << "2\r\n00:00:00,000 --> 00:00:05,000\r\nSecond\r\n";
    }
    SrtPlayer srt;
    srt.on_media(MediaEvent{.kind = MediaEvent::Kind::Open, .name = "ws_sep", .srt_path = srt_file}, nullptr);
    expect(srt.is_active(), "SRT with whitespace separator is active");
    std::vector<SubtitleLine> srt_out;
    srt.update(srt_out);
    expect(srt_out.size() == 2 && srt_out[0].text == "First" && srt_out[1].text == "Second",
           "SRT splits cues on whitespace-only lines");
}

void test_sidecar_cues_srt(const std::filesystem::path& base_dir) {
    const auto ddir = base_dir / "sidecar_cues";
    std::filesystem::remove_all(ddir);
    std::filesystem::create_directories(ddir / "cues");

    {
        std::ofstream sp(ddir / "speakers.tsv", std::ios::binary);
        sp << "speaker_id\tdisplay_label\tcolor_hex\n"
           << "Hero\tДжек\t#E8C468\n"
           << "Guard\tДойл\t#7FA6C9\n";
    }
    {
        std::ofstream s1(ddir / "cues" / "LONG_RADIO.srt", std::ios::binary);
        s1 << "1\n00:00:00,000 --> 00:00:00,250\nДжек: Первая фраза\n\n"
           << "2\n00:00:00,300 --> 00:00:01,500\nВторая фраза\n";
    }
    {
        std::ofstream s2(ddir / "cues" / "0xeeee0002.srt", std::ios::binary);
        s2 << "1\n00:00:00,000 --> 00:00:01,500\nДойл: По CRC\n";
    }
    {
        std::ofstream s3(ddir / "cues" / "custom_sidecar.srt", std::ios::binary);
        s3 << "1\n00:00:00,000 --> 00:00:01,500\nИз колонки 10\n";
    }
    {
        std::ofstream s4(ddir / "cues" / "EMPTY_BAD.srt", std::ios::binary);
        s4 << "not valid srt";
    }
    {
        // Both 0x<crc32>.srt and {stem}.srt exist: CRC name must win.
        std::ofstream s5a(ddir / "cues" / "PRIO_TEST.srt", std::ios::binary);
        s5a << "1\n00:00:00,000 --> 00:00:01,500\nПо имени\n";
        std::ofstream s5b(ddir / "cues" / "0xeeee0005.srt", std::ios::binary);
        s5b << "1\n00:00:00,000 --> 00:00:01,500\nПо приоритету CRC\n";
    }
    {
        std::ofstream sub(ddir / "subtitles.tsv", std::ios::binary);
        sub << "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\tcues_file\n"
            << "eeee0001\t1\tLONG_RADIO\tGuard\t5.0\t7\tFallback\tЗапасной текст\t-\t-\n"
            << "eeee0002\t2\tNO_FILE_MATCH\tGuard\t5.0\t7\tFallback2\tЗапасной 2\t-\t-\n"
            << "eeee0003\t3\tCOL10_TEST\tHero\t5.0\t7\tFallback3\tЗапасной 3\t-\tcustom_sidecar.srt\n"
            << "eeee0004\t4\tEMPTY_BAD\tGuard\t5.0\t7\tFallback4\tФоллбэк при битом SRT\t-\t-\n"
            << "eeee0005\t5\tPRIO_TEST\tGuard\t5.0\t7\tFallback5\tЗапасной 5\t-\t-\n"
            << "eeee0006\t6\tAUTOPAGE_DUR\tGuard\t9.0\t7\tLong text.\tПервое длинное предложение. Второе длинное предложение.\t-\t-\n"
            << "eeee0007\t7\tAUTOPAGE_WRAP\tGuard\t3.0\t7\tLong wrap.\tЭто первое достаточно длинное предложение для переноса. А это второе достаточно длинное предложение для переноса.\t-\t-\n";
    }

    Dictionary dict;
    expect(dict.load(ddir).has_value(), "sidecar dictionary loads");
    expect(!dict.find_sound(0xeeee0001)->cues_path.empty(), "resolves cues/<sfx_define>.srt");
    expect(!dict.find_sound(0xeeee0002)->cues_path.empty(), "resolves cues/0x<crc32>.srt");
    expect(!dict.find_sound(0xeeee0003)->cues_path.empty(), "resolves optional column 10 cues_file");
    expect(dict.find_sound(0xeeee0005)->cues_path.filename() == "0xeeee0005.srt", "0x<crc32>.srt takes precedence over {stem}.srt");

    SubtitleManager mgr;
    mutable_config().clear_on_audio_stop = true;

    // Sequential cue switching + speaker override/inheritance + dialogue focus against barks.
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0001, .source_id = 99}, dict);
    mgr.push_line("Guard", "Should be blocked by active sidecar dialogue", 4, std::chrono::seconds(5));
    auto lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].speaker == "Hero" && lines[0].text == "Первая фраза",
           "first sidecar cue plays with resolved speaker and blocks priority<=5 bark");

    std::this_thread::sleep_for(std::chrono::milliseconds(380));
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].speaker == "Guard" && lines[0].text == "Вторая фраза",
           "second sidecar cue switches and inherits entry speaker");

    // Stop event fades out matching active cue track.
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 99}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    expect(mgr.active_lines().empty(), "Stop fades out sidecar cue track");

    // Lookup by CRC and column-10 cues_file.
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0002, .source_id = 100}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].speaker == "Guard" && lines[0].text == "По CRC",
           "CRC-named sidecar cue plays");

    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0002, .source_id = 100}, dict);
    expect(mgr.active_lines().empty(), "retriggered priority<8 sidecar cue respects cooldown");

    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0003, .source_id = 101}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].speaker == "Hero" && lines[0].text == "Из колонки 10",
           "column-10 sidecar cue plays and inherits speaker");

    // Invalid/empty sidecar falls back to static TSV line.
    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0004, .source_id = 102}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Фоллбэк при битом SRT",
           "malformed sidecar falls back to static TSV text");

    // Auto-paging fallback by duration (> 8s) and by max_wrapped_lines budget (no .srt file).
    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0006, .source_id = 103}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Первое длинное предложение.",
           "auto-paging splits >8s multi-sentence line without .srt");
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 103}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    expect(mgr.active_lines().empty(), "Stop clears auto-paged cue track");

    const int saved_wrap = config().max_wrapped_lines;
    mutable_config().max_wrapped_lines = 2;
    mgr.clear_gameplay_lines();
    mgr.on_audio(AudioEvent{.crc32 = 0xeeee0007, .source_id = 104}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Это первое достаточно длинное предложение для переноса.",
           "auto-paging triggers when text exceeds max_wrapped_lines budget");
    mutable_config().max_wrapped_lines = saved_wrap;
}

void test_stage1_layers_cooldown_groups_and_memory(const std::filesystem::path& base_dir) {
    const auto ddir = base_dir / "stage1_layers";
    std::filesystem::remove_all(ddir);
    std::filesystem::create_directories(ddir / "cues");

    {
        std::ofstream sp(ddir / "speakers.tsv", std::ios::binary);
        sp << "speaker_id\tdisplay_label\tcolor_hex\n"
           << "GuardA\tОхранник А\t#E8C468\n"
           << "GuardB\tОхранник Б\t#E8C468\n"
           << "GuardC\tОхранник В\t#E8C468\n"
           << "RadioOp\tСвязист\t#7FA6C9\n";
    }
    {
        std::ofstream s1(ddir / "cues" / "0xf1000010.srt", std::ios::binary);
        s1 << "1\n00:00:00,000 --> 00:00:00,200\nСвязист: Первая часть.\n\n"
           << "2\n00:00:00,260 --> 00:00:00,500\nСвязист: Вторая часть.\n\n"
           << "3\n00:00:03,800 --> 00:00:04,500\nСвязист: После паузы.\n";
    }
    {
        std::ofstream s2(ddir / "cues" / "0xf1000011.srt", std::ios::binary);
        s2 << "1\n00:00:00,000 --> 00:00:03,000\nОхранник А: Боевой трек!\n";
    }
    {
        std::ofstream sub(ddir / "subtitles.tsv", std::ios::binary);
        sub << "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\tcues_file\tlayer\tcooldown_group\n"
            << "f1000001\t1\tBARK_P5_A\tGuardA\t2.0\t5\tAttack 1\tВ атаку!\t-\t-\tbark_tactical\tcombat_attack\n"
            << "f1000002\t2\tBARK_P4_B\tGuardB\t2.0\t4\tAttack 2\tБей его!\t-\t-\tbark_taunt\tcombat_attack\n"
            << "f1000003\t3\tBARK_OTHER_B\tGuardB\t2.0\t5\tSearch\tИщу цель.\t-\t-\tbark_tactical\tguard_search\n"
            << "f1000004\t4\tBARK_OTHER_C\tGuardC\t2.0\t5\tFlank\tОбхожу с фланга!\t-\t-\tbark_tactical\tguard_flank\n"
            << "f1000005\t5\tRADIO_1\tRadioOp\t3.0\t5\tRadio msg\tПриём, слышишь?\t-\t-\tradio\t-\n"
            << "f1000010\t10\tMONO_MEM\tRadioOp\t5.0\t8\tMono\tМонолог\t-\t-\tradio\t-\n"
            << "f1000011\t11\tBARK_CUE\tGuardA\t3.0\t6\tBark cue\tБоевой трек!\t-\t-\tbark_tactical\t-\n";
    }

    Dictionary dict;
    expect(dict.load(ddir).has_value(), "stage1 dictionary loads");
    const auto e1 = dict.find_sound(0xf1000001u);
    const auto e5 = dict.find_sound(0xf1000005u);
    expect(e1 && e1->layer == SubtitleLayer::BarkTactical && e1->cooldown_group == "combat_attack",
           "layer and cooldown_group parsed by header");
    expect(e5 && e5->layer == SubtitleLayer::Radio && e5->cooldown_group.empty(),
           "radio layer parsed and '-' cooldown_group normalized to empty");

    // 1. enable_enemies gates bark_* regardless of priority (prio=5 / prio=4).
    SubtitleManager mgr;
    mutable_config().enable_enemies = false;
    mgr.on_audio(AudioEvent{.crc32 = 0xf1000001u}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xf1000002u}, dict);
    expect(mgr.active_lines().empty(), "enable_enemies=false blocks prio=5/4 bark layers");
    mutable_config().enable_enemies = true;

    // 2. cooldown_group suppresses different speaker/text in same group.
    mgr.on_audio(AudioEvent{.crc32 = 0xf1000001u}, dict);
    mgr.on_audio(AudioEvent{.crc32 = 0xf1000002u}, dict); // same combat_attack group
    expect(mgr.active_lines().size() == 1, "cooldown_group blocks variation in same group");

    // 3. Max 2 simultaneously visible barks even from 3 distinct speakers/groups.
    mgr.on_audio(AudioEvent{.crc32 = 0xf1000003u}, dict); // GuardB, guard_search -> allowed (2)
    mgr.on_audio(AudioEvent{.crc32 = 0xf1000004u}, dict); // GuardC, guard_flank -> evicts oldest bark, still 2
    auto lines = mgr.active_lines();
    expect(lines.size() == 2, "simultaneous visible barks capped at 2");

    // 4. Radio layer (even at prio=5) preempts both entries_ and cue_tracks_ below dialogue.
    SubtitleManager focus_mgr;
    focus_mgr.on_audio(AudioEvent{.crc32 = 0xf1000011u, .source_id = 500}, dict); // prio=6 bark cue track
    expect(focus_mgr.active_lines().size() == 1, "bark cue track active");
    focus_mgr.on_audio(AudioEvent{.crc32 = 0xf1000005u, .source_id = 501}, dict); // radio layer
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    lines = focus_mgr.active_lines();
    expect(lines.size() == 1 && lines[0].layer == SubtitleLayer::Radio,
           "radio preempts prio=6 bark cue track");

    // 5. cue_tracks_ counted within max_lines limit in active_lines().
    SubtitleManager cap_mgr;
    const int saved_max = config().max_lines;
    mutable_config().max_lines = 2;
    cap_mgr.push_line("A", "Line 1", 8, std::chrono::seconds(5));
    cap_mgr.push_line("B", "Line 2", 8, std::chrono::seconds(5));
    cap_mgr.on_audio(AudioEvent{.crc32 = 0xf1000010u, .source_id = 600}, dict);
    expect(cap_mgr.active_lines().size() == 2, "active_lines caps combined entries + cue_tracks to max_lines");
    mutable_config().max_lines = saved_max;

    // 6. Cross-cue speaker memory suppresses repeated speaker within <=3s and restores after >3s.
    auto cues = SrtPlayer::load_srt(ddir / "cues" / "0xf1000010.srt", &dict);
    SrtPlayer::apply_speaker_memory(cues, "RadioOp");
    expect(cues.size() == 3, "loaded 3 cues");
    expect(cues[0].lines[0].speaker == "RadioOp", "cue 1 shows speaker");
    expect(cues[1].lines[0].speaker.empty(), "cue 2 suppresses repeated speaker within 3s");
    expect(cues[2].lines[0].speaker == "RadioOp", "cue 3 restores speaker after >3s pause");
}

void test_stage2_cursor_pause_and_ghost_cues(const std::filesystem::path& base_dir) {
    const auto ddir = base_dir / "stage2_cursor";
    std::filesystem::remove_all(ddir);
    std::filesystem::create_directories(ddir / "cues");
    std::filesystem::create_directories(ddir / "movies");

    {
        std::ofstream sp(ddir / "speakers.tsv", std::ios::binary);
        sp << "speaker_id\tdisplay_label\tcolor_hex\n"
           << "Hero\tHero\t#E8C468\n";
    }
    {
        std::ofstream s1(ddir / "cues" / "0xf2000001.srt", std::ios::binary);
        s1 << "1\n00:00:00,000 --> 00:00:00,400\nHero: Cue One\n\n"
           << "2\n00:00:02,000 --> 00:00:03,000\nHero: Cue Two\n";
    }
    {
        std::ofstream m1(ddir / "movies" / "cut.srt", std::ios::binary);
        m1 << "1\n00:00:00,000 --> 00:00:00,400\nHero: Movie One\n\n"
           << "2\n00:00:02,000 --> 00:00:03,000\nHero: Movie Two\n";
    }
    {
        std::ofstream sub(ddir / "subtitles.tsv", std::ios::binary);
        sub << "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\n"
            << "f2000001\t1\tCURSOR_TEST\tHero\t3.0\t8\tOne Two\tCue One Cue Two\n";
    }

    Dictionary dict;
    expect(dict.load(ddir).has_value(), "stage2 dict loads");

    // 1. ActiveCueTrack: Pause freezes timer so cue 1 does not expire while paused; Position jumps to cue 2.
    SubtitleManager mgr;
    mutable_config().clear_on_audio_stop = true;
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Play, .crc32 = 0xf2000001u, .source_id = 700}, dict);
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Pause, .source_id = 700}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(450));
    auto lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Cue One", "paused ActiveCueTrack stays frozen on Cue One");

    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Resume, .source_id = 700, .playback_ms = 2200}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Cue Two", "Resume with playback_ms drives ActiveCueTrack to Cue Two");

    // Position event drives cursor directly even without pause/resume.
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Position, .source_id = 700, .playback_ms = 100}, dict);
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Cue One", "Position event synchronizes ActiveCueTrack cursor");

    // Pause + Stop clears ghost cue cleanly instead of staying frozen.
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Pause, .source_id = 700}, dict);
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = 700}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(360));
    expect(mgr.active_lines().empty(), "Stop clears paused ActiveCueTrack without ghost cue");

    // 2. Regular Entry pauses and resumes cleanly without expiring during pause.
    mgr.push_line("Hero", "Short line", 8, std::chrono::milliseconds(250), 701);
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Pause, .source_id = 701}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(320));
    lines = mgr.active_lines();
    expect(lines.size() == 1 && lines[0].text == "Short line", "paused regular Entry does not expire");
    mgr.on_audio(AudioEvent{.kind = AudioEvent::Kind::Resume, .source_id = 701}, dict);
    std::this_thread::sleep_for(std::chrono::milliseconds(320));
    expect(mgr.active_lines().empty(), "resumed regular Entry expires normally");

    // 3. SrtPlayer supports Pause, Resume, and Position cursor.
    SrtPlayer srt;
    srt.on_media(MediaEvent{.kind = MediaEvent::Kind::Open, .name = "cut", .srt_path = ddir / "movies" / "cut.srt"}, &dict);
    srt.on_media(MediaEvent{.kind = MediaEvent::Kind::Pause}, &dict);
    expect(srt.is_paused(), "SrtPlayer enters paused state");
    std::this_thread::sleep_for(std::chrono::milliseconds(450));
    std::vector<SubtitleLine> out;
    srt.update(out);
    expect(out.size() == 1 && out[0].text == "Movie One", "paused SrtPlayer freezes on Movie One");

    srt.on_media(MediaEvent{.kind = MediaEvent::Kind::Resume, .playback_ms = 2300}, &dict);
    expect(!srt.is_paused(), "SrtPlayer resumes");
    srt.update(out);
    expect(out.size() == 1 && out[0].text == "Movie Two", "SrtPlayer follows audio cursor to Movie Two");
}

void test_stage3_dynamic_wrap_and_offscreen(const std::filesystem::path& base_dir) {
    const auto ddir = base_dir / "stage3_wrap";
    std::filesystem::remove_all(ddir);
    std::filesystem::create_directories(ddir);
    {
        std::ofstream sub(ddir / "subtitles.tsv", std::ios::binary);
        sub << "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\n"
            << "f3000001\t1\tMED_LINE\tGuard\t3.0\t8\tSentence one here. Sentence two here.\tПервое предложение здесь довольно заметное. Второе предложение здесь для проверки.\n";
    }
    Dictionary dict;
    expect(dict.load(ddir).has_value(), "stage3 dict loads");

    const int saved_wrap = config().max_wrapped_lines;
    const float saved_width = config().banner_max_width;
    const float saved_scale = config().font_scale;

    // Wide banner + small font -> 80-char text fits in 2 lines without auto-paging.
    mutable_config().max_wrapped_lines = 2;
    mutable_config().banner_max_width = 1.50f;
    mutable_config().font_scale = 0.8f;
    {
        SubtitleManager mgr;
        mgr.on_audio(AudioEvent{.crc32 = 0xf3000001u, .is_relative = false, .pan = 0.8f}, dict);
        const auto lines = mgr.active_lines();
        expect(lines.size() == 1 && lines[0].text.find("Второе предложение") != std::string::npos,
               "wide banner + small font does not auto-page 80-char text");
        expect(lines[0].offscreen, "3D panned voice sets offscreen flag");
    }

    // Narrow banner + large font -> same 80-char text exceeds 2-line budget and auto-pages.
    mutable_config().banner_max_width = 0.60f;
    mutable_config().font_scale = 1.5f;
    {
        SubtitleManager mgr;
        mgr.on_audio(AudioEvent{.crc32 = 0xf3000001u, .is_relative = true}, dict);
        const auto lines = mgr.active_lines();
        expect(lines.size() == 1 && lines[0].text == "Первое предложение здесь довольно заметное.",
               "narrow banner + large font triggers auto-paging");
        expect(!lines[0].offscreen, "relative voice is not marked offscreen");
    }

    mutable_config().max_wrapped_lines = saved_wrap;
    mutable_config().banner_max_width = saved_width;
    mutable_config().font_scale = saved_scale;
}

} // namespace

int main() {
    const auto dir = make_temp_lang_dir();
    test_dictionary_multi_mode(dir);
    test_subtitle_manager_eviction_and_pan(dir);
    test_srt_player_dynamic_speaker(dir);
    test_audio_stop_clears_only_stopped_source(dir);
    test_subtitle_manager_dialogue_focus(dir);
    test_util_doc_and_config_roundtrip(dir);
    test_theme_modes_and_functional_preservation(dir);
    test_audio_fingerprint_and_lookup(dir);
    test_audit_fixes(dir);
    test_input_capture_logic(dir);
    test_fallback_resolver_and_preset_ini(dir);
    test_event_bus_fifo_and_eviction();
    test_profile_host_shutdown_hooks();
    test_core_hardening_fixes(dir);
    test_sidecar_cues_srt(dir);
    test_stage1_layers_cooldown_groups_and_memory(dir);
    test_stage2_cursor_pause_and_ghost_cues(dir);
    test_stage3_dynamic_wrap_and_offscreen(dir);
    std::filesystem::remove_all(dir);
    std::cout << "All RetroCC core tests passed.\n";
    return 0;
}
