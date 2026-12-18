#pragma once
#include <expected>
#include <string>
#include <string_view>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"

namespace retrocc::backends::xaudio2 {

// Hooks XAudio2 (xaudio2_9.dll / xaudio2_8.dll / xaudio2_7.dll)
// CreateSourceVoice + SubmitSourceBuffer and emits AudioEvent onto the shared EventBus.
class XAudio2Sensor final : public ISensor {
public:
    explicit XAudio2Sensor(EventBus& bus);

    std::string_view name() const noexcept override { return "XAudio2Sensor"; }
    std::expected<void, std::string> init() override;
    void shutdown() override;
};

} // namespace retrocc::backends::xaudio2
