#pragma once
#include <expected>
#include <string>
#include <string_view>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"

namespace retrocc::backends::crysound {

// Hooks FMOD 3 / CrySound (crysound.dll, _CS_* exports) so RetroCC hashes
// individual WAV samples and streams before software mixing into DirectSound.
class CrySoundSensor final : public ISensor {
public:
    explicit CrySoundSensor(EventBus& bus);

    std::string_view name() const noexcept override { return "CrySoundSensor"; }
    std::expected<void, std::string> init() override;
    void poll_state() override;
    void shutdown() override;
};

} // namespace retrocc::backends::crysound
