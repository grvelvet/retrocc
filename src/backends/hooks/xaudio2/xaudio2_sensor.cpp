#include "xaudio2_sensor.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/crc32.hpp"
#include "retrocc/fingerprint.hpp"
#include "retrocc/log.hpp"

namespace retrocc::backends::xaudio2 {
namespace {

struct XAudio2Buffer {
    UINT32 Flags;
    UINT32 AudioBytes;
    const BYTE* pAudioData;
    UINT32 PlayBegin;
    UINT32 PlayLength;
    UINT32 LoopBegin;
    UINT32 LoopLength;
    UINT32 LoopCount;
    void* pContext;
};

constexpr std::size_t kIdxCreateSourceVoice = 5;
constexpr std::size_t kIdxDestroyVoice = 18;
constexpr std::size_t kIdxStop = 20;
constexpr std::size_t kIdxSubmitSourceBuffer = 21;
constexpr std::size_t kIdxFlushSourceBuffers = 22;
constexpr UINT32 kXAudio2EndOfStream = 0x0040;
constexpr std::size_t kMaxCrcBytes = 4u * 1024u * 1024u;
constexpr std::size_t kMaxFingerprintBytes = 512 * 1024;

struct WaveFmt {
    std::uint32_t sample_rate{0};
    std::uint16_t channels{0};
    std::uint16_t bits_per_sample{0};
};

struct State {
    std::mutex mtx;
    std::atomic<EventBus*> bus{nullptr};
    safetyhook::InlineHook create_fn;
    safetyhook::InlineHook create_source_voice;
    safetyhook::InlineHook destroy_voice;
    safetyhook::InlineHook stop;
    safetyhook::InlineHook submit_source_buffer;
    safetyhook::InlineHook flush_source_buffers;
    std::unordered_map<void*, WaveFmt> voice_formats;
    std::unordered_set<void*> streaming_voices;
    std::unordered_map<std::uint32_t, std::uint64_t> crc_to_fp;
};

State& st() {
    static State& s = *new State;
    return s;
}

void push_voice_stop(void* voice) {
    auto& s = st();
    if (EventBus* bus = s.bus.load(std::memory_order_acquire); bus != nullptr && voice != nullptr) {
        bus->push(AudioEvent{
            .kind = AudioEvent::Kind::Stop,
            .source_id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(voice)),
        });
    }
}

void WINAPI hk_DestroyVoice(void* voice) {
    auto& s = st();
    {
        std::scoped_lock lock(s.mtx);
        s.voice_formats.erase(voice);
        s.streaming_voices.erase(voice);
    }
    push_voice_stop(voice);
    s.destroy_voice.stdcall<void>(voice);
}

HRESULT WINAPI hk_Stop(void* voice, UINT32 flags, UINT32 op_set) {
    push_voice_stop(voice);
    return st().stop.stdcall<HRESULT>(voice, flags, op_set);
}

HRESULT WINAPI hk_FlushSourceBuffers(void* voice) {
    {
        auto& s = st();
        std::scoped_lock lock(s.mtx);
        s.streaming_voices.erase(voice);
    }
    push_voice_stop(voice);
    return st().flush_source_buffers.stdcall<HRESULT>(voice);
}

HRESULT WINAPI hk_SubmitSourceBuffer(void* voice, const XAudio2Buffer* buf, const void* wma) {
    auto& s = st();
    if (s.bus.load(std::memory_order_acquire) != nullptr && buf != nullptr && buf->pAudioData != nullptr &&
        buf->AudioBytes > 0 && buf->AudioBytes <= kMaxCrcBytes) {
        const auto bytes = std::span(reinterpret_cast<const std::byte*>(buf->pAudioData),
                                     static_cast<std::size_t>(buf->AudioBytes));
        const std::uint32_t crc = crc32(bytes);
        WaveFmt fmt{};
        std::uint64_t fp = 0;
        bool fp_cached = false;
        bool is_stream_chunk = (bytes.size() > kMaxFingerprintBytes);
        const bool is_eos = (buf->Flags & kXAudio2EndOfStream) != 0;
        {
            std::scoped_lock lock(s.mtx);
            if (const auto it = s.voice_formats.find(voice); it != s.voice_formats.end()) fmt = it->second;
            if (!is_eos && s.streaming_voices.contains(voice)) {
                is_stream_chunk = true;
            }
            if (!is_eos) s.streaming_voices.insert(voice);
            if (const auto it = s.crc_to_fp.find(crc); it != s.crc_to_fp.end()) {
                fp = it->second;
                fp_cached = true;
            }
        }
        const std::uint32_t dur_ms = compute_pcm_duration_ms(bytes.size(), fmt.sample_rate, fmt.channels, fmt.bits_per_sample);
        if (!is_stream_chunk && !fp_cached && fmt.sample_rate > 0) {
            fp = compute_audio_fingerprint(bytes, fmt.sample_rate, fmt.channels, fmt.bits_per_sample);
            std::scoped_lock lock(s.mtx);
            if (s.crc_to_fp.size() < 8192) s.crc_to_fp.emplace(crc, fp);
        }
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(AudioEvent{
                .kind = AudioEvent::Kind::Play,
                .crc32 = crc,
                .source_id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(voice)),
                .distance = 0.0f,
                .is_relative = true,
                .audio_fp = fp,
                .sample_rate = fmt.sample_rate,
                .channels = fmt.channels,
                .bits_per_sample = fmt.bits_per_sample,
                .duration_ms = dur_ms,
            });
        }
    }
    return s.submit_source_buffer.stdcall<HRESULT>(voice, buf, wma);
}

HRESULT WINAPI hk_CreateSourceVoice(void* xa2, void** out_voice, const void* fmt, UINT32 flags,
                                    float max_freq_ratio, void* cb, const void* sends, const void* fx) {
    auto& s = st();
    const HRESULT hr = s.create_source_voice.stdcall<HRESULT>(
        xa2, out_voice, fmt, flags, max_freq_ratio, cb, sends, fx);
    if (SUCCEEDED(hr) && out_voice && *out_voice) {
        std::scoped_lock lock(s.mtx);
        if (fmt != nullptr) {
            const auto* wfx = static_cast<const WAVEFORMATEX*>(fmt);
            s.voice_formats[*out_voice] = {wfx->nSamplesPerSec, wfx->nChannels, wfx->wBitsPerSample};
        }
        if (!s.submit_source_buffer) {
            void** vtable = *reinterpret_cast<void***>(*out_voice);
            if (vtable) {
                if (!s.destroy_voice && vtable[kIdxDestroyVoice]) {
                    install_inline_hook(s.destroy_voice, vtable[kIdxDestroyVoice],
                                        reinterpret_cast<void*>(&hk_DestroyVoice));
                }
                if (!s.stop && vtable[kIdxStop]) {
                    install_inline_hook(s.stop, vtable[kIdxStop], reinterpret_cast<void*>(&hk_Stop));
                }
                if (!s.submit_source_buffer && vtable[kIdxSubmitSourceBuffer]) {
                    install_inline_hook(s.submit_source_buffer, vtable[kIdxSubmitSourceBuffer],
                                        reinterpret_cast<void*>(&hk_SubmitSourceBuffer));
                }
                if (!s.flush_source_buffers && vtable[kIdxFlushSourceBuffers]) {
                    install_inline_hook(s.flush_source_buffers, vtable[kIdxFlushSourceBuffers],
                                        reinterpret_cast<void*>(&hk_FlushSourceBuffers));
                }
                if (s.submit_source_buffer) log("xaudio2: hooked IXAudio2SourceVoice methods");
            }
        }
    }
    return hr;
}

HRESULT WINAPI hk_XAudio2Create(void** out_xa2, UINT32 flags, UINT32 proc) {
    auto& s = st();
    const HRESULT hr = s.create_fn.stdcall<HRESULT>(out_xa2, flags, proc);
    if (SUCCEEDED(hr) && out_xa2 && *out_xa2) {
        std::scoped_lock lock(s.mtx);
        if (!s.create_source_voice) {
            void** vtable = *reinterpret_cast<void***>(*out_xa2);
            if (vtable && vtable[kIdxCreateSourceVoice]) {
                if (install_inline_hook(s.create_source_voice, vtable[kIdxCreateSourceVoice],
                                        reinterpret_cast<void*>(&hk_CreateSourceVoice))) {
                    log("xaudio2: hooked IXAudio2::CreateSourceVoice");
                }
            }
        }
    }
    return hr;
}

} // namespace

XAudio2Sensor::XAudio2Sensor(EventBus& bus) {
    st().bus.store(&bus, std::memory_order_release);
}

std::expected<void, std::string> XAudio2Sensor::init() {
    HMODULE mod = nullptr;
    for (const char* dll : {"xaudio2_9.dll", "XAudio2_9.dll", "xaudio2_8.dll"}) {
        mod = GetModuleHandleA(dll);
        if (mod) break;
    }
    if (!mod) return std::unexpected("XAudio2 2.8/2.9 DLL is not loaded");

    void* target = reinterpret_cast<void*>(GetProcAddress(mod, "XAudio2Create"));
    if (!target) return std::unexpected("XAudio2Create export not found");

    auto& s = st();
    if (!install_inline_hook(s.create_fn, target, reinterpret_cast<void*>(&hk_XAudio2Create))) {
        return std::unexpected("install_inline_hook(XAudio2Create) failed");
    }

    log("xaudio2: hooked XAudio2Create={}", target);
    return {};
}

void XAudio2Sensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.flush_source_buffers = {};
    s.submit_source_buffer = {};
    s.stop = {};
    s.destroy_voice = {};
    s.create_source_voice = {};
    s.create_fn = {};
    std::scoped_lock lock(s.mtx);
    s.voice_formats.clear();
    s.streaming_voices.clear();
    s.crc_to_fp.clear();
}

} // namespace retrocc::backends::xaudio2
