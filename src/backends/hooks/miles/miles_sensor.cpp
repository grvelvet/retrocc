#include "miles_sensor.hpp"
#include "audio_common.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <span>
#include <unordered_map>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"

namespace retrocc::backends::miles {
namespace {

struct AilSoundInfo {
    std::int32_t format;
    const void* data_ptr;
    std::uint32_t data_len;
    std::uint32_t rate;
    std::int32_t bits;
    std::int32_t channels;
    std::uint32_t samples;
    std::uint32_t block_size;
    const void* initial_ptr;
};

struct SampleState {
    PcmDigest digest{};
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    bool has_pos{false};
};

using PFN_Get3DPosition = void(WINAPI*)(void* obj, float* x, float* y, float* z);
using PFN_Get3DOrientation = void(WINAPI*)(void* obj, float* xf, float* yf, float* zf,
                                           float* xu, float* yu, float* zu);

struct State {
    std::mutex mtx;
    std::atomic<EventBus*> bus{nullptr};
    safetyhook::InlineHook set_info;
    safetyhook::InlineHook start_sample;
    safetyhook::InlineHook end_sample;
    safetyhook::InlineHook stop_sample;
    safetyhook::InlineHook release_sample;
    safetyhook::InlineHook set_pos;
    safetyhook::InlineHook open_listener;
    safetyhook::InlineHook close_listener;
    safetyhook::InlineHook set_ori;
    std::atomic<PFN_Get3DPosition> get_pos{nullptr};
    std::atomic<PFN_Get3DOrientation> get_ori{nullptr};
    void* listener{nullptr};
    float lx{0.0f}, ly{0.0f}, lz{0.0f};
    float fx{0.0f}, fy{0.0f}, fz{1.0f};
    float ux{0.0f}, uy{1.0f}, uz{0.0f};
    bool has_listener_ori{false};
    std::unordered_map<void*, SampleState> samples;
};

State& st() {
    static State& s = *new State;
    return s;
}

std::int32_t WINAPI hk_set_3d_sample_info(void* sample, const AilSoundInfo* info) {
    auto& s = st();
    if (sample && info && info->data_ptr && info->data_len > 0 &&
        (info->bits == 8 || info->bits == 16) && info->channels > 0 && info->channels <= 8 &&
        info->rate >= 4000 && info->rate <= 192000) {
        const auto pcm = std::span(static_cast<const std::byte*>(info->data_ptr), info->data_len);
        SampleState ss{};
        ss.digest = PcmDigest::compute(pcm, info->rate, static_cast<std::uint16_t>(info->channels),
                                       static_cast<std::uint16_t>(info->bits));

        std::scoped_lock lock(s.mtx);
        auto& entry = s.samples[sample];
        ss.x = entry.x;
        ss.y = entry.y;
        ss.z = entry.z;
        ss.has_pos = entry.has_pos;
        entry = ss;
    }
    return s.set_info.stdcall<std::int32_t>(sample, info);
}

void* WINAPI hk_open_3d_listener(void* lib) {
    auto& s = st();
    void* ret = s.open_listener.stdcall<void*>(lib);
    if (ret) {
        std::scoped_lock lock(s.mtx);
        s.listener = ret;
        s.lx = s.ly = s.lz = 0.0f;
        s.has_listener_ori = false;
    }
    return ret;
}

void WINAPI hk_close_3d_listener(void* listener) {
    auto& s = st();
    if (listener) {
        std::scoped_lock lock(s.mtx);
        if (s.listener == listener) {
            s.listener = nullptr;
            s.has_listener_ori = false;
        }
    }
    s.close_listener.stdcall<void>(listener);
}

void WINAPI hk_set_3d_position(void* obj, float x, float y, float z) {
    auto& s = st();
    if (obj) {
        std::scoped_lock lock(s.mtx);
        if (s.listener != nullptr && obj == s.listener) {
            s.lx = x;
            s.ly = y;
            s.lz = z;
        } else {
            auto& entry = s.samples[obj];
            entry.x = x;
            entry.y = y;
            entry.z = z;
            entry.has_pos = true;
        }
    }
    s.set_pos.stdcall<void>(obj, x, y, z);
}

void WINAPI hk_set_3d_orientation(void* obj, float xf, float yf, float zf, float xu, float yu, float zu) {
    auto& s = st();
    if (obj) {
        std::scoped_lock lock(s.mtx);
        if (s.listener != nullptr && obj == s.listener) {
            s.fx = xf;
            s.fy = yf;
            s.fz = zf;
            s.ux = xu;
            s.uy = yu;
            s.uz = zu;
            s.has_listener_ori = true;
        }
    }
    s.set_ori.stdcall<void>(obj, xf, yf, zf, xu, yu, zu);
}

void WINAPI hk_start_3d_sample(void* sample) {
    auto& s = st();
    if (s.bus.load(std::memory_order_acquire) && sample) {
        SampleState ss{};
        bool found = false;
        void* listener = nullptr;
        float lx = 0.0f, ly = 0.0f, lz = 0.0f;
        float fx = 0.0f, fy = 0.0f, fz = 1.0f;
        float ux = 0.0f, uy = 1.0f, uz = 0.0f;
        bool has_ori = false;
        {
            std::scoped_lock lock(s.mtx);
            if (const auto it = s.samples.find(sample); it != s.samples.end() && it->second.digest.crc != 0) {
                ss = it->second;
                found = true;
            }
            listener = s.listener;
            lx = s.lx;
            ly = s.ly;
            lz = s.lz;
            fx = s.fx;
            fy = s.fy;
            fz = s.fz;
            ux = s.ux;
            uy = s.uy;
            uz = s.uz;
            has_ori = s.has_listener_ori;
        }
        if (found) {
            if (listener) {
                if (const auto get_pos_fn = s.get_pos.load(std::memory_order_acquire)) {
                    get_pos_fn(listener, &lx, &ly, &lz);
                }
                if (const auto get_ori_fn = s.get_ori.load(std::memory_order_acquire)) {
                    get_ori_fn(listener, &fx, &fy, &fz, &ux, &uy, &uz);
                    has_ori = true;
                }
            }
            const float dx = ss.x - lx;
            const float dy = ss.y - ly;
            const float dz = ss.z - lz;
            const float dist = ss.has_pos ? std::hypot(dx, dy, dz) : 0.0f;
            const bool is_rel = !ss.has_pos || dist < 0.01f;
            float pan = 0.0f;
            if (ss.has_pos && dist > 0.01f) {
                if (has_ori) {
                    // Miles 3D uses left-handed coords: right = cross(up, face).
                    const float rx = uy * fz - uz * fy;
                    const float ry = uz * fx - ux * fz;
                    const float rz = ux * fy - uy * fx;
                    pan = compute_spatial_pan(dx, dy, dz, rx, ry, rz, dist);
                } else {
                    pan = std::clamp(dx / dist, -1.0f, 1.0f);
                }
            }
            if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
                bus->push(ss.digest.to_play_event(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(sample)),
                                                  dist, is_rel, pan));
            }
        }
    }
    s.start_sample.stdcall<void>(sample);
}

void emit_stop(void* sample) {
    auto& s = st();
    if (!sample || s.bus.load(std::memory_order_acquire) == nullptr) return;
    bool tracked = false;
    {
        std::scoped_lock lock(s.mtx);
        tracked = s.samples.contains(sample);
    }
    if (tracked) {
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(AudioEvent{
                .kind = AudioEvent::Kind::Stop,
                .source_id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(sample)),
            });
        }
    }
}

void WINAPI hk_end_3d_sample(void* sample) {
    emit_stop(sample);
    st().end_sample.stdcall<void>(sample);
}

void WINAPI hk_stop_3d_sample(void* sample) {
    emit_stop(sample);
    st().stop_sample.stdcall<void>(sample);
}

void WINAPI hk_release_3d_sample_handle(void* sample) {
    auto& s = st();
    emit_stop(sample);
    {
        std::scoped_lock lock(s.mtx);
        s.samples.erase(sample);
    }
    s.release_sample.stdcall<void>(sample);
}

} // namespace

MilesSensor::MilesSensor(EventBus& bus) {
    st().bus.store(&bus, std::memory_order_release);
}

std::expected<void, std::string> MilesSensor::init() {
    HMODULE mss = GetModuleHandleA("mss32.dll");
    if (!mss) mss = LoadLibraryA("mss32.dll");
    if (!mss) return std::unexpected("mss32.dll not available");

    auto& s = st();
    auto hook_exp = [&](const char* name, void* fn, safetyhook::InlineHook& out) -> bool {
        if (void* p = reinterpret_cast<void*>(GetProcAddress(mss, name))) {
            return install_inline_hook(out, p, fn);
        }
        return false;
    };

    s.get_pos.store(reinterpret_cast<PFN_Get3DPosition>(GetProcAddress(mss, "_AIL_3D_position@16")),
                    std::memory_order_release);
    s.get_ori.store(reinterpret_cast<PFN_Get3DOrientation>(GetProcAddress(mss, "_AIL_3D_orientation@28")),
                    std::memory_order_release);

    const bool ok_info = hook_exp("_AIL_set_3D_sample_info@8", reinterpret_cast<void*>(&hk_set_3d_sample_info), s.set_info);
    const bool ok_start = hook_exp("_AIL_start_3D_sample@4", reinterpret_cast<void*>(&hk_start_3d_sample), s.start_sample);
    hook_exp("_AIL_end_3D_sample@4", reinterpret_cast<void*>(&hk_end_3d_sample), s.end_sample);
    hook_exp("_AIL_stop_3D_sample@4", reinterpret_cast<void*>(&hk_stop_3d_sample), s.stop_sample);
    hook_exp("_AIL_release_3D_sample_handle@4", reinterpret_cast<void*>(&hk_release_3d_sample_handle), s.release_sample);
    hook_exp("_AIL_set_3D_position@16", reinterpret_cast<void*>(&hk_set_3d_position), s.set_pos);
    hook_exp("_AIL_open_3D_listener@4", reinterpret_cast<void*>(&hk_open_3d_listener), s.open_listener);
    hook_exp("_AIL_close_3D_listener@4", reinterpret_cast<void*>(&hk_close_3d_listener), s.close_listener);
    hook_exp("_AIL_set_3D_orientation@28", reinterpret_cast<void*>(&hk_set_3d_orientation), s.set_ori);

    if (!ok_info || !ok_start) {
        s.set_ori = {};
        s.close_listener = {};
        s.open_listener = {};
        s.set_pos = {};
        s.release_sample = {};
        s.stop_sample = {};
        s.end_sample = {};
        s.start_sample = {};
        s.set_info = {};
        return std::unexpected("failed to hook AIL_set_3D_sample_info / AIL_start_3D_sample");
    }
    log("mss32: MilesSensor ready");
    return {};
}

void MilesSensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.set_ori = {};
    s.close_listener = {};
    s.open_listener = {};
    s.set_pos = {};
    s.release_sample = {};
    s.stop_sample = {};
    s.end_sample = {};
    s.start_sample = {};
    s.set_info = {};
    s.get_pos.store(nullptr, std::memory_order_release);
    s.get_ori.store(nullptr, std::memory_order_release);
    std::scoped_lock lock(s.mtx);
    s.listener = nullptr;
    s.has_listener_ori = false;
    s.samples.clear();
}

} // namespace retrocc::backends::miles
