#pragma once
#include "render_backend.hpp"

namespace retrocc::backends {

namespace dx11 {
std::expected<void, std::string> install(render::Callbacks cb);
void shutdown();
}
namespace dx9 {
std::expected<void, std::string> install(render::Callbacks cb);
void shutdown();
}
namespace dx8 {
std::expected<void, std::string> install(render::Callbacks cb);
void shutdown();
}
namespace gl {
std::expected<void, std::string> install(render::Callbacks cb);
void shutdown();
}
namespace vk {
std::expected<void, std::string> install(render::Callbacks cb);
void shutdown();
}

} // namespace retrocc::backends
