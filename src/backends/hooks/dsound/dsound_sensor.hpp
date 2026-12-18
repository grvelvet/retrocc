#pragma once
#include <expected>
#include <string>
#include <string_view>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"

namespace retrocc::backends::dsound {

// Hooks dsound.dll (DirectSoundCreate / DirectSoundCreate8, CreateSoundBuffer,
// IDirectSoundBuffer::Unlock and Play) and emits AudioEvent onto the shared EventBus.
class DirectSoundSensor final : public ISensor {
public:
    explicit DirectSoundSensor(EventBus& bus);

    std::string_view name() const noexcept override { return "DirectSoundSensor"; }
    std::expected<void, std::string> init() override;
    void shutdown() override;
};

} // namespace retrocc::backends::dsound
