#pragma once
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "retrocc/types.hpp"

namespace retrocc {

struct SoundEntry {
    std::string sfx_define;
    std::string speaker;
    std::string text;
    int priority{0};
    std::chrono::milliseconds ttl{3000};
    std::uint32_t duration_ms{0};
    std::filesystem::path cues_path{};
    SubtitleLayer layer{SubtitleLayer::Dialogue};
    std::string cooldown_group{};
};

struct SpeakerStyle {
    std::string label;
    float r{0.86f};
    float g{0.78f};
    float b{0.65f};
};

// Loads UTF-8 dictionaries from <game_dir>/retrocc/lang/<lang>/
class Dictionary {
public:
    std::expected<void, std::string> load(const std::filesystem::path& lang_dir);

    std::optional<SoundEntry> find_sound(std::uint32_t crc32) const;
    std::optional<SoundEntry> find_sound_by_id(std::uint32_t sfx_id) const;
    std::optional<SoundEntry> find_sound_by_name(std::string_view resource_name) const;
    std::optional<SoundEntry> find_sound_by_fingerprint(std::uint64_t fp, std::uint32_t duration_ms = 0,
                                                        int max_hamming = 8) const;
    std::optional<SoundEntry> find_sound(const AudioEvent& ev, const char** out_match_kind = nullptr) const;
    std::optional<std::string> find_ui(std::string_view key) const;
    std::optional<SpeakerStyle> find_speaker(std::string_view speaker) const;
    std::optional<std::string> find_speaker_by_label(std::string_view label) const;

    std::size_t sound_count() const noexcept { return entries_.size(); }
    std::size_t fingerprint_count() const noexcept { return fingerprints_.size(); }
    std::size_t ui_count() const noexcept { return ui_.size(); }

private:
    struct StringHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view sv) const noexcept {
            return std::hash<std::string_view>{}(sv);
        }
    };

    struct FingerprintEntry {
        std::uint64_t fp{0};
        std::uint32_t duration_ms{0};
        std::size_t entry_idx{0};
    };

    std::vector<SoundEntry> entries_;
    std::unordered_map<std::uint32_t, std::size_t> sounds_;
    std::unordered_map<std::uint32_t, std::size_t> sounds_by_id_;
    std::unordered_map<std::string, std::size_t, StringHash, std::equal_to<>> sounds_by_name_;
    std::vector<FingerprintEntry> fingerprints_;
    std::unordered_map<std::string, std::string, StringHash, std::equal_to<>> ui_;
    std::unordered_map<std::string, SpeakerStyle, StringHash, std::equal_to<>> speakers_;
};

} // namespace retrocc
