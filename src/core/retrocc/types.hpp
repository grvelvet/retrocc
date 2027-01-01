#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace retrocc {

enum class SubStyle {
    Modern, // Smooth serif + feathered gradient banner
    Retro,  // Crisp point-sampled pixel serif + chiseled glyph gradient + bevel banner
};

enum class SubtitleLayer {
    Dialogue,
    Radio,
    BarkTactical,
    BarkTaunt,
    Effort,
    Ambient,
    Sfx,
};

inline constexpr bool is_bark_layer(SubtitleLayer l) noexcept {
    return l == SubtitleLayer::BarkTactical || l == SubtitleLayer::BarkTaunt || l == SubtitleLayer::Effort;
}

inline constexpr bool is_dialogue_focus_layer(SubtitleLayer l) noexcept {
    return l == SubtitleLayer::Dialogue || l == SubtitleLayer::Radio;
}

inline constexpr SubtitleLayer infer_subtitle_layer(std::string_view speaker, int priority) noexcept {
    if (speaker == "CC" || priority <= 0) return SubtitleLayer::Sfx;
    if (priority >= 7) return SubtitleLayer::Dialogue;
    if (priority == 6) return SubtitleLayer::BarkTactical;
    if (priority == 5 || priority == 2) return SubtitleLayer::BarkTaunt;
    if (priority == 3 || priority == 4) return SubtitleLayer::Ambient;
    return SubtitleLayer::Effort;
}

inline std::optional<SubtitleLayer> parse_subtitle_layer(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.remove_suffix(1);
    if (sv.empty() || sv == "-") return std::nullopt;
    auto eq_ci = [](std::string_view a, std::string_view b) noexcept {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            unsigned char ca = static_cast<unsigned char>(a[i]);
            unsigned char cb = static_cast<unsigned char>(b[i]);
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
            if (ca != cb) return false;
        }
        return true;
    };
    if (eq_ci(sv, "dialogue")) return SubtitleLayer::Dialogue;
    if (eq_ci(sv, "radio")) return SubtitleLayer::Radio;
    if (eq_ci(sv, "bark_tactical")) return SubtitleLayer::BarkTactical;
    if (eq_ci(sv, "bark_taunt")) return SubtitleLayer::BarkTaunt;
    if (eq_ci(sv, "effort")) return SubtitleLayer::Effort;
    if (eq_ci(sv, "ambient")) return SubtitleLayer::Ambient;
    if (eq_ci(sv, "sfx")) return SubtitleLayer::Sfx;
    return std::nullopt;
}

struct AudioEvent {
    enum class Kind { Play, Stop, Pause, Resume, Position };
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
    std::int64_t playback_ms{-1}; // >= 0 when backend reports real audio playback position
};

struct MediaEvent {
    enum class Kind { Open, SyncAudio, Pause, Resume, Position, Close };
    Kind kind{Kind::Open};
    std::string name;
    std::filesystem::path srt_path;
    std::int64_t playback_ms{-1};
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
    SubtitleLayer layer{SubtitleLayer::Dialogue};
    bool offscreen{false};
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
