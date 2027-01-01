#include "dsound_sensor.hpp"
#include "audio_common.hpp"

#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"

namespace retrocc::backends::dsound {
namespace {

constexpr GUID kIid3DListener{0x279AFA84, 0x4981, 0x11CE, {0xA5, 0x21, 0x00, 0x20, 0xAF, 0x0B, 0xE5, 0x60}};
constexpr GUID kIid3DBuffer{0x279AFA86, 0x4981, 0x11CE, {0xA5, 0x21, 0x00, 0x20, 0xAF, 0x0B, 0xE5, 0x60}};

constexpr std::size_t kIdxRelease = 2;
constexpr std::size_t kIdxCreateSoundBuffer = 3;
constexpr std::size_t kIdxDuplicateSoundBuffer = 5;
constexpr std::size_t kIdxPlay = 12;
constexpr std::size_t kIdxStop = 18;
constexpr std::size_t kIdxUnlock = 19;

template <typename T>
class ScopedComPtr {
public:
    ScopedComPtr() = default;
    explicit ScopedComPtr(T* ptr) noexcept : ptr_(ptr) {}
    ~ScopedComPtr() { reset(); }

    ScopedComPtr(const ScopedComPtr&) = delete;
    ScopedComPtr& operator=(const ScopedComPtr&) = delete;

    ScopedComPtr(ScopedComPtr&& other) noexcept : ptr_(std::exchange(other.ptr_, nullptr)) {}
    ScopedComPtr& operator=(ScopedComPtr&& other) noexcept {
        if (this != &other) {
            reset(std::exchange(other.ptr_, nullptr));
        }
        return *this;
    }

    static ScopedComPtr add_ref(T* ptr) noexcept {
        if (ptr) ptr->AddRef();
        return ScopedComPtr(ptr);
    }

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    void** put_void() noexcept {
        reset();
        return reinterpret_cast<void**>(&ptr_);
    }

    void reset(T* next = nullptr) noexcept {
        if (ptr_ && ptr_ != next) ptr_->Release();
        ptr_ = next;
    }

private:
    T* ptr_{nullptr};
};

struct State {
    std::mutex mtx;
    std::atomic<EventBus*> bus{nullptr};
    safetyhook::InlineHook ds_create;
    safetyhook::InlineHook ds_create8;
    safetyhook::InlineHook ds_release;
    safetyhook::InlineHook create_sound_buffer;
    safetyhook::InlineHook duplicate_sound_buffer;
    safetyhook::InlineHook buf_release;
    safetyhook::InlineHook buf_unlock;
    safetyhook::InlineHook buf_play;
    safetyhook::InlineHook buf_stop;
    bool vtable_hooked{false};
    IDirectSound* listener_ds{};
    ScopedComPtr<IDirectSound3DListener> listener;
    std::unordered_map<IDirectSoundBuffer*, PcmDigest> buffer_info;
};

State& st() {
    static State& s = *new State;
    return s;
}

HRESULT WINAPI hk_Unlock(IDirectSoundBuffer* self, LPVOID ptr1, DWORD bytes1, LPVOID ptr2, DWORD bytes2) {
    auto& s = st();
    DWORD status = 0;
    const bool streaming_loop = SUCCEEDED(self->GetStatus(&status)) &&
                                ((status & (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING)) == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING));
    if (!streaming_loop && ptr1 != nullptr && bytes1 > 0) {
        const auto s1 = std::span(static_cast<const std::byte*>(ptr1), static_cast<std::size_t>(bytes1));
        std::uint32_t crc = crc32(s1);
        if (ptr2 != nullptr && bytes2 > 0) {
            crc = crc32(std::span(static_cast<const std::byte*>(ptr2), static_cast<std::size_t>(bytes2)), crc);
        }

        PcmDigest info{.crc = crc};
        WAVEFORMATEX wfx{};
        constexpr WORD kWaveFormatExtensible = 0xFFFE;
        if (SUCCEEDED(self->GetFormat(&wfx, sizeof(wfx), nullptr)) &&
            (wfx.wFormatTag == WAVE_FORMAT_PCM || wfx.wFormatTag == kWaveFormatExtensible)) {
            info.sample_rate = wfx.nSamplesPerSec;
            info.channels = wfx.nChannels;
            info.bits_per_sample = wfx.wBitsPerSample;
            const std::size_t total_bytes = static_cast<std::size_t>(bytes1) + (ptr2 ? static_cast<std::size_t>(bytes2) : 0);
            info.duration_ms = compute_pcm_duration_ms(total_bytes, info.sample_rate, info.channels, info.bits_per_sample);
            if (ptr2 != nullptr && bytes2 > 0 && total_bytes <= 512u * 1024u) {
                std::vector<std::byte> merged(total_bytes);
                std::memcpy(merged.data(), ptr1, bytes1);
                std::memcpy(merged.data() + bytes1, ptr2, bytes2);
                info.fp = compute_audio_fingerprint(merged, info.sample_rate, info.channels, info.bits_per_sample);
            } else {
                info.fp = compute_audio_fingerprint(s1, info.sample_rate, info.channels, info.bits_per_sample);
            }
        }

        std::scoped_lock lock(s.mtx);
        s.buffer_info[self] = info;
    }
    return s.buf_unlock.stdcall<HRESULT>(self, ptr1, bytes1, ptr2, bytes2);
}

void compute_3d_params(IDirectSoundBuffer* self, IDirectSound3DListener* listener,
                       float& out_dist, bool& out_relative, float& out_pan) {
    out_dist = 0.0f;
    out_relative = true;
    out_pan = 0.0f;

    bool resolved_3d = false;
    ScopedComPtr<IDirectSound3DBuffer> buf3d;
    if (SUCCEEDED(self->QueryInterface(kIid3DBuffer, buf3d.put_void())) && buf3d) {
        DWORD mode = DS3DMODE_NORMAL;
        buf3d->GetMode(&mode);
        if (mode == DS3DMODE_HEADRELATIVE) {
            D3DVECTOR spos{};
            if (SUCCEEDED(buf3d->GetPosition(&spos))) {
                resolved_3d = true;
                out_relative = false;
                out_dist = std::hypot(spos.x, spos.y, spos.z);
                if (out_dist > 0.001f) {
                    out_pan = std::clamp(spos.x / out_dist, -1.0f, 1.0f);
                }
            }
        } else if (mode == DS3DMODE_NORMAL && listener != nullptr) {
            D3DVECTOR spos{}, lpos{}, front{0.0f, 0.0f, 1.0f}, top{0.0f, 1.0f, 0.0f};
            if (SUCCEEDED(buf3d->GetPosition(&spos)) && SUCCEEDED(listener->GetPosition(&lpos))) {
                resolved_3d = true;
                out_relative = false;
                const float dx = spos.x - lpos.x;
                const float dy = spos.y - lpos.y;
                const float dz = spos.z - lpos.z;
                out_dist = std::hypot(dx, dy, dz);
                if (out_dist > 0.001f && SUCCEEDED(listener->GetOrientation(&front, &top))) {
                    // DirectSound uses left-handed coords: right = cross(top, front).
                    const float rx = top.y * front.z - top.z * front.y;
                    const float ry = top.z * front.x - top.x * front.z;
                    const float rz = top.x * front.y - top.y * front.x;
                    out_pan = compute_spatial_pan(dx, dy, dz, rx, ry, rz, out_dist);
                }
            }
        }
    }

    if (!resolved_3d) {
        // Software 3D mixers (e.g. NewDark sfx_device 2) drive 2D buffers via SetVolume/SetPan.
        LONG vol = DSBVOLUME_MAX;
        LONG dspan = DSBPAN_CENTER;
        const bool has_vol = SUCCEEDED(self->GetVolume(&vol));
        const bool has_pan = SUCCEEDED(self->GetPan(&dspan));
        if ((has_vol && vol < DSBVOLUME_MAX) || (has_pan && dspan != DSBPAN_CENTER)) {
            out_relative = false;
            if (has_pan) {
                out_pan = std::clamp(static_cast<float>(dspan) / 10000.0f, -1.0f, 1.0f);
            }
            if (has_vol && vol < DSBVOLUME_MAX) {
                const float atten_mb = static_cast<float>(std::clamp(-vol, 0L, 10000L));
                out_dist = std::pow(10.0f, atten_mb / 2000.0f);
            }
        }
    }
}

HRESULT WINAPI hk_Play(IDirectSoundBuffer* self, DWORD reserved1, DWORD priority, DWORD flags) {
    auto& s = st();
    if (s.bus.load(std::memory_order_acquire) != nullptr) {
        PcmDigest binfo{};
        bool found = false;
        ScopedComPtr<IDirectSound3DListener> listener;
        {
            std::scoped_lock lock(s.mtx);
            if (const auto it = s.buffer_info.find(self); it != s.buffer_info.end()) {
                binfo = it->second;
                found = true;
            }
            listener = ScopedComPtr<IDirectSound3DListener>::add_ref(s.listener.get());
        }
        if (found) {
            float dist = 0.0f;
            bool is_rel = true;
            float pan = 0.0f;
            compute_3d_params(self, listener.get(), dist, is_rel, pan);
            if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
                bus->push(binfo.to_play_event(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(self)),
                                              dist, is_rel, pan));
            }
        }
    }
    return s.buf_play.stdcall<HRESULT>(self, reserved1, priority, flags);
}

HRESULT WINAPI hk_Stop(IDirectSoundBuffer* self) {
    auto& s = st();
    if (s.bus.load(std::memory_order_acquire) != nullptr) {
        bool tracked = false;
        {
            std::scoped_lock lock(s.mtx);
            tracked = s.buffer_info.contains(self);
        }
        if (tracked) {
            if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
                bus->push(AudioEvent{
                    .kind = AudioEvent::Kind::Stop,
                    .source_id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(self)),
                });
            }
        }
    }
    return s.buf_stop.stdcall<HRESULT>(self);
}

ULONG WINAPI hk_Release(IDirectSoundBuffer* self) {
    auto& s = st();
    const ULONG ref = s.buf_release.stdcall<ULONG>(self);
    if (ref == 0) {
        bool tracked = false;
        {
            std::scoped_lock lock(s.mtx);
            tracked = (s.buffer_info.erase(self) > 0);
        }
        if (tracked) {
            if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
                bus->push(AudioEvent{
                    .kind = AudioEvent::Kind::Stop,
                    .source_id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(self)),
                });
            }
        }
    }
    return ref;
}

void hook_buffer_vtable(IDirectSoundBuffer* buf) {
    auto& s = st();
    std::scoped_lock lock(s.mtx);
    if (s.vtable_hooked || !buf) return;
    void** vtable = *reinterpret_cast<void***>(buf);
    if (!vtable) return;
    if (!s.buf_release) install_inline_hook(s.buf_release, vtable[kIdxRelease], reinterpret_cast<void*>(&hk_Release));
    if (!s.buf_play) install_inline_hook(s.buf_play, vtable[kIdxPlay], reinterpret_cast<void*>(&hk_Play));
    if (!s.buf_stop) install_inline_hook(s.buf_stop, vtable[kIdxStop], reinterpret_cast<void*>(&hk_Stop));
    if (!s.buf_unlock) install_inline_hook(s.buf_unlock, vtable[kIdxUnlock], reinterpret_cast<void*>(&hk_Unlock));
    s.vtable_hooked = static_cast<bool>(s.buf_release && s.buf_play && s.buf_stop && s.buf_unlock);
    if (s.vtable_hooked) log("dsound: hooked IDirectSoundBuffer::Release/Play/Stop/Unlock");
}

HRESULT WINAPI hk_CreateSoundBuffer(IDirectSound* self, LPCDSBUFFERDESC desc, LPLPDIRECTSOUNDBUFFER out_buf,
                                    LPUNKNOWN outer) {
    auto& s = st();
    const HRESULT hr = s.create_sound_buffer.stdcall<HRESULT>(self, desc, out_buf, outer);
    const bool is_primary = (desc != nullptr && (desc->dwFlags & DSBCAPS_PRIMARYBUFFER) != 0);
    if (SUCCEEDED(hr) && out_buf && *out_buf) {
        if (is_primary) {
            ScopedComPtr<IDirectSound3DListener> l;
            if (SUCCEEDED((*out_buf)->QueryInterface(kIid3DListener, l.put_void())) && l) {
                ScopedComPtr<IDirectSound3DListener> prev;
                {
                    std::scoped_lock lock(s.mtx);
                    prev = std::move(s.listener);
                    s.listener_ds = self;
                    s.listener = std::move(l);
                }
            }
        } else {
            hook_buffer_vtable(*out_buf);
        }
    }
    return hr;
}

HRESULT WINAPI hk_DuplicateSoundBuffer(IDirectSound* self, LPDIRECTSOUNDBUFFER orig, LPLPDIRECTSOUNDBUFFER out_dup) {
    auto& s = st();
    const HRESULT hr = s.duplicate_sound_buffer.stdcall<HRESULT>(self, orig, out_dup);
    if (SUCCEEDED(hr) && orig && out_dup && *out_dup) {
        {
            std::scoped_lock lock(s.mtx);
            if (const auto it = s.buffer_info.find(orig); it != s.buffer_info.end()) {
                s.buffer_info[*out_dup] = it->second;
            }
        }
        hook_buffer_vtable(*out_dup);
    }
    return hr;
}

ULONG WINAPI hk_DsRelease(IDirectSound* self) {
    auto& s = st();
    bool is_our_ds = false;
    {
        std::scoped_lock lock(s.mtx);
        is_our_ds = (self != nullptr && s.listener_ds == self && static_cast<bool>(s.listener));
    }
    if (is_our_ds) {
        // Probe refcount while IDirectSound is still alive; if this Release() is the final one
        // (ref == 1 before the call), release s.listener BEFORE IDirectSound is destroyed.
        const ULONG probe = self->AddRef();
        s.ds_release.stdcall<ULONG>(self);
        if (probe <= 2) {
            ScopedComPtr<IDirectSound3DListener> to_release;
            {
                std::scoped_lock lock(s.mtx);
                if (s.listener_ds == self) {
                    s.listener_ds = nullptr;
                    to_release = std::move(s.listener);
                }
            }
            // to_release releases IDirectSound3DListener here while `self` is still valid.
        }
    }
    return s.ds_release.stdcall<ULONG>(self);
}

void hook_ds_vtable(IDirectSound* ds) {
    auto& s = st();
    std::scoped_lock lock(s.mtx);
    if (s.create_sound_buffer || !ds) return;
    void** vtable = *reinterpret_cast<void***>(ds);
    if (!vtable) return;
    if (!s.ds_release) install_inline_hook(s.ds_release, vtable[kIdxRelease], reinterpret_cast<void*>(&hk_DsRelease));
    if (!s.create_sound_buffer) {
        install_inline_hook(s.create_sound_buffer, vtable[kIdxCreateSoundBuffer],
                            reinterpret_cast<void*>(&hk_CreateSoundBuffer));
    }
    if (!s.duplicate_sound_buffer) {
        install_inline_hook(s.duplicate_sound_buffer, vtable[kIdxDuplicateSoundBuffer],
                            reinterpret_cast<void*>(&hk_DuplicateSoundBuffer));
    }
    if (s.create_sound_buffer) log("dsound: hooked IDirectSound::Release/CreateSoundBuffer/DuplicateSoundBuffer");
}

HRESULT WINAPI hk_DirectSoundCreate(LPCGUID guid, LPDIRECTSOUND* out_ds, LPUNKNOWN outer) {
    auto& s = st();
    const HRESULT hr = s.ds_create.stdcall<HRESULT>(guid, out_ds, outer);
    if (SUCCEEDED(hr) && out_ds && *out_ds) hook_ds_vtable(*out_ds);
    return hr;
}

HRESULT WINAPI hk_DirectSoundCreate8(LPCGUID guid, LPDIRECTSOUND8* out_ds, LPUNKNOWN outer) {
    auto& s = st();
    const HRESULT hr = s.ds_create8.stdcall<HRESULT>(guid, out_ds, outer);
    if (SUCCEEDED(hr) && out_ds && *out_ds) hook_ds_vtable(reinterpret_cast<IDirectSound*>(*out_ds));
    return hr;
}

} // namespace

DirectSoundSensor::DirectSoundSensor(EventBus& bus) {
    st().bus.store(&bus, std::memory_order_release);
}

std::expected<void, std::string> DirectSoundSensor::init() {
    HMODULE ds = GetModuleHandleA("dsound.dll");
    if (!ds) ds = LoadLibraryA("dsound.dll");
    if (!ds) return std::unexpected("dsound.dll not available");

    auto& s = st();
    if (void* p = reinterpret_cast<void*>(GetProcAddress(ds, "DirectSoundCreate"))) {
        install_inline_hook(s.ds_create, p, reinterpret_cast<void*>(&hk_DirectSoundCreate));
    }
    if (void* p8 = reinterpret_cast<void*>(GetProcAddress(ds, "DirectSoundCreate8"))) {
        install_inline_hook(s.ds_create8, p8, reinterpret_cast<void*>(&hk_DirectSoundCreate8));
    }
    if (!s.ds_create && !s.ds_create8) {
        return std::unexpected("failed to hook DirectSoundCreate/8");
    }
    log("dsound: sensor ready");
    return {};
}

void DirectSoundSensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.buf_stop = {};
    s.buf_play = {};
    s.buf_unlock = {};
    s.buf_release = {};
    s.duplicate_sound_buffer = {};
    s.create_sound_buffer = {};
    s.ds_release = {};
    s.ds_create8 = {};
    s.ds_create = {};
    std::scoped_lock lock(s.mtx);
    s.vtable_hooked = false;
    s.listener_ds = nullptr;
    s.listener.reset();
    s.buffer_info.clear();
}

} // namespace retrocc::backends::dsound
