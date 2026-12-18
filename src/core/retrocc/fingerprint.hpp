#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace retrocc {

// Computes a 64-bit perceptual audio fingerprint from raw PCM (8-bit unsigned or 16-bit signed).
// Robust to resampling, 8/16-bit conversion, mono/stereo downmix, and small sample shifts.
// Returns 0 if format is unsupported, buffer is silent, or clip is too short (< 8 ms).
std::uint64_t compute_audio_fingerprint(std::span<const std::byte> pcm,
                                        std::uint32_t sample_rate,
                                        std::uint16_t channels,
                                        std::uint16_t bits_per_sample);

// Computes approximate clip duration in milliseconds from raw PCM byte length.
std::uint32_t compute_pcm_duration_ms(std::size_t byte_len,
                                      std::uint32_t sample_rate,
                                      std::uint16_t channels,
                                      std::uint16_t bits_per_sample) noexcept;

// Hamming distance between two 64-bit fingerprints.
int fingerprint_distance(std::uint64_t a, std::uint64_t b) noexcept;

} // namespace retrocc
