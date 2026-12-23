#include "render_backends.hpp"
#include "retrocc/log.hpp"

namespace retrocc::backends::render {

std::expected<void, std::string> install(Callbacks cb) {
    int armed = 0;

    // Arm fast export/loader hooks first so Vulkan/OpenGL games don't finish
    // creating their instance/device while DX11/DX9 build dummy devices (~200ms each).
    if (auto r = vk::install(cb); r) {
        ++armed;
    } else {
        log("auto: vulkan hook skipped ({})", r.error());
    }

    if (auto r = gl::install(cb); r) {
        ++armed;
    } else {
        log("auto: gl hook skipped ({})", r.error());
    }

    if (auto r = dx11::install(cb); r) {
        ++armed;
    } else {
        log("auto: dx11 hook skipped ({})", r.error());
    }

    if (auto r = dx9::install(cb); r) {
        ++armed;
    } else {
        log("auto: dx9 hook skipped ({})", r.error());
    }

    if (auto r = dx8::install(cb); r) {
        ++armed;
    } else {
        log("auto: dx8 hook skipped ({})", r.error());
    }

    if (armed == 0) return std::unexpected("auto: no render backend could be armed");
    log("auto: {} render backend hooks armed (DX11/DX9/DX8/OpenGL/Vulkan)", armed);
    return {};
}

void shutdown() {
    dx11::shutdown();
    dx9::shutdown();
    dx8::shutdown();
    gl::shutdown();
    vk::shutdown();
    active_lease_slot().store(0, std::memory_order_release);
}

} // namespace retrocc::backends::render
