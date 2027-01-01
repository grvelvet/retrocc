#include "waveout_sensor.hpp"
#include "audio_common.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <unordered_map>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"

namespace retrocc::backends::waveout {
namespace {

struct WaveFormatInfo {
    std::uint32_t sample_rate{0};
    std::uint16_t channels{0};
    std::uint16_t bits_per_sample{0};
};

struct State {
    std::mutex mtx;
    std::atomic<EventBus*> bus{nullptr};
    safetyhook::InlineHook open;
    safetyhook::InlineHook write;
    safetyhook::InlineHook pause;
    safetyhook::InlineHook restart;
    safetyhook::InlineHook reset;
    safetyhook::InlineHook close;
    std::unordered_map<HWAVEOUT, WaveFormatInfo> formats;
};

// Intentionally leaked to avoid ~InlineHook() under OS Loader Lock on process exit.
State& st() {
    static State& s = *new State;
    return s;
}

std::uint64_t handle_to_id(HWAVEOUT hwo) noexcept {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(hwo));
}

MMRESULT WINAPI hk_waveOutOpen(LPHWAVEOUT phwo, UINT uDeviceID, LPCWAVEFORMATEX pwfx,
                               DWORD_PTR dwCallback, DWORD_PTR dwInstance, DWORD fdwOpen) {
    auto& s = st();
    const MMRESULT res = s.open.stdcall<MMRESULT>(phwo, uDeviceID, pwfx, dwCallback, dwInstance, fdwOpen);
    if (res == MMSYSERR_NOERROR && (fdwOpen & WAVE_FORMAT_QUERY) == 0 && phwo && *phwo && pwfx &&
        pwfx->wFormatTag == WAVE_FORMAT_PCM) {
        std::scoped_lock lock(s.mtx);
        s.formats[*phwo] = WaveFormatInfo{
            .sample_rate = pwfx->nSamplesPerSec,
            .channels = pwfx->nChannels,
            .bits_per_sample = pwfx->wBitsPerSample,
        };
    }
    return res;
}

constexpr std::size_t kMaxCrcBytes = 4u * 1024u * 1024u;
constexpr std::size_t kMaxFingerprintBytes = 512u * 1024u;

MMRESULT WINAPI hk_waveOutWrite(HWAVEOUT hwo, LPWAVEHDR pwh, UINT cbwh) {
    auto& s = st();
    if (EventBus* bus = s.bus.load(std::memory_order_acquire);
        bus && hwo && pwh && pwh->lpData && pwh->dwBufferLength > 0 && pwh->dwBufferLength <= kMaxCrcBytes) {
        WaveFormatInfo fmt{};
        bool has_fmt = false;
        {
            std::scoped_lock lock(s.mtx);
            if (auto it = s.formats.find(hwo); it != s.formats.end()) {
                fmt = it->second;
                has_fmt = true;
            }
        }
        if (has_fmt && fmt.sample_rate > 0 && fmt.channels > 0 && fmt.bits_per_sample > 0) {
            const std::span<const std::byte> pcm(
                reinterpret_cast<const std::byte*>(pwh->lpData), pwh->dwBufferLength);
            const auto digest = PcmDigest::compute(
                pcm, fmt.sample_rate, fmt.channels, fmt.bits_per_sample,
                pwh->dwBufferLength <= kMaxFingerprintBytes);
            if (EventBus* cur_bus = s.bus.load(std::memory_order_acquire)) {
                cur_bus->push(digest.to_play_event(handle_to_id(hwo), 0.0f, true, 0.0f));
            }
        }
    }
    return s.write.stdcall<MMRESULT>(hwo, pwh, cbwh);
}

MMRESULT WINAPI hk_waveOutPause(HWAVEOUT hwo) {
    auto& s = st();
    const MMRESULT res = s.pause.stdcall<MMRESULT>(hwo);
    if (res == MMSYSERR_NOERROR && hwo) {
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(AudioEvent{.kind = AudioEvent::Kind::Pause, .source_id = handle_to_id(hwo)});
        }
    }
    return res;
}

MMRESULT WINAPI hk_waveOutRestart(HWAVEOUT hwo) {
    auto& s = st();
    const MMRESULT res = s.restart.stdcall<MMRESULT>(hwo);
    if (res == MMSYSERR_NOERROR && hwo) {
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(AudioEvent{.kind = AudioEvent::Kind::Resume, .source_id = handle_to_id(hwo)});
        }
    }
    return res;
}

MMRESULT WINAPI hk_waveOutReset(HWAVEOUT hwo) {
    auto& s = st();
    if (EventBus* bus = s.bus.load(std::memory_order_acquire); bus && hwo) {
        bus->push(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = handle_to_id(hwo)});
    }
    return s.reset.stdcall<MMRESULT>(hwo);
}

MMRESULT WINAPI hk_waveOutClose(HWAVEOUT hwo) {
    auto& s = st();
    if (hwo) {
        {
            std::scoped_lock lock(s.mtx);
            s.formats.erase(hwo);
        }
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = handle_to_id(hwo)});
        }
    }
    return s.close.stdcall<MMRESULT>(hwo);
}

} // namespace

WaveOutSensor::WaveOutSensor(EventBus& bus) {
    st().bus.store(&bus, std::memory_order_release);
}

std::expected<void, std::string> WaveOutSensor::init() {
    HMODULE mod = GetModuleHandleA("winmm.dll");
    if (!mod) mod = LoadLibraryA("winmm.dll");
    if (!mod) return std::unexpected("winmm.dll not loaded");

    auto* p_open = reinterpret_cast<void*>(GetProcAddress(mod, "waveOutOpen"));
    auto* p_write = reinterpret_cast<void*>(GetProcAddress(mod, "waveOutWrite"));
    auto* p_pause = reinterpret_cast<void*>(GetProcAddress(mod, "waveOutPause"));
    auto* p_restart = reinterpret_cast<void*>(GetProcAddress(mod, "waveOutRestart"));
    auto* p_reset = reinterpret_cast<void*>(GetProcAddress(mod, "waveOutReset"));
    auto* p_close = reinterpret_cast<void*>(GetProcAddress(mod, "waveOutClose"));
    if (!p_open || !p_write) {
        return std::unexpected("waveOutOpen/waveOutWrite not found in winmm.dll");
    }

    auto& s = st();
    const bool ok_open = install_inline_hook(s.open, p_open, reinterpret_cast<void*>(&hk_waveOutOpen));
    const bool ok_write = ok_open && install_inline_hook(s.write, p_write, reinterpret_cast<void*>(&hk_waveOutWrite));
    if (!ok_open || !ok_write) {
        s.write = {};
        s.open = {};
        return std::unexpected("failed to hook waveOutOpen/waveOutWrite");
    }
    if (p_pause) install_inline_hook(s.pause, p_pause, reinterpret_cast<void*>(&hk_waveOutPause));
    if (p_restart) install_inline_hook(s.restart, p_restart, reinterpret_cast<void*>(&hk_waveOutRestart));
    if (p_reset) install_inline_hook(s.reset, p_reset, reinterpret_cast<void*>(&hk_waveOutReset));
    if (p_close) install_inline_hook(s.close, p_close, reinterpret_cast<void*>(&hk_waveOutClose));

    log("waveout_sensor: hooked winmm.dll waveOutOpen/waveOutWrite");
    return {};
}

void WaveOutSensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.close = {};
    s.reset = {};
    s.restart = {};
    s.pause = {};
    s.write = {};
    s.open = {};
    std::scoped_lock lock(s.mtx);
    s.formats.clear();
}

} // namespace retrocc::backends::waveout
