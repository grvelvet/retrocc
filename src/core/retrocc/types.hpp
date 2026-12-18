#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace retrocc {

enum class SubStyle {
    Modern, // Smooth serif + feathered gradient banner
    Retro,  // Crisp point-sampled pixel serif + chiseled glyph gradient + bevel banner
};

struct AudioEvent {
    enum class Kind { Play, Stop };
    Kind kind{Kind::Play};
    std::uint32_t crc32{0};
    std::uint64_t source_id{0};
    float distance{0.0f};
    bool is_relative{true};
    std::uint32_t sfx_id{0};
    std::string resource_name{};
    float pan{0.0f}; // -1.0 (left) .. 0.0 (center) .. +1.0 (right)
    std::uint64_t audio_fp{0};
    std::uint32_t sample_rate{0};
    std::uint16_t channels{0};
    std::uint16_t bits_per_sample{0};
    std::uint32_t duration_ms{0};
};

struct MediaEvent {
    enum class Kind { Open, SyncAudio, Close };
    Kind kind{Kind::Open};
    std::string name;
    std::filesystem::path srt_path;
};

struct DocumentEvent {
    std::string doc_id;
    bool open{true};
};

struct UiTextEvent {
    std::string text;
    bool already_localized{false};
};

using Event = std::variant<AudioEvent, MediaEvent, DocumentEvent, UiTextEvent>;

struct SubtitleLine {
    std::string speaker;
    std::string text;
    float alpha{1.0f};
    float slide{0.0f};
};

struct SubtitleSnapshot {
    bool movie_mode{false};
    std::vector<SubtitleLine> lines;
};

struct HudLine {
    std::string text;
    float alpha{1.0f};
    float slide{0.0f};
};

struct DocCard {
    std::string title;
    std::string body;
    float alpha{1.0f};
};

} // namespace retrocc
