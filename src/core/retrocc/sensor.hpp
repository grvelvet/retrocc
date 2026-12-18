#pragma once
#include <expected>
#include <string>
#include <string_view>

namespace retrocc {

// Base interface for all game/API sensors (OpenAL, File I/O, Font/HUD, etc.).
class ISensor {
public:
    virtual ~ISensor() = default;
    virtual std::string_view name() const noexcept = 0;
    virtual std::expected<void, std::string> init() = 0;
    virtual void poll_state() {}
    virtual void shutdown() {}
};

} // namespace retrocc
