#pragma once
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace retrocc {

constexpr float kSubtitleFadeInMs = 130.0f;
constexpr float kSubtitleFadeOutMs = 320.0f;

struct SubtitleAnim {
    float alpha{1.0f};
    float slide{0.0f}; // 1.0 at start -> 0.0 settled (ease-out)
};

inline SubtitleAnim compute_subtitle_anim(float age_ms, float rem_ms,
                                          float fade_in_ms = kSubtitleFadeInMs,
                                          float fade_out_ms = kSubtitleFadeOutMs) noexcept {
    const float fade_in = std::clamp(age_ms / fade_in_ms, 0.0f, 1.0f);
    const float fade_out = std::clamp(rem_ms / fade_out_ms, 0.0f, 1.0f);
    const float inv = 1.0f - fade_in;
    return {std::min(fade_in, fade_out), inv * inv};
}

struct RgbColor {
    float r{0.0f};
    float g{0.0f};
    float b{0.0f};
};

inline std::string to_lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline std::optional<RgbColor> parse_hex_rgb(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6) return std::nullopt;
    std::uint32_t rgb{};
    const auto [ptr, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), rgb, 16);
    if (ec != std::errc{} || ptr != hex.data() + hex.size()) return std::nullopt;
    return RgbColor{
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
    };
}

} // namespace retrocc
