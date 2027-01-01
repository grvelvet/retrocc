#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "retrocc/types.hpp"

namespace retrocc {

class Dictionary;

// Pause-aware playback clock driven by an optional backend audio cursor (ms)
// with a freezable steady_clock fallback when no cursor is available.
struct PlaybackClock {
    std::chrono::steady_clock::time_point started_at{};
    bool paused{false};
    std::chrono::steady_clock::time_point paused_at{};
    std::chrono::milliseconds paused_accum{0};
    bool has_audio_cursor{false};
    std::chrono::milliseconds audio_cursor_ms{0};
    std::chrono::steady_clock::time_point audio_cursor_at{};

    void start(std::chrono::steady_clock::time_point now) noexcept {
        started_at = now;
        paused = false;
        paused_at = {};
        paused_accum = std::chrono::milliseconds{0};
        has_audio_cursor = false;
        audio_cursor_ms = std::chrono::milliseconds{0};
        audio_cursor_at = {};
    }

    void pause(std::chrono::steady_clock::time_point now, std::int64_t pos_ms = -1) noexcept {
        if (pos_ms >= 0) {
            has_audio_cursor = true;
            audio_cursor_ms = std::chrono::milliseconds(pos_ms);
            audio_cursor_at = now;
        } else if (has_audio_cursor && !paused) {
            const auto dt = std::chrono::duration_cast<std::chrono::milliseconds>(now - audio_cursor_at);
            if (dt.count() > 0) audio_cursor_ms += dt;
            audio_cursor_at = now;
        }
        if (!paused) {
            paused = true;
            paused_at = now;
        }
    }

    void resume(std::chrono::steady_clock::time_point now, std::int64_t pos_ms = -1) noexcept {
        if (paused) {
            const auto delta = std::chrono::duration_cast<std::chrono::milliseconds>(now - paused_at);
            if (delta.count() > 0) paused_accum += delta;
            paused = false;
        }
        if (pos_ms >= 0) {
            has_audio_cursor = true;
            audio_cursor_ms = std::chrono::milliseconds(pos_ms);
            audio_cursor_at = now;
        } else if (has_audio_cursor) {
            audio_cursor_at = now;
        }
    }

    void sync_position(std::chrono::steady_clock::time_point now, std::int64_t pos_ms) noexcept {
        if (pos_ms < 0) return;
        has_audio_cursor = true;
        audio_cursor_ms = std::chrono::milliseconds(pos_ms);
        audio_cursor_at = now;
    }

    std::chrono::milliseconds elapsed(std::chrono::steady_clock::time_point now) const noexcept {
        if (has_audio_cursor) {
            if (paused) return audio_cursor_ms;
            const auto dt = std::chrono::duration_cast<std::chrono::milliseconds>(now - audio_cursor_at);
            return audio_cursor_ms + std::max(std::chrono::milliseconds{0}, dt);
        }
        const auto ref = paused ? paused_at : now;
        const auto raw = std::chrono::duration_cast<std::chrono::milliseconds>(ref - started_at) - paused_accum;
        return std::max(std::chrono::milliseconds{0}, raw);
    }
};

// Game-agnostic .srt parser and cursor/pause-aware playback timer.
class SrtPlayer {
public:
    struct Cue {
        std::chrono::milliseconds start{};
        std::chrono::milliseconds end{};
        std::vector<SubtitleLine> lines;
    };

    static std::vector<Cue> load_srt(const std::filesystem::path& path, const Dictionary* dict);
    // Suppresses repeated speaker prefixes across consecutive cues of the same speaker
    // unless the speaker changes or the gap exceeds `pause_reset`.
    static void apply_speaker_memory(std::vector<Cue>& cues, std::string_view default_speaker = {},
                                     std::chrono::milliseconds pause_reset = std::chrono::milliseconds(3000));

    void on_media(const MediaEvent& ev, const Dictionary* dict = nullptr);
    void update(std::vector<SubtitleLine>& out_lines);
    bool is_active() const noexcept { return active_; }
    bool is_paused() const noexcept { return clock_.paused; }

private:
    bool active_{false};
    bool synced_to_audio_{false};
    std::string media_name_;
    PlaybackClock clock_{};
    std::chrono::milliseconds max_end_{};
    std::vector<Cue> cues_;
};

} // namespace retrocc
