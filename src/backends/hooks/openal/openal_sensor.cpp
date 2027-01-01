#include "openal_sensor.hpp"
#include "audio_common.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"

namespace retrocc::backends::openal {
namespace {

using ALuint = unsigned int;
using ALint = int;
using ALenum = int;
using ALsizei = int;
using ALfloat = float;

constexpr ALenum AL_SOURCE_RELATIVE = 0x0202;
constexpr ALenum AL_POSITION = 0x1004;
constexpr ALenum AL_BUFFER = 0x1009;
constexpr ALenum AL_ORIENTATION = 0x100F;
constexpr ALenum AL_SOURCE_STATE = 0x1010;
constexpr ALint AL_PLAYING = 0x1012;
constexpr ALint AL_PAUSED = 0x1013;
constexpr ALenum AL_SEC_OFFSET = 0x1024;
constexpr ALenum AL_FORMAT_MONO8 = 0x1100;
constexpr ALenum AL_FORMAT_MONO16 = 0x1101;
constexpr ALenum AL_FORMAT_STEREO8 = 0x1102;
constexpr ALenum AL_FORMAT_STEREO16 = 0x1103;
constexpr ALint AL_TRUE = 1;

using PFN_alGetSourcei = void (*)(ALuint, ALenum, ALint*);
using PFN_alGetSourcef = void (*)(ALuint, ALenum, ALfloat*);
using PFN_alGetSource3f = void (*)(ALuint, ALenum, ALfloat*, ALfloat*, ALfloat*);
using PFN_alGetListener3f = void (*)(ALenum, ALfloat*, ALfloat*, ALfloat*);
using PFN_alGetListenerfv = void (*)(ALenum, ALfloat*);
using PFN_alIsBuffer = unsigned char (*)(ALuint);

struct State {
    std::atomic<EventBus*> bus{nullptr};
    OpenALSensor::Options opts{};
    safetyhook::InlineHook buffer_data, delete_buffers, source_i, queue_buffers;
    safetyhook::InlineHook play, playv, pause, pausev, stop, delete_sources;

    PFN_alGetSourcei get_sourcei{};
    PFN_alGetSourcef get_sourcef{};
    PFN_alGetSource3f get_source3f{};
    PFN_alGetListener3f get_listener3f{};
    PFN_alGetListenerfv get_listenerfv{};
    PFN_alIsBuffer is_buffer{};

    std::mutex mtx;
    std::unordered_map<ALuint, PcmDigest> buffer_info;
    std::unordered_map<ALuint, ALuint> source_to_buffer;
    std::unordered_set<ALuint> stream_buffers;
    std::unordered_set<ALuint> active_stream_sources;
    std::unordered_set<ALuint> paused_sources;
    std::atomic<int> logged_buffers{0};
};

// Intentionally leaked to avoid unhooking during process shutdown.
State& st() {
    static State& s = *new State;
    return s;
}

template <typename Fn>
Fn proc(HMODULE mod, const char* name) {
    return reinterpret_cast<Fn>(GetProcAddress(mod, name));
}

void decode_al_format(ALenum fmt, std::uint16_t& ch, std::uint16_t& bps) noexcept {
    switch (fmt) {
    case AL_FORMAT_MONO8: ch = 1; bps = 8; break;
    case AL_FORMAT_MONO16: ch = 1; bps = 16; break;
    case AL_FORMAT_STEREO8: ch = 2; bps = 8; break;
    case AL_FORMAT_STEREO16: ch = 2; bps = 16; break;
    default: ch = 0; bps = 0; break;
    }
}

void hk_alBufferData(ALuint buffer, ALenum format, const void* data, ALsizei size, ALsizei freq) {
    auto& s = st();
    if (data != nullptr && size > 0) {
        const bool is_mono = (format == AL_FORMAT_MONO8 || format == AL_FORMAT_MONO16);
        const bool treat_as_sfx = is_mono || s.opts.capture_stereo_sfx;
        if (!treat_as_sfx) {
            std::scoped_lock lock(s.mtx);
            s.buffer_info.erase(buffer);
            s.stream_buffers.insert(buffer);
        } else {
            const auto bytes = std::span(static_cast<const std::byte*>(data), static_cast<std::size_t>(size));
            std::uint16_t ch = 0, bps = 0;
            decode_al_format(format, ch, bps);
            const auto sr = static_cast<std::uint32_t>(std::max(0, freq));
            const PcmDigest digest = PcmDigest::compute(bytes, sr, ch, bps);
            {
                std::scoped_lock lock(s.mtx);
                s.buffer_info[buffer] = digest;
                s.stream_buffers.erase(buffer);
            }
            if (const int n = s.logged_buffers.fetch_add(1); n < 10) {
                log("openal: buf={} fmt=0x{:x} size={} freq={} crc=0x{:08x} fp=0x{:016x}",
                    buffer, format, size, freq, digest.crc, digest.fp);
            }
        }
    }
    s.buffer_data.call(buffer, format, data, size, freq);
}

void hk_alSourcei(ALuint source, ALenum param, ALint value) {
    if (param == AL_BUFFER) {
        auto& s = st();
        std::scoped_lock lock(s.mtx);
        s.source_to_buffer[source] = static_cast<ALuint>(value);
    }
    st().source_i.call(source, param, value);
}

void hk_alSourceQueueBuffers(ALuint source, ALsizei nb, const ALuint* buffers) {
    if (nb > 0 && buffers != nullptr) {
        auto& s = st();
        std::scoped_lock lock(s.mtx);
        s.source_to_buffer[source] = buffers[0];
    }
    st().queue_buffers.call(source, nb, buffers);
}

std::int64_t read_source_pos_ms(ALuint source) noexcept {
    auto& s = st();
    if (!s.get_sourcef) return -1;
    ALfloat sec = -1.0f;
    s.get_sourcef(source, AL_SEC_OFFSET, &sec);
    if (sec >= 0.0f && std::isfinite(sec)) {
        return static_cast<std::int64_t>(sec * 1000.0f);
    }
    return -1;
}

void on_play(ALuint source) {
    auto& s = st();
    if (s.bus.load(std::memory_order_acquire) == nullptr) return;

    ALint cur_state = 0;
    if (s.get_sourcei) s.get_sourcei(source, AL_SOURCE_STATE, &cur_state);
    bool was_paused = (cur_state == AL_PAUSED);
    bool is_active_stream = false;
    {
        std::scoped_lock lock(s.mtx);
        if (s.paused_sources.erase(source) > 0) was_paused = true;
        is_active_stream = s.active_stream_sources.contains(source);
    }
    if (was_paused) {
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            const std::int64_t pos_ms = read_source_pos_ms(source);
            if (is_active_stream) {
                bus->push(MediaEvent{.kind = MediaEvent::Kind::Resume, .playback_ms = pos_ms});
            } else {
                bus->push(AudioEvent{.kind = AudioEvent::Kind::Resume, .source_id = source, .playback_ms = pos_ms});
            }
        }
        return;
    }

    ALuint buffer = 0;
    {
        std::scoped_lock lock(s.mtx);
        if (const auto it = s.source_to_buffer.find(source); it != s.source_to_buffer.end())
            buffer = it->second;
    }
    if (buffer == 0) {
        ALint fallback = 0;
        s.get_sourcei(source, AL_BUFFER, &fallback);
        buffer = static_cast<ALuint>(fallback);
    }
    if (buffer == 0) return;

    PcmDigest binfo{};
    bool has_crc = false;
    bool is_stream = false;
    {
        std::scoped_lock lock(s.mtx);
        is_stream = s.stream_buffers.contains(buffer);
        if (is_stream) s.active_stream_sources.insert(source);
        if (const auto it = s.buffer_info.find(buffer); it != s.buffer_info.end()) {
            binfo = it->second;
            has_crc = true;
        }
    }

    if (is_stream) {
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(MediaEvent{.kind = MediaEvent::Kind::SyncAudio});
        }
        return;
    }
    if (!has_crc) return;

    ALint relative = 0;
    s.get_sourcei(source, AL_SOURCE_RELATIVE, &relative);
    float dist = 0.0f;
    float pan = 0.0f;
    if (relative != AL_TRUE) {
        ALfloat sx{}, sy{}, sz{}, lx{}, ly{}, lz{};
        s.get_source3f(source, AL_POSITION, &sx, &sy, &sz);
        s.get_listener3f(AL_POSITION, &lx, &ly, &lz);
        const float dx = sx - lx;
        const float dy = sy - ly;
        const float dz = sz - lz;
        dist = std::hypot(dx, dy, dz);
        if (dist > 0.001f && s.get_listenerfv) {
            ALfloat ori[6]{0.0f, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f};
            s.get_listenerfv(AL_ORIENTATION, ori);
            // right = cross(at, up)
            const float rx = ori[1] * ori[5] - ori[2] * ori[4];
            const float ry = ori[2] * ori[3] - ori[0] * ori[5];
            const float rz = ori[0] * ori[4] - ori[1] * ori[3];
            pan = compute_spatial_pan(dx, dy, dz, rx, ry, rz, dist);
        }
    }

    if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
        bus->push(binfo.to_play_event(source, dist, relative == AL_TRUE, pan));
    }
}

void on_pause(ALuint source) {
    auto& s = st();
    EventBus* bus = s.bus.load(std::memory_order_acquire);
    if (bus == nullptr) return;
    if (s.get_sourcei) {
        ALint state = 0;
        s.get_sourcei(source, AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING) return;
    }
    const std::int64_t pos_ms = read_source_pos_ms(source);
    bool is_stream = false;
    {
        std::scoped_lock lock(s.mtx);
        is_stream = s.active_stream_sources.contains(source);
        s.paused_sources.insert(source);
    }
    if (is_stream) {
        bus->push(MediaEvent{.kind = MediaEvent::Kind::Pause, .playback_ms = pos_ms});
    } else {
        bus->push(AudioEvent{.kind = AudioEvent::Kind::Pause, .source_id = source, .playback_ms = pos_ms});
    }
}

void on_stream_stop(ALuint source, bool erase_source) {
    auto& s = st();
    bool was_stream = false;
    {
        std::scoped_lock lock(s.mtx);
        s.paused_sources.erase(source);
        if (s.active_stream_sources.erase(source) > 0) was_stream = true;
        if (erase_source) s.source_to_buffer.erase(source);
    }
    EventBus* bus = s.bus.load(std::memory_order_acquire);
    if (bus == nullptr) return;
    if (was_stream) {
        bus->push(MediaEvent{.kind = MediaEvent::Kind::Close});
        return;
    }
    if (s.get_sourcei) {
        ALint state = 0;
        s.get_sourcei(source, AL_SOURCE_STATE, &state);
        if (state == AL_PLAYING || state == AL_PAUSED) {
            if (EventBus* cur_bus = s.bus.load(std::memory_order_acquire)) {
                cur_bus->push(AudioEvent{.kind = AudioEvent::Kind::Stop, .source_id = source});
            }
        }
    }
}

void hk_alDeleteBuffers(ALsizei n, const ALuint* buffers) {
    auto& s = st();
    s.delete_buffers.call(n, buffers);
    if (buffers != nullptr && n > 0) {
        std::vector<ALuint> dead;
        dead.reserve(static_cast<std::size_t>(n));
        for (const ALuint buf : std::span(buffers, static_cast<std::size_t>(n))) {
            if (!s.is_buffer || s.is_buffer(buf) == 0) {
                dead.push_back(buf);
            }
        }
        if (!dead.empty()) {
            std::scoped_lock lock(s.mtx);
            for (const ALuint buf : dead) {
                s.buffer_info.erase(buf);
                s.stream_buffers.erase(buf);
            }
        }
    }
}

void hk_alSourcePlay(ALuint source) {
    on_play(source);
    st().play.call(source);
}

void hk_alSourcePlayv(ALsizei n, const ALuint* sources) {
    if (sources != nullptr && n > 0)
        for (const ALuint src : std::span(sources, static_cast<std::size_t>(n))) on_play(src);
    st().playv.call(n, sources);
}

void hk_alSourcePause(ALuint source) {
    on_pause(source);
    st().pause.call(source);
}

void hk_alSourcePausev(ALsizei n, const ALuint* sources) {
    if (sources != nullptr && n > 0)
        for (const ALuint src : std::span(sources, static_cast<std::size_t>(n))) on_pause(src);
    st().pausev.call(n, sources);
}

void hk_alSourceStop(ALuint source) {
    on_stream_stop(source, false);
    st().stop.call(source);
}

void hk_alDeleteSources(ALsizei n, const ALuint* sources) {
    if (sources != nullptr && n > 0)
        for (const ALuint src : std::span(sources, static_cast<std::size_t>(n))) on_stream_stop(src, true);
    st().delete_sources.call(n, sources);
}

} // namespace

OpenALSensor::OpenALSensor(EventBus& bus) {
    st().bus.store(&bus, std::memory_order_release);
}

OpenALSensor::OpenALSensor(EventBus& bus, Options opts) {
    st().bus.store(&bus, std::memory_order_release);
    st().opts = std::move(opts);
}

std::expected<void, std::string> OpenALSensor::init() {
    auto& s = st();
    HMODULE al = nullptr;
    if (!s.opts.dll_name.empty()) {
        al = GetModuleHandleA(s.opts.dll_name.c_str());
        if (al == nullptr && s.opts.preload) {
            al = LoadLibraryA(s.opts.dll_name.c_str());
        }
    } else {
        const auto local_oal = game_dir() / "OpenAL32.dll";
        const auto local_soft = game_dir() / "soft_oal.dll";
        if (std::filesystem::exists(local_oal)) {
            al = GetModuleHandleW(local_oal.c_str());
            if (al == nullptr && s.opts.preload) al = LoadLibraryW(local_oal.c_str());
        } else if (std::filesystem::exists(local_soft)) {
            al = GetModuleHandleW(local_soft.c_str());
            if (al == nullptr && s.opts.preload) al = LoadLibraryW(local_soft.c_str());
        }
        if (al == nullptr) {
            for (const char* candidate : {"soft_oal.dll", "wrap_oal.dll", "OpenAL32.dll"}) {
                al = GetModuleHandleA(candidate);
                if (al != nullptr) break;
            }
        }
        if (al == nullptr && s.opts.preload) {
            for (const wchar_t* candidate : {L"soft_oal.dll", L"wrap_oal.dll", L"OpenAL32.dll"}) {
                al = LoadLibraryW(candidate);
                if (al != nullptr) break;
            }
        }
    }
    if (al == nullptr) return std::unexpected("OpenAL DLL is not loaded");
    s.get_sourcei = proc<PFN_alGetSourcei>(al, "alGetSourcei");
    s.get_sourcef = proc<PFN_alGetSourcef>(al, "alGetSourcef");
    s.get_source3f = proc<PFN_alGetSource3f>(al, "alGetSource3f");
    s.get_listener3f = proc<PFN_alGetListener3f>(al, "alGetListener3f");
    s.get_listenerfv = proc<PFN_alGetListenerfv>(al, "alGetListenerfv");
    s.is_buffer = proc<PFN_alIsBuffer>(al, "alIsBuffer");
    if (!s.get_sourcei || !s.get_source3f || !s.get_listener3f)
        return std::unexpected("OpenAL getter exports missing");

    auto hook = [al](safetyhook::InlineHook& h, const char* name, auto detour) -> std::expected<void, std::string> {
        void* target = reinterpret_cast<void*>(GetProcAddress(al, name));
        if (target == nullptr) return std::unexpected(std::format("export {} not found", name));
        if (!install_inline_hook(h, target, reinterpret_cast<void*>(detour))) {
            return std::unexpected(std::format("install_inline_hook({}) failed", name));
        }
        return {};
    };

    auto res = hook(s.buffer_data, "alBufferData", &hk_alBufferData)
                   .and_then([&] { return hook(s.delete_buffers, "alDeleteBuffers", &hk_alDeleteBuffers); })
                   .and_then([&] { return hook(s.source_i, "alSourcei", &hk_alSourcei); })
                   .and_then([&] { return hook(s.queue_buffers, "alSourceQueueBuffers", &hk_alSourceQueueBuffers); })
                   .and_then([&] { return hook(s.play, "alSourcePlay", &hk_alSourcePlay); })
                   .and_then([&] { return hook(s.playv, "alSourcePlayv", &hk_alSourcePlayv); })
                   .and_then([&] { return hook(s.stop, "alSourceStop", &hk_alSourceStop); })
                   .and_then([&] { return hook(s.delete_sources, "alDeleteSources", &hk_alDeleteSources); });
    if (res) {
        if (void* p_pause = reinterpret_cast<void*>(GetProcAddress(al, "alSourcePause"))) {
            install_inline_hook(s.pause, p_pause, reinterpret_cast<void*>(&hk_alSourcePause));
        }
        if (void* p_pausev = reinterpret_cast<void*>(GetProcAddress(al, "alSourcePausev"))) {
            install_inline_hook(s.pausev, p_pausev, reinterpret_cast<void*>(&hk_alSourcePausev));
        }
    } else {
        s.pausev = {};
        s.pause = {};
        s.delete_sources = {};
        s.stop = {};
        s.playv = {};
        s.play = {};
        s.queue_buffers = {};
        s.source_i = {};
        s.delete_buffers = {};
        s.buffer_data = {};
    }
    return res;
}

void OpenALSensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.pausev = {};
    s.pause = {};
    s.delete_sources = {};
    s.stop = {};
    s.playv = {};
    s.play = {};
    s.queue_buffers = {};
    s.source_i = {};
    s.delete_buffers = {};
    s.buffer_data = {};
    s.get_sourcef = nullptr;
    std::scoped_lock lock(s.mtx);
    s.buffer_info.clear();
    s.source_to_buffer.clear();
    s.stream_buffers.clear();
    s.active_stream_sources.clear();
    s.paused_sources.clear();
}

} // namespace retrocc::backends::openal
