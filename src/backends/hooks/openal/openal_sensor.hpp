#pragma once
#include <expected>
#include <string>
#include <string_view>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"

namespace retrocc::backends::openal {

// Hooks OpenAL (OpenAL32.dll, soft_oal.dll, wrap_oal.dll, or a custom DLL)
// and emits AudioEvent / MediaEvent onto the shared EventBus.
class OpenALSensor final : public ISensor {
public:
    struct Options {
        std::string dll_name{};
        bool capture_stereo_sfx{false};
        bool preload{true};
    };

    explicit OpenALSensor(EventBus& bus);
    OpenALSensor(EventBus& bus, Options opts);

    std::string_view name() const noexcept override { return "OpenALSensor"; }
    std::expected<void, std::string> init() override;
    void shutdown() override;
};

} // namespace retrocc::backends::openal
