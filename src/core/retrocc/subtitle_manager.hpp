#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "retrocc/dictionary.hpp"
#include "retrocc/srt_player.hpp"
#include "retrocc/types.hpp"

namespace retrocc {

class SubtitleManager {
public:
    // Optional callback invoked on audio lookup miss (when resource_name is empty) to resolve an engine-level sound name.
    using FallbackResolver = std::function<std::optional<std::string>(const AudioEvent&)>;
    void set_fallback_resolver(FallbackResolver resolver);

    void on_audio(const AudioEvent& ev, const Dictionary& dict);
    void on_ui_text(const UiTextEvent& ev, const Dictionary& dict);

    void push_line(std::string speaker, std::string text, int priority,
                   std::chrono::milliseconds ttl = std::chrono::seconds(3),
                   std::uint64_t source_id = 0,
                   float distance_alpha = 1.0f,
                   std::chrono::milliseconds speech_dur = std::chrono::milliseconds{0},
                   std::optional<SubtitleLayer> layer = std::nullopt,
                   std::string_view cooldown_group = {},
                   bool offscreen = false);
    void push_hud(std::string text, std::chrono::milliseconds ttl = std::chrono::milliseconds(2600));
    void clear_gameplay_lines();

    struct RecentAudio {
        std::uint32_t crc32{0};
        std::uint32_t sfx_id{0};
        std::uint64_t audio_fp{0};
        bool matched{false};
        const char* match_kind{"MISS"};
        bool is_relative{true};
        float distance{0.0f};
        float pan{0.0f};
        std::string speaker;
        std::string text;
        std::string resource;
    };

    std::vector<SubtitleLine> active_lines() const;
    void active_lines(std::vector<SubtitleLine>& out) const;
    std::vector<HudLine> active_hud() const;
    void active_hud(std::vector<HudLine>& out) const;
    const std::deque<RecentAudio>& recent_audio() const noexcept { return recent_audio_; }
    void clear_recent_audio() { recent_audio_.clear(); }

private:
    struct Entry {
        std::string speaker;
        std::string text;
        int priority{0};
        SubtitleLayer layer{SubtitleLayer::Dialogue};
        std::uint64_t source_id{0};
        std::uint64_t play_seq{0};
        float distance_alpha{1.0f};
        bool offscreen{false};
        std::chrono::steady_clock::time_point shown_at;
        std::chrono::steady_clock::time_point expires;
        std::chrono::steady_clock::time_point speech_end;
        bool paused{false};
        std::chrono::steady_clock::time_point paused_at{};
    };

    struct HudEntry {
        std::string text;
        std::chrono::steady_clock::time_point shown_at;
        std::chrono::steady_clock::time_point expires;
        std::chrono::steady_clock::time_point speech_end;
    };

    struct ActiveCueTrack {
        std::string default_speaker;
        int priority{0};
        SubtitleLayer layer{SubtitleLayer::Dialogue};
        std::uint64_t source_id{0};
        std::uint64_t play_seq{0};
        float distance_alpha{1.0f};
        bool offscreen{false};
        std::uint32_t crc32{0};
        std::string sfx_define;
        PlaybackClock clock{};
        std::chrono::milliseconds max_end{};
        std::vector<SrtPlayer::Cue> cues;
    };

    mutable std::vector<Entry> entries_;
    mutable std::vector<ActiveCueTrack> cue_tracks_;
    std::uint64_t next_play_seq_{1};
    mutable std::vector<HudEntry> hud_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> hud_seen_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> line_seen_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> speaker_seen_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> group_seen_;
    std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> crc_seen_;
    std::unordered_set<std::uint32_t> logged_unmatched_crcs_;
    std::deque<RecentAudio> recent_audio_;
    FallbackResolver fallback_resolver_{};
};

} // namespace retrocc
