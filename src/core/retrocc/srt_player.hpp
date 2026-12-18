#pragma once
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "retrocc/types.hpp"

namespace retrocc {

class Dictionary;

// Game-agnostic .srt parser and steady_clock playback timer.
class SrtPlayer {
public:
    void on_media(const MediaEvent& ev, const Dictionary* dict = nullptr);
    void update(std::vector<SubtitleLine>& out_lines);
    bool is_active() const noexcept { return active_; }

private:
    struct Cue {
        std::chrono::milliseconds start{};
        std::chrono::milliseconds end{};
        std::vector<SubtitleLine> lines;
    };

    static std::vector<Cue> load_srt(const std::filesystem::path& path, const Dictionary* dict);

    bool active_{false};
    bool synced_to_audio_{false};
    std::string media_name_;
    std::chrono::steady_clock::time_point started_at_{};
    std::chrono::milliseconds max_end_{};
    std::vector<Cue> cues_;
};

} // namespace retrocc
