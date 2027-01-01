#include "crysound_sensor.hpp"
#include "audio_common.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"
#include "retrocc/util.hpp"

namespace retrocc::backends::crysound {
namespace {

// FMOD 3.x FSOUND_MODES bitflags (fmod.h).
constexpr unsigned int kFsoundLoadMemory = 0x00008000u;
constexpr unsigned int kFsoundLoadRaw = 0x00010000u;

constexpr std::size_t kMaxMemoryBytes = 64u * 1024u * 1024u;
constexpr std::size_t kMaxDiskWavBytes = 32u * 1024u * 1024u;
constexpr std::uint64_t kChannelSourceBase = 0x4353000000000000ULL;
constexpr int kFsoundAll = -3;

using PFN_SampleGetName = const char*(WINAPI*)(void* sample);
using PFN_StreamGetSample = void*(WINAPI*)(void* stream);
using PFN_3DGetAttributes = signed char(WINAPI*)(int channel, float* pos, float* vel);
using PFN_3DListenerGetAttributes = void(WINAPI*)(float* pos, float* vel, float* fx, float* fy, float* fz,
                                                  float* tx, float* ty, float* tz);
using PFN_GetPan = int(WINAPI*)(int channel);
using PFN_GetCurrentPosition = unsigned int(WINAPI*)(int channel);
using PFN_GetFrequency = int(WINAPI*)(int channel);
using PFN_StreamGetTime = int(WINAPI*)(void* stream);
using PFN_IsPlaying = signed char(WINAPI*)(int channel);

struct SoundInfo {
    PcmDigest digest{};
    std::string resource_name;
};

struct PendingPaused {
    SoundInfo info{};
    void* handle{nullptr};
    bool is_stream{false};
};

struct ActiveChannel {
    void* handle{nullptr};
    bool is_stream{false};
    std::uint32_t sample_rate{0};
    bool paused{false};
    std::int64_t last_reported_ms{-1};
};

struct State {
    std::mutex mtx;
    std::atomic<EventBus*> bus{nullptr};
    std::atomic<bool> hooked{false};
    std::atomic<bool> init_failed{false};
    std::atomic<int> logged_loads{0};

    safetyhook::InlineHook sample_load;
    safetyhook::InlineHook stream_open;
    safetyhook::InlineHook play_sound;
    safetyhook::InlineHook play_sound_ex;
    safetyhook::InlineHook stream_play;
    safetyhook::InlineHook stream_play_ex;
    safetyhook::InlineHook sample_free;
    safetyhook::InlineHook stream_stop;
    safetyhook::InlineHook stream_close;
    safetyhook::InlineHook stop_sound;
    safetyhook::InlineHook set_paused;
    safetyhook::InlineHook set_3d_attrs;

    std::atomic<PFN_SampleGetName> sample_get_name{nullptr};
    std::atomic<PFN_StreamGetSample> stream_get_sample{nullptr};
    std::atomic<PFN_3DGetAttributes> get_3d_attrs{nullptr};
    std::atomic<PFN_3DListenerGetAttributes> listener_get_attrs{nullptr};
    std::atomic<PFN_GetPan> get_pan{nullptr};
    std::atomic<PFN_GetCurrentPosition> get_current_pos{nullptr};
    std::atomic<PFN_GetFrequency> get_frequency{nullptr};
    std::atomic<PFN_StreamGetTime> stream_get_time{nullptr};
    std::atomic<PFN_IsPlaying> is_playing{nullptr};

    std::unordered_map<void*, SoundInfo> samples;
    std::unordered_map<void*, SoundInfo> streams;
    std::unordered_map<int, PendingPaused> pending_paused;
    std::unordered_map<int, ActiveChannel> active_channels;
    std::unordered_set<int> has_3d_pos;
    std::chrono::steady_clock::time_point last_poll_at{};
};

// Intentionally leaked to avoid unhooking during process shutdown under OS Loader Lock.
State& st() {
    static State& s = *new State;
    return s;
}

std::uint16_t read_u16(const std::byte* p) noexcept {
    std::uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

std::uint32_t read_u32(const std::byte* p) noexcept {
    std::uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

// Parses a standard RIFF/WAVE PCM buffer and computes its PcmDigest.
bool digest_riff_wav(std::span<const std::byte> data, PcmDigest& out) noexcept {
    if (data.size() < 44) return false;
    if (std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    std::uint16_t audio_fmt = 0;
    std::uint16_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint16_t bits_per_sample = 0;
    bool have_fmt = false;
    std::span<const std::byte> pcm;

    std::size_t off = 12;
    while (off + 8 <= data.size()) {
        const std::byte* hdr = data.data() + off;
        const std::uint32_t chunk_sz = read_u32(hdr + 4);
        const std::size_t payload = off + 8;
        if (chunk_sz > data.size() - payload) {
            // Allow truncated final 'data' chunk if we already saw valid fmt.
            if (have_fmt && std::memcmp(hdr, "data", 4) == 0 && payload < data.size()) {
                pcm = data.subspan(payload);
            }
            break;
        }
        if (std::memcmp(hdr, "fmt ", 4) == 0 && chunk_sz >= 16) {
            audio_fmt = read_u16(data.data() + payload);
            channels = read_u16(data.data() + payload + 2);
            sample_rate = read_u32(data.data() + payload + 4);
            bits_per_sample = read_u16(data.data() + payload + 14);
            have_fmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            pcm = data.subspan(payload, chunk_sz);
            if (have_fmt) break;
        }
        const std::size_t padded = static_cast<std::size_t>(chunk_sz) + (chunk_sz & 1u);
        if (padded > data.size() - payload) break;
        off = payload + padded;
    }

    if (!have_fmt || audio_fmt != 1 || pcm.empty()) return false;
    if ((bits_per_sample != 8 && bits_per_sample != 16) || channels == 0 || channels > 8 ||
        sample_rate < 4000 || sample_rate > 192000) {
        return false;
    }
    out = PcmDigest::compute(pcm, sample_rate, channels, bits_per_sample);
    return out.crc != 0;
}

std::string safe_cstr(const char* p) noexcept {
    if (!p) return {};
    const std::size_t max_len = 512;
    const std::size_t n = ::strnlen(p, max_len);
    if (n == 0) return {};
    return std::string(p, n);
}

std::string extract_stem(std::string_view path) {
    if (path.empty()) return {};
    const auto slash = path.find_last_of("\\/");
    std::string_view base = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
    const auto dot = base.rfind('.');
    if (dot != std::string_view::npos && dot > 0) base = base.substr(0, dot);
    return std::string(base);
}

SoundInfo build_sound_info(const char* name_or_data, unsigned int mode, int memlength, void* handle, bool is_stream) noexcept {
    SoundInfo info{};
    try {
        if ((mode & kFsoundLoadMemory) != 0) {
            if (name_or_data && memlength > 0 && static_cast<std::size_t>(memlength) <= kMaxMemoryBytes) {
                const auto bytes = std::span(reinterpret_cast<const std::byte*>(name_or_data),
                                             static_cast<std::size_t>(memlength));
                if (!digest_riff_wav(bytes, info.digest) && (mode & kFsoundLoadRaw) != 0) {
                    info.digest = PcmDigest::compute(bytes, 0, 0, 0, false);
                }
            }
        } else if (name_or_data) {
            const std::string path_str = safe_cstr(name_or_data);
            if (!path_str.empty()) {
                info.resource_name = extract_stem(path_str);
                const std::string low = to_lower_ascii(path_str);
                if (low.ends_with(".wav")) {
                    std::error_code ec;
                    const std::filesystem::path fp(path_str);
                    if (std::filesystem::is_regular_file(fp, ec)) {
                        const auto sz = std::filesystem::file_size(fp, ec);
                        if (!ec && sz >= 44 && sz <= kMaxDiskWavBytes) {
                            std::ifstream in(fp, std::ios::binary);
                            if (in) {
                                std::vector<std::byte> buf(static_cast<std::size_t>(sz));
                                if (in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()))) {
                                    digest_riff_wav(buf, info.digest);
                                }
                            }
                        }
                    }
                }
            }
        }

        auto& s = st();
        if (info.resource_name.empty() && handle) {
            const auto get_stream_sample = s.stream_get_sample.load(std::memory_order_acquire);
            const auto get_sample_name = s.sample_get_name.load(std::memory_order_acquire);
            void* sample_ptr = is_stream && get_stream_sample ? get_stream_sample(handle) : (is_stream ? nullptr : handle);
            if (sample_ptr && get_sample_name) {
                const std::string sname = safe_cstr(get_sample_name(sample_ptr));
                if (!sname.empty()) info.resource_name = extract_stem(sname);
            }
        }
    } catch (...) {
        // Never allow C++ exceptions to unwind across crysound.dll hooks.
    }
    return info;
}

void record_loaded(void* handle, bool is_stream, const char* name_or_data, unsigned int mode, int memlength) noexcept {
    if (!handle) return;
    SoundInfo info = build_sound_info(name_or_data, mode, memlength, handle, is_stream);
    if (info.digest.crc == 0 && info.resource_name.empty()) return;

    auto& s = st();
    if (const int n = s.logged_loads.fetch_add(1); n < 12) {
        log("crysound: {} load mem={} mode=0x{:x} len={} name='{}' crc=0x{:08x} fp=0x{:016x} {}Hz/{}ch/{}bit",
            is_stream ? "stream" : "sample",
            (mode & kFsoundLoadMemory) != 0 ? 1 : 0,
            mode, memlength, info.resource_name,
            info.digest.crc, info.digest.fp,
            info.digest.sample_rate, info.digest.channels, info.digest.bits_per_sample);
    }

    std::scoped_lock lock(s.mtx);
    auto& map = is_stream ? s.streams : s.samples;
    map[handle] = std::move(info);
}

void query_3d_params(int ch, float& out_dist, bool& out_relative, float& out_pan) noexcept {
    out_dist = 0.0f;
    out_relative = true;
    out_pan = 0.0f;

    auto& s = st();
    bool tracked_3d = false;
    {
        std::scoped_lock lock(s.mtx);
        tracked_3d = s.has_3d_pos.contains(ch);
    }

    const auto get_attrs = s.get_3d_attrs.load(std::memory_order_acquire);
    const auto get_listener = s.listener_get_attrs.load(std::memory_order_acquire);
    if (get_attrs && get_listener) {
        float spos[3]{}, svel[3]{};
        if (get_attrs(ch, spos, svel) != 0) {
            const bool nonzero = (spos[0] != 0.0f || spos[1] != 0.0f || spos[2] != 0.0f);
            if (tracked_3d || nonzero) {
                float lpos[3]{}, lvel[3]{};
                float fx = 0.0f, fy = 0.0f, fz = 1.0f;
                float tx = 0.0f, ty = 1.0f, tz = 0.0f;
                get_listener(lpos, lvel, &fx, &fy, &fz, &tx, &ty, &tz);
                const float dx = spos[0] - lpos[0];
                const float dy = spos[1] - lpos[1];
                const float dz = spos[2] - lpos[2];
                out_dist = std::hypot(dx, dy, dz);
                out_relative = false;
                // FMOD 3 uses left-handed coordinates: right = cross(top, forward).
                const float rx = ty * fz - tz * fy;
                const float ry = tz * fx - tx * fz;
                const float rz = tx * fy - ty * fx;
                out_pan = compute_spatial_pan(dx, dy, dz, rx, ry, rz, out_dist);
                return;
            }
        }
    }

    if (const auto pan_fn = s.get_pan.load(std::memory_order_acquire)) {
        const int p = pan_fn(ch);
        if (p >= 0 && p <= 255) {
            out_pan = std::clamp((static_cast<float>(p) - 128.0f) / 127.0f, -1.0f, 1.0f);
        }
    }
}

std::int64_t read_channel_pos_ms(int ch, const ActiveChannel& ac) noexcept {
    auto& s = st();
    if (ac.is_stream && ac.handle) {
        if (const auto fn = s.stream_get_time.load(std::memory_order_acquire)) {
            const int t = fn(ac.handle);
            if (t >= 0) return static_cast<std::int64_t>(t);
        }
    }
    if (const auto pos_fn = s.get_current_pos.load(std::memory_order_acquire)) {
        std::uint32_t sr = ac.sample_rate;
        if (sr == 0) {
            if (const auto freq_fn = s.get_frequency.load(std::memory_order_acquire)) {
                const int f = freq_fn(ch);
                if (f > 0) sr = static_cast<std::uint32_t>(f);
            }
        }
        if (sr > 0) {
            const unsigned int samples = pos_fn(ch);
            return static_cast<std::int64_t>((static_cast<std::uint64_t>(samples) * 1000ULL) / sr);
        }
    }
    return -1;
}

void emit_play_info(int played_ch, SoundInfo info, void* handle, bool is_stream) noexcept {
    if (played_ch < 0) return;
    auto& s = st();
    EventBus* bus = s.bus.load(std::memory_order_acquire);
    if (!bus) return;
    float dist = 0.0f;
    bool is_rel = true;
    float pan = 0.0f;
    query_3d_params(played_ch, dist, is_rel, pan);
    const std::uint32_t sr = info.digest.sample_rate;
    {
        std::scoped_lock lock(s.mtx);
        s.active_channels[played_ch] = ActiveChannel{
            .handle = handle,
            .is_stream = is_stream,
            .sample_rate = sr,
            .paused = false,
            .last_reported_ms = -1,
        };
    }
    const std::uint64_t source_id = kChannelSourceBase | static_cast<std::uint32_t>(played_ch);
    AudioEvent ev = info.digest.to_play_event(source_id, dist, is_rel, pan);
    ev.resource_name = std::move(info.resource_name);
    if (EventBus* cur = s.bus.load(std::memory_order_acquire)) {
        cur->push(std::move(ev));
    }
}

void emit_stop_for_handle(void* handle, bool is_stream) noexcept {
    if (!handle) return;
    auto& s = st();
    std::vector<int> stopped;
    {
        std::scoped_lock lock(s.mtx);
        for (auto it = s.active_channels.begin(); it != s.active_channels.end();) {
            if (it->second.handle == handle && it->second.is_stream == is_stream) {
                stopped.push_back(it->first);
                s.has_3d_pos.erase(it->first);
                it = s.active_channels.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = s.pending_paused.begin(); it != s.pending_paused.end();) {
            if (it->second.handle == handle && it->second.is_stream == is_stream) {
                s.has_3d_pos.erase(it->first);
                it = s.pending_paused.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
        for (int ch : stopped) {
            bus->push(AudioEvent{
                .kind = AudioEvent::Kind::Stop,
                .source_id = kChannelSourceBase | static_cast<std::uint32_t>(ch),
            });
        }
    }
}

bool resolve_sound_info(void* handle, bool is_stream, SoundInfo& out) noexcept {
    if (!handle) return false;
    auto& s = st();
    {
        std::scoped_lock lock(s.mtx);
        const auto& map = is_stream ? s.streams : s.samples;
        if (const auto it = map.find(handle); it != map.end()) {
            out = it->second;
            return true;
        }
    }
    if (!is_stream) {
        if (const auto get_sample_name = s.sample_get_name.load(std::memory_order_acquire)) {
            const std::string sname = safe_cstr(get_sample_name(handle));
            if (!sname.empty()) {
                out = {};
                out.resource_name = extract_stem(sname);
                return true;
            }
        }
    }
    return false;
}

void emit_play(int played_ch, void* handle, bool is_stream, bool startpaused = false) noexcept {
    if (played_ch < 0 || !handle) return;
    auto& s = st();
    if (!s.bus.load(std::memory_order_acquire)) return;

    SoundInfo info{};
    if (!resolve_sound_info(handle, is_stream, info)) return;

    if (startpaused) {
        std::scoped_lock lock(s.mtx);
        s.has_3d_pos.erase(played_ch);
        s.active_channels.erase(played_ch);
        s.pending_paused[played_ch] = PendingPaused{std::move(info), handle, is_stream};
        return;
    }
    {
        std::scoped_lock lock(s.mtx);
        s.pending_paused.erase(played_ch);
    }
    emit_play_info(played_ch, std::move(info), handle, is_stream);
}

void* WINAPI hk_sample_load(int index, const char* name_or_data, unsigned int mode, int memlength) {
    auto& s = st();
    void* ret = s.sample_load.stdcall<void*>(index, name_or_data, mode, memlength);
    record_loaded(ret, false, name_or_data, mode, memlength);
    return ret;
}

void* WINAPI hk_stream_open(const char* name_or_data, unsigned int mode, int memlength) {
    auto& s = st();
    void* ret = s.stream_open.stdcall<void*>(name_or_data, mode, memlength);
    record_loaded(ret, true, name_or_data, mode, memlength);
    return ret;
}

int WINAPI hk_play_sound(int channel, void* sptr) {
    auto& s = st();
    const int ch = s.play_sound.stdcall<int>(channel, sptr);
    emit_play(ch, sptr, false);
    return ch;
}

int WINAPI hk_play_sound_ex(int channel, void* sptr, void* dsp, signed char startpaused) {
    auto& s = st();
    const int ch = s.play_sound_ex.stdcall<int>(channel, sptr, dsp, startpaused);
    emit_play(ch, sptr, false, startpaused != 0);
    return ch;
}

int WINAPI hk_stream_play(int channel, void* stream) {
    auto& s = st();
    const int ch = s.stream_play.stdcall<int>(channel, stream);
    emit_play(ch, stream, true);
    return ch;
}

int WINAPI hk_stream_play_ex(int channel, void* stream, void* dsp, signed char startpaused) {
    auto& s = st();
    const int ch = s.stream_play_ex.stdcall<int>(channel, stream, dsp, startpaused);
    emit_play(ch, stream, true, startpaused != 0);
    return ch;
}

signed char WINAPI hk_set_paused(int channel, signed char paused) {
    auto& s = st();
    const signed char res = s.set_paused.stdcall<signed char>(channel, paused);
    if (res == 0) return res;

    const bool now_paused = (paused != 0);
    if (channel == kFsoundAll) {
        std::vector<std::pair<int, ActiveChannel>> changed;
        {
            std::scoped_lock lock(s.mtx);
            for (auto& [ch, ac] : s.active_channels) {
                if (ac.paused != now_paused) {
                    ac.paused = now_paused;
                    changed.emplace_back(ch, ac);
                }
            }
        }
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            for (const auto& [ch, ac] : changed) {
                bus->push(AudioEvent{
                    .kind = now_paused ? AudioEvent::Kind::Pause : AudioEvent::Kind::Resume,
                    .source_id = kChannelSourceBase | static_cast<std::uint32_t>(ch),
                    .playback_ms = read_channel_pos_ms(ch, ac),
                });
            }
        }
        return res;
    }

    if (channel >= 0) {
        PendingPaused pending{};
        bool emit_pending = false;
        ActiveChannel active{};
        bool emit_state = false;
        {
            std::scoped_lock lock(s.mtx);
            if (!now_paused) {
                if (const auto it = s.pending_paused.find(channel); it != s.pending_paused.end()) {
                    pending = std::move(it->second);
                    s.pending_paused.erase(it);
                    emit_pending = true;
                }
            }
            if (!emit_pending) {
                if (const auto it = s.active_channels.find(channel); it != s.active_channels.end()) {
                    if (it->second.paused != now_paused) {
                        it->second.paused = now_paused;
                        active = it->second;
                        emit_state = true;
                    }
                }
            }
        }
        if (emit_pending) {
            emit_play_info(channel, std::move(pending.info), pending.handle, pending.is_stream);
        } else if (emit_state) {
            if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
                bus->push(AudioEvent{
                    .kind = now_paused ? AudioEvent::Kind::Pause : AudioEvent::Kind::Resume,
                    .source_id = kChannelSourceBase | static_cast<std::uint32_t>(channel),
                    .playback_ms = read_channel_pos_ms(channel, active),
                });
            }
        }
    }
    return res;
}

void WINAPI hk_sample_free(void* sptr) {
    auto& s = st();
    if (sptr) {
        emit_stop_for_handle(sptr, false);
        std::scoped_lock lock(s.mtx);
        s.samples.erase(sptr);
    }
    s.sample_free.stdcall<void>(sptr);
}

signed char WINAPI hk_stream_stop(void* stream) {
    if (stream) emit_stop_for_handle(stream, true);
    return st().stream_stop.stdcall<signed char>(stream);
}

signed char WINAPI hk_stream_close(void* stream) {
    auto& s = st();
    if (stream) {
        emit_stop_for_handle(stream, true);
        std::scoped_lock lock(s.mtx);
        s.streams.erase(stream);
    }
    return s.stream_close.stdcall<signed char>(stream);
}

signed char WINAPI hk_3d_set_attributes(int channel, const float* pos, const float* vel) {
    auto& s = st();
    const signed char res = s.set_3d_attrs.stdcall<signed char>(channel, pos, vel);
    if (res != 0 && channel >= 0 && pos) {
        std::scoped_lock lock(s.mtx);
        s.has_3d_pos.insert(channel);
    }
    return res;
}

signed char WINAPI hk_stop_sound(int channel) {
    auto& s = st();
    if (channel == kFsoundAll) {
        std::vector<int> stopped;
        {
            std::scoped_lock lock(s.mtx);
            stopped.reserve(s.active_channels.size());
            for (const auto& [ch, _] : s.active_channels) stopped.push_back(ch);
            s.active_channels.clear();
            s.pending_paused.clear();
            s.has_3d_pos.clear();
        }
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            for (int ch : stopped) {
                bus->push(AudioEvent{
                    .kind = AudioEvent::Kind::Stop,
                    .source_id = kChannelSourceBase | static_cast<std::uint32_t>(ch),
                });
            }
        }
    } else if (channel >= 0) {
        {
            std::scoped_lock lock(s.mtx);
            s.active_channels.erase(channel);
            s.pending_paused.erase(channel);
            s.has_3d_pos.erase(channel);
        }
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(AudioEvent{
                .kind = AudioEvent::Kind::Stop,
                .source_id = kChannelSourceBase | static_cast<std::uint32_t>(channel),
            });
        }
    }
    return s.stop_sound.stdcall<signed char>(channel);
}

bool try_install_hooks() {
    auto& s = st();
    if (s.hooked.load(std::memory_order_acquire) || s.init_failed.load(std::memory_order_acquire)) {
        return s.hooked.load(std::memory_order_acquire);
    }

    HMODULE mod = GetModuleHandleA("crysound.dll");
    if (!mod) return false;

    auto hook_exp = [&](const char* name, void* fn, safetyhook::InlineHook& out) -> bool {
        if (void* p = reinterpret_cast<void*>(GetProcAddress(mod, name))) {
            return install_inline_hook(out, p, fn);
        }
        return false;
    };

    s.sample_get_name.store(reinterpret_cast<PFN_SampleGetName>(GetProcAddress(mod, "_CS_Sample_GetName@4")),
                            std::memory_order_release);
    s.stream_get_sample.store(reinterpret_cast<PFN_StreamGetSample>(GetProcAddress(mod, "_CS_Stream_GetSample@4")),
                              std::memory_order_release);
    s.get_3d_attrs.store(reinterpret_cast<PFN_3DGetAttributes>(GetProcAddress(mod, "_CS_3D_GetAttributes@12")),
                         std::memory_order_release);
    s.listener_get_attrs.store(reinterpret_cast<PFN_3DListenerGetAttributes>(GetProcAddress(mod, "_CS_3D_Listener_GetAttributes@32")),
                               std::memory_order_release);
    s.get_pan.store(reinterpret_cast<PFN_GetPan>(GetProcAddress(mod, "_CS_GetPan@4")),
                    std::memory_order_release);
    s.get_current_pos.store(reinterpret_cast<PFN_GetCurrentPosition>(GetProcAddress(mod, "_CS_GetCurrentPosition@4")),
                            std::memory_order_release);
    s.get_frequency.store(reinterpret_cast<PFN_GetFrequency>(GetProcAddress(mod, "_CS_GetFrequency@4")),
                          std::memory_order_release);
    s.stream_get_time.store(reinterpret_cast<PFN_StreamGetTime>(GetProcAddress(mod, "_CS_Stream_GetTime@4")),
                            std::memory_order_release);
    s.is_playing.store(reinterpret_cast<PFN_IsPlaying>(GetProcAddress(mod, "_CS_IsPlaying@4")),
                       std::memory_order_release);

    const bool ok_load = hook_exp("_CS_Sample_Load@16", reinterpret_cast<void*>(&hk_sample_load), s.sample_load);
    const bool ok_stream_open = hook_exp("_CS_Stream_OpenFile@12", reinterpret_cast<void*>(&hk_stream_open), s.stream_open);
    const bool ok_play = hook_exp("_CS_PlaySound@8", reinterpret_cast<void*>(&hk_play_sound), s.play_sound);
    const bool ok_play_ex = hook_exp("_CS_PlaySoundEx@16", reinterpret_cast<void*>(&hk_play_sound_ex), s.play_sound_ex);
    const bool ok_splay = hook_exp("_CS_Stream_Play@8", reinterpret_cast<void*>(&hk_stream_play), s.stream_play);
    const bool ok_splay_ex = hook_exp("_CS_Stream_PlayEx@16", reinterpret_cast<void*>(&hk_stream_play_ex), s.stream_play_ex);

    hook_exp("_CS_Sample_Free@4", reinterpret_cast<void*>(&hk_sample_free), s.sample_free);
    hook_exp("_CS_Stream_Stop@4", reinterpret_cast<void*>(&hk_stream_stop), s.stream_stop);
    hook_exp("_CS_Stream_Close@4", reinterpret_cast<void*>(&hk_stream_close), s.stream_close);
    hook_exp("_CS_StopSound@4", reinterpret_cast<void*>(&hk_stop_sound), s.stop_sound);
    hook_exp("_CS_SetPaused@8", reinterpret_cast<void*>(&hk_set_paused), s.set_paused);
    const bool ok_3d = hook_exp("_CS_3D_SetAttributes@12", reinterpret_cast<void*>(&hk_3d_set_attributes), s.set_3d_attrs);

    if (!ok_play && !ok_play_ex && !ok_splay && !ok_splay_ex) {
        s.set_3d_attrs = {};
        s.set_paused = {};
        s.stop_sound = {};
        s.stream_close = {};
        s.stream_stop = {};
        s.sample_free = {};
        s.stream_play_ex = {};
        s.stream_play = {};
        s.play_sound_ex = {};
        s.play_sound = {};
        s.stream_open = {};
        s.sample_load = {};
        s.init_failed.store(true, std::memory_order_release);
        log("crysound: failed to hook any play exports in crysound.dll");
        return false;
    }

    s.hooked.store(true, std::memory_order_release);
    log("crysound: CrySoundSensor ready (load={} stream_open={} play={}/{} splay={}/{} 3d={})",
        ok_load, ok_stream_open, ok_play, ok_play_ex, ok_splay, ok_splay_ex, ok_3d);
    return true;
}

} // namespace

CrySoundSensor::CrySoundSensor(EventBus& bus) {
    st().bus.store(&bus, std::memory_order_release);
}

std::expected<void, std::string> CrySoundSensor::init() {
    if (!try_install_hooks()) {
        if (st().init_failed.load(std::memory_order_acquire)) {
            return std::unexpected("failed to hook crysound.dll exports");
        }
        log("crysound: waiting for crysound.dll");
    }
    return {};
}

void CrySoundSensor::poll_state() {
    auto& s = st();
    if (!s.hooked.load(std::memory_order_acquire)) {
        try_install_hooks();
        return;
    }
    EventBus* bus = s.bus.load(std::memory_order_acquire);
    if (!bus) return;

    const auto now = std::chrono::steady_clock::now();
    std::vector<std::pair<int, ActiveChannel>> snapshot;
    {
        std::scoped_lock lock(s.mtx);
        if (s.active_channels.empty()) return;
        if (s.last_poll_at.time_since_epoch().count() != 0 &&
            (now - s.last_poll_at) < std::chrono::milliseconds(80)) {
            return;
        }
        s.last_poll_at = now;
        snapshot.reserve(s.active_channels.size());
        for (const auto& kv : s.active_channels) {
            if (!kv.second.paused) snapshot.push_back(kv);
        }
    }

    const auto is_playing_fn = s.is_playing.load(std::memory_order_acquire);
    for (const auto& [ch, ac] : snapshot) {
        if (is_playing_fn && is_playing_fn(ch) == 0) {
            bool erased = false;
            {
                std::scoped_lock lock(s.mtx);
                if (const auto it = s.active_channels.find(ch);
                    it != s.active_channels.end() && !it->second.paused && it->second.handle == ac.handle) {
                    s.active_channels.erase(it);
                    s.has_3d_pos.erase(ch);
                    erased = true;
                }
            }
            if (erased) {
                bus->push(AudioEvent{
                    .kind = AudioEvent::Kind::Stop,
                    .source_id = kChannelSourceBase | static_cast<std::uint32_t>(ch),
                });
            }
            continue;
        }
        const std::int64_t pos_ms = read_channel_pos_ms(ch, ac);
        if (pos_ms >= 0 && pos_ms != ac.last_reported_ms) {
            {
                std::scoped_lock lock(s.mtx);
                if (const auto it = s.active_channels.find(ch); it != s.active_channels.end()) {
                    it->second.last_reported_ms = pos_ms;
                }
            }
            bus->push(AudioEvent{
                .kind = AudioEvent::Kind::Position,
                .source_id = kChannelSourceBase | static_cast<std::uint32_t>(ch),
                .playback_ms = pos_ms,
            });
        }
    }
}

void CrySoundSensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.set_3d_attrs = {};
    s.set_paused = {};
    s.stop_sound = {};
    s.stream_close = {};
    s.stream_stop = {};
    s.sample_free = {};
    s.stream_play_ex = {};
    s.stream_play = {};
    s.play_sound_ex = {};
    s.play_sound = {};
    s.stream_open = {};
    s.sample_load = {};
    s.sample_get_name.store(nullptr, std::memory_order_release);
    s.stream_get_sample.store(nullptr, std::memory_order_release);
    s.get_3d_attrs.store(nullptr, std::memory_order_release);
    s.listener_get_attrs.store(nullptr, std::memory_order_release);
    s.get_pan.store(nullptr, std::memory_order_release);
    s.get_current_pos.store(nullptr, std::memory_order_release);
    s.get_frequency.store(nullptr, std::memory_order_release);
    s.stream_get_time.store(nullptr, std::memory_order_release);
    s.is_playing.store(nullptr, std::memory_order_release);
    s.logged_loads.store(0, std::memory_order_relaxed);
    s.hooked.store(false, std::memory_order_release);
    s.init_failed.store(false, std::memory_order_release);
    std::scoped_lock lock(s.mtx);
    s.samples.clear();
    s.streams.clear();
    s.pending_paused.clear();
    s.active_channels.clear();
    s.has_3d_pos.clear();
    s.last_poll_at = {};
}

} // namespace retrocc::backends::crysound
