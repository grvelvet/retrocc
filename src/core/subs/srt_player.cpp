#include "retrocc/srt_player.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <optional>
#include <string_view>

#include "retrocc/dictionary.hpp"
#include "retrocc/log.hpp"
#include "retrocc/util.hpp"

namespace retrocc {
namespace {

std::optional<std::chrono::milliseconds> parse_srt_time(std::string_view sv) {
    while (!sv.empty() && sv.front() == ' ') sv.remove_prefix(1);
    while (!sv.empty() && sv.back() == ' ') sv.remove_suffix(1);
    if (sv.size() < 12) return std::nullopt;

    auto parse_part = [](std::string_view p) -> std::optional<int> {
        if (p.empty()) return std::nullopt;
        for (unsigned char ch : p) {
            if (!std::isdigit(ch)) return std::nullopt;
        }
        int v{};
        const auto [ptr, ec] = std::from_chars(p.data(), p.data() + p.size(), v);
        if (ec != std::errc{} || ptr != p.data() + p.size() || v < 0) return std::nullopt;
        return v;
    };

    if (sv[2] != ':' || sv[5] != ':' || (sv[8] != ',' && sv[8] != '.')) return std::nullopt;
    const auto hh = parse_part(sv.substr(0, 2));
    const auto mm = parse_part(sv.substr(3, 2));
    const auto ss = parse_part(sv.substr(6, 2));
    const auto ms = parse_part(sv.substr(9, 3));
    if (!hh || !mm || !ss || !ms || *mm >= 60 || *ss >= 60) return std::nullopt;

    return std::chrono::hours(*hh) + std::chrono::minutes(*mm) + std::chrono::seconds(*ss) +
           std::chrono::milliseconds(*ms);
}

std::pair<std::string, std::string> split_speaker(std::string_view line, const Dictionary* dict) {
    const auto colon = line.find(':');
    if (colon != std::string_view::npos && colon > 0 && colon <= 80) {
        const std::string_view prefix = line.substr(0, colon);
        // Ignore timecodes like "12:34" or URLs like "http://"
        const bool is_time_or_url = std::isdigit(static_cast<unsigned char>(prefix.front())) ||
                                    line.substr(colon).starts_with("://");
        if (!is_time_or_url) {
            std::string_view rest = line.substr(colon + 1);
            while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);

            if (prefix == "CC") return {"CC", std::string(rest)};
            if (prefix == "Voice" || prefix == "Голос") return {"NPC", std::string(rest)};
            if (prefix == "Announcer" || prefix == "Диктор") return {"Announcer", std::string(rest)};
            if (dict) {
                if (auto id = dict->find_speaker_by_label(prefix)) {
                    return {std::move(*id), std::string(rest)};
                }
            }
        }
    }
    return {"", std::string(line)};
}

} // namespace

std::vector<SrtPlayer::Cue> SrtPlayer::load_srt(const std::filesystem::path& path, const Dictionary* dict) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};

    std::vector<Cue> cues;
    std::string raw_line;
    std::vector<std::string> block;

    auto flush_block = [&] {
        if (block.size() < 2) {
            block.clear();
            return;
        }
        std::size_t time_idx = 0;
        if (block[0].find("-->") == std::string::npos) {
            if (block.size() < 3 || block[1].find("-->") == std::string::npos) {
                block.clear();
                return;
            }
            time_idx = 1;
        }
        const std::string_view tline = block[time_idx];
        const auto arrow = tline.find("-->");
        const auto start = parse_srt_time(tline.substr(0, arrow));
        const auto end = parse_srt_time(tline.substr(arrow + 3));
        if (start && end && *end > *start) {
            Cue c{.start = *start, .end = *end};
            for (std::size_t i = time_idx + 1; i < block.size(); ++i) {
                if (!block[i].empty()) {
                    auto [spk, txt] = split_speaker(block[i], dict);
                    c.lines.push_back({std::move(spk), std::move(txt), 1.0f, 0.0f});
                }
            }
            if (!c.lines.empty()) cues.push_back(std::move(c));
        }
        block.clear();
    };

    bool first_line = true;
    while (std::getline(in, raw_line)) {
        if (first_line) {
            first_line = false;
            if (raw_line.starts_with("\xEF\xBB\xBF")) raw_line.erase(0, 3);
        }
        if (!raw_line.empty() && raw_line.back() == '\r') raw_line.pop_back();
        const bool is_blank = std::all_of(raw_line.begin(), raw_line.end(),
                                          [](unsigned char c) { return std::isspace(c) != 0; });
        if (is_blank) flush_block();
        else block.push_back(std::move(raw_line));
    }
    flush_block();
    return cues;
}

void SrtPlayer::apply_speaker_memory(std::vector<Cue>& cues, std::string_view default_speaker,
                                     std::chrono::milliseconds pause_reset) {
    std::string last_speaker;
    std::chrono::milliseconds last_end{};
    bool has_last = false;

    for (auto& cue : cues) {
        if (has_last && (cue.start - last_end) > pause_reset) {
            last_speaker.clear();
        }
        for (auto& ln : cue.lines) {
            if (ln.speaker == "CC") {
                last_speaker.clear();
                continue;
            }
            std::string logical = ln.speaker;
            if (logical.empty()) {
                if (!default_speaker.empty()) logical = std::string(default_speaker);
                else if (!last_speaker.empty()) logical = last_speaker;
            }
            if (logical.empty()) continue;

            if (logical == last_speaker) {
                ln.speaker.clear();
            } else {
                ln.speaker = logical;
                last_speaker = std::move(logical);
            }
        }
        last_end = cue.end;
        has_last = true;
    }
}

void SrtPlayer::on_media(const MediaEvent& ev, const Dictionary* dict) {
    const auto now = std::chrono::steady_clock::now();
    switch (ev.kind) {
    case MediaEvent::Kind::Open: {
        auto cues = load_srt(ev.srt_path, dict);
        std::error_code ec;
        log("srt_player: open '{}' -> {} ({} cues)", ev.name,
            std::filesystem::exists(ev.srt_path, ec) ? ev.srt_path.filename().string() : "no .srt", cues.size());
        if (cues.empty()) {
            active_ = false;
            cues_.clear();
            return;
        }
        apply_speaker_memory(cues);
        std::chrono::milliseconds max_e{};
        for (const auto& c : cues) max_e = std::max(max_e, c.end);
        active_ = true;
        synced_to_audio_ = false;
        media_name_ = ev.name;
        clock_.start(now);
        if (ev.playback_ms >= 0) clock_.sync_position(now, ev.playback_ms);
        max_end_ = max_e;
        cues_ = std::move(cues);
        break;
    }
    case MediaEvent::Kind::SyncAudio: {
        if (active_ && !synced_to_audio_) {
            const auto lag_ms = clock_.elapsed(now).count();
            clock_.start(now);
            if (ev.playback_ms >= 0) clock_.sync_position(now, ev.playback_ms);
            synced_to_audio_ = true;
            log("srt_player: audio sync '{}' (+{} ms)", media_name_, lag_ms);
        }
        break;
    }
    case MediaEvent::Kind::Pause: {
        if (active_) clock_.pause(now, ev.playback_ms);
        break;
    }
    case MediaEvent::Kind::Resume: {
        if (active_) clock_.resume(now, ev.playback_ms);
        break;
    }
    case MediaEvent::Kind::Position: {
        if (active_ && ev.playback_ms >= 0) clock_.sync_position(now, ev.playback_ms);
        break;
    }
    case MediaEvent::Kind::Close: {
        if (active_) {
            const auto elapsed = clock_.elapsed(now);
            log("srt_player: stopped '{}' at {:.2f}s", media_name_, elapsed.count() / 1000.0);
            active_ = false;
            clock_ = {};
            cues_.clear();
        }
        break;
    }
    }
}

void SrtPlayer::update(std::vector<SubtitleLine>& out_lines) {
    out_lines.clear();
    if (!active_) return;

    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = clock_.elapsed(now);
    if (!clock_.paused && elapsed > max_end_ + std::chrono::seconds(1)) {
        log("srt_player: finished '{}' at {:.2f}s", media_name_, elapsed.count() / 1000.0);
        active_ = false;
        clock_ = {};
        cues_.clear();
        return;
    }

    for (const auto& cue : cues_) {
        if (elapsed >= cue.start && elapsed <= cue.end) {
            const float age_ms = static_cast<float>((elapsed - cue.start).count());
            const float rem_ms = static_cast<float>((cue.end - elapsed).count());
            const auto anim = compute_subtitle_anim(age_ms, rem_ms);
            for (const auto& ln : cue.lines) {
                out_lines.push_back({ln.speaker, ln.text, anim.alpha, anim.slide, ln.layer});
            }
        }
    }
}

} // namespace retrocc
