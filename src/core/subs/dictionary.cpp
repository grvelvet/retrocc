#include "retrocc/dictionary.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <fstream>
#include <ranges>
#include <unordered_set>

#include "retrocc/config.hpp"
#include "retrocc/fingerprint.hpp"
#include "retrocc/log.hpp"
#include "retrocc/util.hpp"

namespace retrocc {
namespace {

// subtitles.tsv: crc32_u8 sfx_id sfx_define speaker duration_sec priority text_en text_ru [fingerprint] [cues_file]
enum SubCol : std::size_t { kCrcU8, kId, kDefine, kSpeaker, kDuration, kPriority, kTextEn, kTextRu, kFingerprint, kCuesFile, kSubMax };

std::string_view stem_of_define(std::string_view def) {
    if (const auto slash = def.find_last_of("/\\"); slash != std::string_view::npos) {
        def.remove_prefix(slash + 1);
    }
    if (const auto dot = def.rfind('.'); dot != std::string_view::npos && dot > 0) {
        def = def.substr(0, dot);
    }
    return def;
}

std::filesystem::path utf8_path(std::string_view sv) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(sv.data()), sv.size()));
}

std::filesystem::path resolve_cues_path(const std::filesystem::path& lang_dir,
                                        std::string_view sfx_define,
                                        std::uint32_t crc,
                                        std::string_view cues_col) {
    std::error_code ec;
    auto exists_file = [&](const std::filesystem::path& p) {
        ec.clear();
        return std::filesystem::is_regular_file(p, ec);
    };

    if (!cues_col.empty() && cues_col != "-") {
        const auto rel = utf8_path(cues_col);
        const auto direct = lang_dir / rel;
        if (exists_file(direct)) return direct;
        if (cues_col.find_first_of("/\\") == std::string_view::npos) {
            const auto in_cues = lang_dir / "cues" / rel;
            if (exists_file(in_cues)) return in_cues;
        }
    }

    const auto cues_dir = lang_dir / "cues";
    if (crc != 0) {
        const auto by_crc_prefixed = cues_dir / std::format("0x{:08x}.srt", crc);
        if (exists_file(by_crc_prefixed)) return by_crc_prefixed;
        const auto by_crc_bare = cues_dir / std::format("{:08x}.srt", crc);
        if (exists_file(by_crc_bare)) return by_crc_bare;
    }

    if (!sfx_define.empty()) {
        const std::string_view stem = stem_of_define(sfx_define);
        if (!stem.empty()) {
            const auto by_def = cues_dir / utf8_path(std::format("{}.srt", stem));
            if (exists_file(by_def)) return by_def;
        }
    }
    return {};
}

std::string path_utf8_name(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool is_canonical_crc_srt(std::string_view name) {
    if (name.size() != 14 || !name.starts_with("0x") || !name.ends_with(".srt")) return false;
    for (std::size_t i = 2; i < 10; ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

std::optional<std::uint32_t> parse_hex(std::string_view s) {
    if (s.empty()) return std::nullopt;
    std::uint32_t v{};
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    if (ec != std::errc{} || p != s.data() + s.size()) return std::nullopt;
    return v;
}

std::optional<std::uint64_t> parse_hex64(std::string_view s) {
    if (s.empty() || s == "-") return std::nullopt;
    if (s.starts_with("0x") || s.starts_with("0X")) s.remove_prefix(2);
    if (s.empty()) return std::nullopt;
    std::uint64_t v{};
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v, 16);
    if (ec != std::errc{} || p != s.data() + s.size() || v == 0) return std::nullopt;
    return v;
}

int parse_int(std::string_view s, int fallback = 0) {
    int v{};
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    return (ec == std::errc{}) ? v : fallback;
}

double parse_double(std::string_view s, double fallback = 2.0) {
    if (s.empty()) return fallback;
    if (s.front() == '+') s.remove_prefix(1);
    double v{};
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr == s.data() || !std::isfinite(v)) return fallback;
    return std::clamp(v, 0.0, 3600.0);
}

void strip_bom(std::string& line, bool& first) {
    if (first) {
        first = false;
        if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
    }
}

void parse_hex_color(std::string_view hex, SpeakerStyle& st) {
    if (const auto c = parse_hex_rgb(hex)) {
        st.r = c->r;
        st.g = c->g;
        st.b = c->b;
    }
}

} // namespace

std::expected<void, std::string> Dictionary::load(const std::filesystem::path& lang_dir) {
    const auto subs_path = lang_dir / "subtitles.tsv";
    std::ifstream in(subs_path, std::ios::binary);
    if (!in) return std::unexpected(std::format("cannot open {}", subs_path.string()));

    entries_.clear();
    sounds_.clear();
    sounds_by_id_.clear();
    sounds_by_name_.clear();
    fingerprints_.clear();
    ui_.clear();
    speakers_.clear();

    std::optional<std::size_t> col_fp;
    std::optional<std::size_t> col_cues;
    std::optional<std::size_t> col_layer;
    std::optional<std::size_t> col_group;

    std::string line;
    bool first_sub = true;
    if (std::getline(in, line)) {
        strip_bom(line, first_sub); // header
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::size_t hi = 0;
        for (auto part : line | std::views::split('\t')) {
            std::string_view sv(part.begin(), part.end());
            while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
            while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.remove_suffix(1);
            const std::string low = to_lower_ascii(sv);
            if (low == "fingerprint") col_fp = hi;
            else if (low == "cues_file" || low == "cues") col_cues = hi;
            else if (low == "layer") col_layer = hi;
            else if (low == "cooldown_group") col_group = hi;
            ++hi;
        }
        auto claimed = [&](std::size_t idx) {
            return col_fp == idx || col_cues == idx || col_layer == idx || col_group == idx;
        };
        if (!col_fp && !claimed(kFingerprint)) col_fp = kFingerprint;
        if (!col_cues && !claimed(kCuesFile)) col_cues = kCuesFile;
    }

    std::vector<std::string_view> col;
    col.reserve(16);
    while (std::getline(in, line)) {
        strip_bom(line, first_sub);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        col.clear();
        for (auto part : line | std::views::split('\t')) {
            col.emplace_back(part.begin(), part.end());
        }
        if (col.size() < kFingerprint) continue;
        const std::string_view text = !col[kTextRu].empty() ? col[kTextRu] : col[kTextEn];
        if (text.empty()) continue;

        auto opt_col = [&](std::optional<std::size_t> c) -> std::string_view {
            return (c && *c < col.size()) ? col[*c] : std::string_view{};
        };

        const double dur = parse_double(col[kDuration], 2.0);
        std::size_t utf8_chars = 0;
        for (unsigned char ch : text) {
            if ((ch & 0xC0u) != 0x80u) ++utf8_chars;
        }
        const int audio_ms = static_cast<int>(dur * 1000.0) + config().ttl_tail_ms;
        const int read_ms = static_cast<int>(utf8_chars) * 50;
        const int ms = std::clamp(std::max(audio_ms, read_ms), 1500, 30000);
        const auto dur_ms = static_cast<std::uint32_t>(std::max(0.0, dur * 1000.0));
        const auto crc_opt = parse_hex(col[kCrcU8]);
        const std::uint32_t crc_val = (crc_opt && *crc_opt != 0) ? *crc_opt : 0u;
        const int prio = parse_int(col[kPriority], 1);
        const std::string_view fp_col = opt_col(col_fp);
        const std::string_view cues_col = opt_col(col_cues);
        const std::string_view layer_col = opt_col(col_layer);
        std::string_view group_col = opt_col(col_group);
        while (!group_col.empty() && (group_col.front() == ' ' || group_col.front() == '\t')) group_col.remove_prefix(1);
        while (!group_col.empty() && (group_col.back() == ' ' || group_col.back() == '\t')) group_col.remove_suffix(1);
        if (group_col == "-") group_col = {};

        const SubtitleLayer layer = parse_subtitle_layer(layer_col).value_or(infer_subtitle_layer(col[kSpeaker], prio));
        const std::size_t idx = entries_.size();
        entries_.push_back({
            .sfx_define = std::string(col[kDefine]),
            .speaker = std::string(col[kSpeaker]),
            .text = std::string(text),
            .priority = prio,
            .ttl = std::chrono::milliseconds(ms),
            .duration_ms = dur_ms,
            .cues_path = resolve_cues_path(lang_dir, col[kDefine], crc_val, cues_col),
            .layer = layer,
            .cooldown_group = std::string(group_col),
        });

        if (crc_val != 0) {
            sounds_.try_emplace(crc_val, idx);
        }
        if (const int sid = parse_int(col[kId], 0); sid > 0) {
            sounds_by_id_.try_emplace(static_cast<std::uint32_t>(sid), idx);
        }
        if (!col[kDefine].empty()) {
            const std::string low_def = to_lower_ascii(col[kDefine]);
            sounds_by_name_.try_emplace(low_def, idx);
            std::string_view stem(low_def);
            if (const auto slash = stem.find_last_of("/\\"); slash != std::string_view::npos) {
                stem.remove_prefix(slash + 1);
            }
            if (const auto dot = stem.rfind('.'); dot != std::string_view::npos && dot > 0) {
                stem = stem.substr(0, dot);
            }
            if (!stem.empty() && stem != low_def) {
                sounds_by_name_.try_emplace(std::string(stem), idx);
            }
        }
        if (!fp_col.empty()) {
            if (auto fp = parse_hex64(fp_col)) {
                fingerprints_.push_back({*fp, dur_ms, idx});
            }
        }
    }

    // Optional sidecar fingerprints.tsv: (key_crc_or_define \t hex64_fp)
    if (std::ifstream fp_in(lang_dir / "fingerprints.tsv", std::ios::binary); fp_in) {
        std::string fline;
        bool first_fp = true;
        if (std::getline(fp_in, fline)) strip_bom(fline, first_fp); // header
        while (std::getline(fp_in, fline)) {
            strip_bom(fline, first_fp);
            if (!fline.empty() && fline.back() == '\r') fline.pop_back();
            const auto tab = fline.find('\t');
            if (tab == std::string::npos) continue;
            const std::string_view key = std::string_view(fline).substr(0, tab);
            const std::string_view fp_sv = std::string_view(fline).substr(tab + 1);
            const auto fp = parse_hex64(fp_sv);
            if (!fp || key.empty()) continue;

            std::optional<std::size_t> target_idx;
            if (auto crc = parse_hex(key); crc && *crc != 0) {
                if (const auto it = sounds_.find(*crc); it != sounds_.end()) target_idx = it->second;
            }
            if (!target_idx) {
                const std::string low = to_lower_ascii(key);
                if (const auto it = sounds_by_name_.find(low); it != sounds_by_name_.end()) target_idx = it->second;
            }
            if (target_idx) {
                fingerprints_.push_back({*fp, entries_[*target_idx].duration_ms, *target_idx});
            }
        }
    }

    // Optional ui.tsv: key_en_lower \t text_localized
    if (std::ifstream ui_in(lang_dir / "ui.tsv", std::ios::binary); ui_in) {
        std::string uline;
        bool first_ui = true;
        if (std::getline(ui_in, uline)) strip_bom(uline, first_ui);
        while (std::getline(ui_in, uline)) {
            strip_bom(uline, first_ui);
            if (!uline.empty() && uline.back() == '\r') uline.pop_back();
            const auto tab = uline.find('\t');
            if (tab == std::string::npos) continue;
            auto k = uline.substr(0, tab);
            auto v = uline.substr(tab + 1);
            if (!k.empty() && !v.empty()) ui_.try_emplace(std::move(k), std::move(v));
        }
    }

    // Optional speakers.tsv: speaker_id \t display_label \t #RRGGBB
    if (std::ifstream sp_in(lang_dir / "speakers.tsv", std::ios::binary); sp_in) {
        std::string sline;
        bool first_sp = true;
        while (std::getline(sp_in, sline)) {
            strip_bom(sline, first_sp);
            if (!sline.empty() && sline.back() == '\r') sline.pop_back();
            if (sline.empty() || sline.front() == '#' || sline.starts_with("speaker_id\t")) continue;
            std::array<std::string_view, 3> col{};
            std::size_t i = 0;
            for (auto part : sline | std::views::split('\t')) {
                if (i == 3) break;
                col[i++] = std::string_view(part.begin(), part.end());
            }
            if (i >= 2 && !col[0].empty() && !col[1].empty()) {
                SpeakerStyle st{.label = std::string(col[1])};
                if (i >= 3 && !col[2].empty()) parse_hex_color(col[2], st);
                speakers_.try_emplace(std::string(col[0]), std::move(st));
            }
        }
    }

    if (sounds_.empty() && sounds_by_id_.empty() && sounds_by_name_.empty()) {
        return std::unexpected("subtitles.tsv contains no valid entries");
    }

    std::error_code ec;
    const auto cues_dir = lang_dir / "cues";
    if (std::filesystem::is_directory(cues_dir, ec)) {
        std::unordered_set<std::string> matched_cues;
        for (const auto& e : entries_) {
            if (!e.cues_path.empty()) {
                matched_cues.insert(to_lower_ascii(path_utf8_name(e.cues_path.filename())));
            }
        }
        std::size_t loaded_files = 0;
        for (const auto& de : std::filesystem::directory_iterator(cues_dir, ec)) {
            if (ec || !de.is_regular_file(ec)) continue;
            const std::string ext = to_lower_ascii(path_utf8_name(de.path().extension()));
            if (ext != ".srt") continue;
            const std::string fname = path_utf8_name(de.path().filename());
            const std::string low_name = to_lower_ascii(fname);
            if (matched_cues.contains(low_name)) {
                ++loaded_files;
            } else {
                log("WARN dictionary: orphan cues file cues/{}", fname);
            }
            if (!is_canonical_crc_srt(fname)) {
                log("WARN dictionary: non-canonical cues filename cues/{} (expected 0x<crc32>.srt)", fname);
            }
        }
        log("dictionary: loaded {} sidecar cue file(s) from cues/", loaded_files);
    }
    return {};
}

std::optional<SoundEntry> Dictionary::find_sound(std::uint32_t crc32) const {
    if (const auto it = sounds_.find(crc32); it != sounds_.end()) return entries_[it->second];
    return std::nullopt;
}

std::optional<SoundEntry> Dictionary::find_sound_by_id(std::uint32_t sfx_id) const {
    if (const auto it = sounds_by_id_.find(sfx_id); it != sounds_by_id_.end()) return entries_[it->second];
    return std::nullopt;
}

std::optional<SoundEntry> Dictionary::find_sound_by_name(std::string_view resource_name) const {
    if (resource_name.empty()) return std::nullopt;
    const std::string low = to_lower_ascii(resource_name);
    if (const auto it = sounds_by_name_.find(low); it != sounds_by_name_.end()) return entries_[it->second];
    std::string_view sv(low);
    if (const auto slash = sv.find_last_of("/\\"); slash != std::string_view::npos) {
        sv.remove_prefix(slash + 1);
    }
    if (const auto dot = sv.rfind('.'); dot != std::string_view::npos && dot > 0) {
        sv = sv.substr(0, dot);
    }
    if (const auto it = sounds_by_name_.find(sv); it != sounds_by_name_.end()) return entries_[it->second];
    return std::nullopt;
}

std::optional<SoundEntry> Dictionary::find_sound_by_fingerprint(std::uint64_t fp, std::uint32_t duration_ms,
                                                                int max_hamming) const {
    if (fp == 0 || fingerprints_.empty()) return std::nullopt;

    const FingerprintEntry* best = nullptr;
    int best_dist = max_hamming + 1;
    std::uint32_t best_dur_diff = UINT32_MAX;

    for (const auto& fe : fingerprints_) {
        const int d = fingerprint_distance(fp, fe.fp);
        if (d > max_hamming) continue;
        if (duration_ms > 250 && fe.duration_ms > 250) {
            const std::uint32_t lo = std::min(duration_ms, fe.duration_ms);
            const std::uint32_t hi = std::max(duration_ms, fe.duration_ms);
            if (hi > static_cast<std::uint64_t>(lo) * 4) continue;
        }
        const std::uint32_t dur_diff = (duration_ms > 0 && fe.duration_ms > 0)
                                           ? (duration_ms > fe.duration_ms ? duration_ms - fe.duration_ms
                                                                           : fe.duration_ms - duration_ms)
                                           : 0;
        if (d < best_dist || (d == best_dist && dur_diff < best_dur_diff)) {
            best_dist = d;
            best_dur_diff = dur_diff;
            best = &fe;
        }
    }
    if (best) return entries_[best->entry_idx];
    return std::nullopt;
}

std::optional<SoundEntry> Dictionary::find_sound(const AudioEvent& ev, const char** out_match_kind) const {
    auto matched = [&](std::optional<SoundEntry> e, const char* kind) -> std::optional<SoundEntry> {
        if (e && out_match_kind) *out_match_kind = kind;
        return e;
    };
    // Level 1: exact match (CRC32 -> sfx_id -> resource_name)
    if (ev.crc32 != 0) {
        if (auto e = find_sound(ev.crc32)) return matched(std::move(e), "CRC");
    }
    if (ev.sfx_id != 0) {
        if (auto e = find_sound_by_id(ev.sfx_id)) return matched(std::move(e), "ID");
    }
    if (!ev.resource_name.empty()) {
        if (auto e = find_sound_by_name(ev.resource_name)) return matched(std::move(e), "RES");
    }
    // Level 2: perceptual audio fingerprint fallback
    if (ev.audio_fp != 0) {
        if (auto e = find_sound_by_fingerprint(ev.audio_fp, ev.duration_ms)) return matched(std::move(e), "FP");
    }
    if (out_match_kind) *out_match_kind = "MISS";
    return std::nullopt;
}

std::optional<std::string> Dictionary::find_ui(std::string_view key) const {
    if (const auto it = ui_.find(key); it != ui_.end()) return it->second;
    return std::nullopt;
}

std::optional<SpeakerStyle> Dictionary::find_speaker(std::string_view speaker) const {
    if (const auto it = speakers_.find(speaker); it != speakers_.end()) return it->second;
    return std::nullopt;
}

std::optional<std::string> Dictionary::find_speaker_by_label(std::string_view label) const {
    if (speakers_.contains(label)) return std::string(label);
    for (const auto& [id, st] : speakers_) {
        if (st.label == label) return id;
    }
    return std::nullopt;
}

} // namespace retrocc
