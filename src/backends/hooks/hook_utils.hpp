#pragma once
#include <utility>

#include <safetyhook.hpp>

namespace retrocc::backends {

// Installs an inline hook without the create_inline() enable-before-assign race:
// creates the hook disabled, moves it into `slot`, then enables it.
inline bool install_inline_hook(safetyhook::InlineHook& slot, void* target, void* detour) {
    if (!target || !detour) return false;
    auto created = safetyhook::InlineHook::create(target, detour, safetyhook::InlineHook::StartDisabled);
    if (!created) return false;
    slot = std::move(*created);
    if (!slot.enable()) {
        slot = {};
        return false;
    }
    return true;
}

} // namespace retrocc::backends
