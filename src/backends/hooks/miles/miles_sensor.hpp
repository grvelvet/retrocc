#pragma once
#include <expected>
#include <string>
#include <string_view>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"

namespace retrocc::backends::miles {

// Hooks Miles Sound System (mss32.dll) 3D sample APIs so RetroCC hashes the
// full uncompressed PCM before Miles resamples/streams it in 16 KB DirectSound chunks.
class MilesSensor final : public ISensor {
public:
    explicit MilesSensor(EventBus& bus);

    std::string_view name() const noexcept override { return "MilesSensor"; }
    std::expected<void, std::string> init() override;
    void shutdown() override;
};

} // namespace retrocc::backends::miles
