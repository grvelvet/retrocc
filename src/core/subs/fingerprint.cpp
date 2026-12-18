#include "retrocc/fingerprint.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

namespace retrocc {
namespace {

constexpr std::uint32_t kTargetRate = 8000;
constexpr std::size_t kNumFrames = 16;
constexpr std::size_t kNumBands = 5;
constexpr std::array<float, kNumBands> kBandFreqs{250.0f, 500.0f, 1000.0f, 1800.0f, 3000.0f};

float goertzel_power(std::span<const float> frame, float freq_hz) {
    const std::size_t n = frame.size();
    if (n < 4) return 0.0f;
    const float omega = 2.0f * std::numbers::pi_v<float> * freq_hz / static_cast<float>(kTargetRate);
    const float coeff = 2.0f * std::cos(omega);
    const float denom = static_cast<float>(n - 1);
    float s0 = 0.0f;
    float s1 = 0.0f;
    float s2 = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const float w = 0.5f * (1.0f - std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / denom));
        s0 = frame[i] * w + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::max(0.0f, s1 * s1 + s2 * s2 - coeff * s1 * s2);
}

} // namespace

std::uint32_t compute_pcm_duration_ms(std::size_t byte_len,
                                      std::uint32_t sample_rate,
                                      std::uint16_t channels,
                                      std::uint16_t bits_per_sample) noexcept {
    if (sample_rate == 0 || channels == 0 || (bits_per_sample != 8 && bits_per_sample != 16)) return 0;
    const std::size_t bytes_per_frame = static_cast<std::size_t>(channels) * (bits_per_sample / 8);
    if (bytes_per_frame == 0) return 0;
    const std::size_t frames = byte_len / bytes_per_frame;
    return static_cast<std::uint32_t>((frames * 1000ull) / sample_rate);
}

int fingerprint_distance(std::uint64_t a, std::uint64_t b) noexcept {
    return std::popcount(a ^ b);
}

std::uint64_t compute_audio_fingerprint(std::span<const std::byte> pcm,
                                        std::uint32_t sample_rate,
                                        std::uint16_t channels,
                                        std::uint16_t bits_per_sample) {
    if (pcm.empty() || sample_rate < 4000 || sample_rate > 192000 ||
        channels == 0 || channels > 8 || (bits_per_sample != 8 && bits_per_sample != 16)) {
        return 0;
    }

    const std::size_t bytes_per_sample = bits_per_sample / 8;
    const std::size_t frame_bytes = static_cast<std::size_t>(channels) * bytes_per_sample;
    const std::size_t total_frames = pcm.size() / frame_bytes;
    if (total_frames == 0) return 0;

    // Limit scan to at most 4 seconds to bound CPU on very long buffers while finding leading sound.
    const std::size_t scan_frames = std::min(total_frames, static_cast<std::size_t>(sample_rate) * 4);
    std::vector<float> mono(scan_frames);
    float peak = 0.0f;

    const auto* raw = pcm.data();
    for (std::size_t i = 0; i < scan_frames; ++i) {
        float sum = 0.0f;
        const std::byte* fptr = raw + i * frame_bytes;
        if (bits_per_sample == 16) {
            for (std::uint16_t c = 0; c < channels; ++c) {
                std::int16_t v{};
                std::memcpy(&v, fptr + c * 2, 2);
                sum += static_cast<float>(v) / 32768.0f;
            }
        } else {
            for (std::uint16_t c = 0; c < channels; ++c) {
                const auto u = std::to_integer<std::uint8_t>(fptr[c]);
                sum += (static_cast<float>(u) - 128.0f) / 128.0f;
            }
        }
        const float m = sum / static_cast<float>(channels);
        mono[i] = m;
        peak = std::max(peak, std::abs(m));
    }

    if (peak < 1e-4f) return 0;

    // Trim leading silence below 5% of peak (-26 dB) and trailing silence below 2%.
    const float lead_thresh = peak * 0.05f;
    std::size_t start_idx = 0;
    while (start_idx < scan_frames && std::abs(mono[start_idx]) < lead_thresh) ++start_idx;
    if (start_idx >= scan_frames) return 0;

    const float trail_thresh = peak * 0.02f;
    std::size_t end_idx = scan_frames;
    while (end_idx > start_idx + 1 && std::abs(mono[end_idx - 1]) < trail_thresh) --end_idx;

    const std::size_t active_in = end_idx - start_idx;
    const double active_ms_approx = (static_cast<double>(active_in) * 1000.0) / static_cast<double>(sample_rate);

    // Resample up to 1.0 second (8000 samples at 8 kHz) via linear interpolation, normalized to [-1, 1].
    const double step = static_cast<double>(sample_rate) / static_cast<double>(kTargetRate);
    const std::size_t out_len = std::min<std::size_t>(
        kTargetRate, static_cast<std::size_t>(static_cast<double>(active_in) / step));
    if (out_len < 64) return 0; // < 8 ms

    std::vector<float> resampled(out_len);
    const float inv_peak = 1.0f / peak;
    for (std::size_t i = 0; i < out_len; ++i) {
        const double src = static_cast<double>(i) * step;
        const std::size_t idx = start_idx + static_cast<std::size_t>(src);
        const float frac = static_cast<float>(src - std::floor(src));
        const float a = mono[std::min(idx, scan_frames - 1)];
        const float b = mono[std::min(idx + 1, scan_frames - 1)];
        resampled[i] = (a + (b - a) * frac) * inv_peak;
    }

    // Extract 16 overlapping frames across the resampled window.
    const std::size_t frame_len = (out_len < 256)
                                      ? std::max<std::size_t>(16, out_len / 4)
                                      : std::size_t{256};
    const std::size_t span_avail = out_len - frame_len;
    const std::size_t hop = (span_avail > 0) ? std::max<std::size_t>(1, span_avail / (kNumFrames - 1)) : 0;

    std::array<std::array<float, kNumBands>, kNumFrames> energies{};
    std::array<float, kNumBands> band_totals{};
    for (std::size_t t = 0; t < kNumFrames; ++t) {
        const std::size_t off = std::min(t * hop, span_avail);
        const auto frame = std::span<const float>(resampled).subspan(off, frame_len);
        for (std::size_t b = 0; b < kNumBands; ++b) {
            const float e = goertzel_power(frame, kBandFreqs[b]);
            energies[t][b] = e;
            band_totals[b] += e;
        }
    }

    // 60 bits: Haitsma-Kalker spectral-temporal energy differences (15 transitions x 4 band pairs).
    std::uint64_t fp = 0;
    int bit = 0;
    for (std::size_t t = 1; t < kNumFrames; ++t) {
        for (std::size_t b = 0; b + 1 < kNumBands; ++b) {
            const float d_cur = energies[t][b] - energies[t][b + 1];
            const float d_prev = energies[t - 1][b] - energies[t - 1][b + 1];
            if (d_cur > d_prev) {
                fp |= (1ull << bit);
            }
            ++bit;
        }
    }

    // 4 bits (60..63): coarse duration & envelope descriptors (helps separate short clicks vs long clips).
    const std::size_t half = out_len / 2;
    double rms1 = 0.0;
    double rms2 = 0.0;
    for (std::size_t i = 0; i < half; ++i) rms1 += resampled[i] * resampled[i];
    for (std::size_t i = half; i < out_len; ++i) rms2 += resampled[i] * resampled[i];

    if (active_ms_approx >= 250.0) fp |= (1ull << 60);
    if (active_ms_approx >= 600.0) fp |= (1ull << 61);
    if (rms2 > rms1) fp |= (1ull << 62);
    if ((band_totals[3] + band_totals[4]) > (band_totals[0] + band_totals[1])) fp |= (1ull << 63);

    // Ensure non-zero sentinel for valid non-silent audio.
    if (fp == 0) fp = 1;
    return fp;
}

} // namespace retrocc
