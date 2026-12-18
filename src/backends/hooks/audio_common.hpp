#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

#include "retrocc/crc32.hpp"
#include "retrocc/fingerprint.hpp"
#include "retrocc/types.hpp"

namespace retrocc::backends {

struct PcmDigest {
    std::uint32_t crc{0};
    std::uint64_t fp{0};
    std::uint32_t sample_rate{0};
    std::uint16_t channels{0};
    std::uint16_t bits_per_sample{0};
    std::uint32_t duration_ms{0};

    static PcmDigest compute(std::span<const std::byte> pcm, std::uint32_t sr,
                             std::uint16_t ch, std::uint16_t bps, bool with_fp = true) {
        PcmDigest d{
            .crc = crc32(pcm),
            .sample_rate = sr,
            .channels = ch,
            .bits_per_sample = bps,
        };
        if (sr > 0 && ch > 0 && bps > 0) {
            d.duration_ms = compute_pcm_duration_ms(pcm.size(), sr, ch, bps);
            if (with_fp) d.fp = compute_audio_fingerprint(pcm, sr, ch, bps);
        }
        return d;
    }

    AudioEvent to_play_event(std::uint64_t source_id, float distance, bool is_relative, float pan) const {
        return AudioEvent{
            .kind = AudioEvent::Kind::Play,
            .crc32 = crc,
            .source_id = source_id,
            .distance = distance,
            .is_relative = is_relative,
            .pan = pan,
            .audio_fp = fp,
            .sample_rate = sample_rate,
            .channels = channels,
            .bits_per_sample = bits_per_sample,
            .duration_ms = duration_ms,
        };
    }
};

// Computes stereo pan in [-1, 1] from source-minus-listener delta and listener right vector.
inline float compute_spatial_pan(float dx, float dy, float dz, float rx, float ry, float rz, float dist) noexcept {
    if (dist <= 0.001f) return 0.0f;
    const float rlen = std::hypot(rx, ry, rz);
    if (rlen <= 0.001f) return 0.0f;
    return std::clamp((dx * rx + dy * ry + dz * rz) / (dist * rlen), -1.0f, 1.0f);
}

} // namespace retrocc::backends
