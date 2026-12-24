#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "retrocc/event_bus.hpp"
#include "retrocc/sensor.hpp"
#include "retrocc/srt_player.hpp"

namespace retrocc::backends::media {

// Watches CreateFileW/A (and optionally CloseHandle) for video files and drives SrtPlayer.
class MovieSubsSensor final : public ISensor {
public:
    struct Options {
        std::string extension{".ogv"};          // e.g. ".ogv" or ".avi"
        std::string folder_token{"movie"};       // e.g. "movie" or "movies"
        bool hook_before_open{true};             // emit Open before calling original CreateFile
        bool track_close_handle{false};          // hook CloseHandle to detect movie end
        std::vector<std::string> ignore_prefixes{}; // lowercase stem prefixes to ignore (e.g. {"menu_bg_"})
    };

    MovieSubsSensor(EventBus& bus, const SrtPlayer& player) : MovieSubsSensor(bus, player, Options{}) {}
    MovieSubsSensor(EventBus& bus, const SrtPlayer& player, Options opts);

    std::string_view name() const noexcept override { return "MovieSubs"; }
    std::expected<void, std::string> init() override;
    void poll_state() override;
    void shutdown() override;
    bool is_movie_open() const noexcept;
};

} // namespace retrocc::backends::media
