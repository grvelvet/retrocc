#pragma once
#include <expected>
#include <string>
#include <string_view>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"

namespace retrocc::backends::waveout {

// Hooks WinMM waveOutOpen / waveOutWrite / waveOutReset / waveOutClose
// for legacy 90s engines (e.g. Build) that play PCM directly via waveOut.
class WaveOutSensor final : public ISensor {
public:
    explicit WaveOutSensor(EventBus& bus);

    std::string_view name() const noexcept override { return "WaveOutSensor"; }
    std::expected<void, std::string> init() override;
    void shutdown() override;
};

} // namespace retrocc::backends::waveout
