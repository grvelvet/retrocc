#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <utility>

#include "retrocc/log.hpp"
#include "retrocc/profile_host.hpp"

struct ImGuiIO;

namespace retrocc::backends::render {

enum class Api : int {
    None = 0,
    DX11 = 1,
    DX9 = 2,
    GL = 3,
    Vulkan = 4,
    DX8 = 5,
};

struct Callbacks {
    std::function<void(ImGuiIO&, unsigned int screen_height)> on_init_fonts;
    std::function<void()> on_frame;
};

inline std::atomic<std::uint64_t>& active_lease_slot() {
    static std::atomic<std::uint64_t> slot{0};
    return slot;
}

inline std::uint64_t pack_lease(Api api, std::int64_t ms) noexcept {
    constexpr std::uint64_t kMsMask = (1ull << 56) - 1;
    const auto a = static_cast<std::uint64_t>(static_cast<int>(api)) & 0xFFu;
    const auto t = static_cast<std::uint64_t>(ms) & kMsMask;
    return (a << 56) | t;
}

inline Api unpack_api(std::uint64_t packed) noexcept {
    return static_cast<Api>(static_cast<int>(packed >> 56));
}

inline std::int64_t unpack_ms(std::uint64_t packed) noexcept {
    constexpr std::uint64_t kMsMask = (1ull << 56) - 1;
    return static_cast<std::int64_t>(packed & kMsMask);
}

inline std::int64_t steady_now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// Claims the active render API with a 400ms idle lease:
// - Prevents nested driver interop (e.g. Vulkan/GL calling DXGI Present) from double-rendering.
// - Allows seamless runtime GAPI switching (e.g. OpenGL -> Vulkan in video settings) once the previous API stops presenting.
inline bool claim_or_is_active(Api api) {
    constexpr std::int64_t kSwitchLeaseMs = 400;
    const std::int64_t now = steady_now_ms();
    auto& slot = active_lease_slot();
    std::uint64_t cur = slot.load(std::memory_order_acquire);

    for (;;) {
        const Api cur_api = unpack_api(cur);
        const std::int64_t last = unpack_ms(cur);
        if (cur_api != api && cur_api != Api::None && (now - last) <= kSwitchLeaseMs) {
            return false;
        }
        const std::uint64_t next = pack_lease(api, now);
        if (slot.compare_exchange_weak(cur, next, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return true;
        }
    }
}

inline void force_claim(Api api) {
    active_lease_slot().store(pack_lease(api, steady_now_ms()), std::memory_order_release);
}

std::expected<void, std::string> install(Callbacks cb);
void shutdown();

template <typename Host>
inline bool install_host(Host& host, std::function<void(std::function<void()>)> frame_wrapper = {}) {
    Callbacks cb{
        .on_init_fonts = [&host](ImGuiIO& io, unsigned int scr_h) { host.ui.init_fonts(io, scr_h); },
        .on_frame = [&host, wrap = std::move(frame_wrapper)] {
            if (wrap) {
                wrap([&host] { host.process_frame(); });
            } else {
                host.process_frame();
            }
        },
    };
    if (auto r = install(std::move(cb)); !r) {
        log("render::install failed: {}", r.error());
        return false;
    }
    retrocc::ProfileHost::register_shutdown_hook(&shutdown);
    return true;
}

} // namespace retrocc::backends::render
