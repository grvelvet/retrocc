#pragma once
#include <memory>
#include <string_view>
#include <vector>

#include "retrocc/config.hpp"
#include "retrocc/dictionary.hpp"
#include "retrocc/doc_manager.hpp"
#include "retrocc/event_bus.hpp"
#include "retrocc/overlay_ui.hpp"
#include "retrocc/sensor.hpp"
#include "retrocc/srt_player.hpp"
#include "retrocc/subtitle_manager.hpp"

namespace retrocc {

// Shared runtime host for game profiles: owns core managers, sensors, and per-frame event routing.
class ProfileHost {
public:
    EventBus bus;
    Dictionary dict;
    SubtitleManager subs;
    SrtPlayer srt;
    DocManager docs;
    OverlayUI ui;
    std::vector<std::unique_ptr<ISensor>> sensors;

    static bool is_target_process(std::wstring_view target_exe);
    static int run_dll_main(void* hmodule, unsigned long reason, std::wstring_view target_exe,
                            void (*init_fn)(), void (*shutdown_fn)() = nullptr, void* reserved = nullptr);
    static void register_shutdown_hook(void (*fn)());
    static void run_shutdown_hooks();

    void load_assets();
    void reload_all();
    void init_sensors();
    void shutdown();
    void process_frame();

    const Config& default_config() const noexcept { return retrocc::default_config(); }
    Config& mutable_game_preset() noexcept { return retrocc::mutable_game_preset(); }
    const Config& game_preset_config() const noexcept { return retrocc::game_preset_config(); }
    bool has_game_preset() const noexcept { return retrocc::has_game_preset(); }

private:
    SubtitleSnapshot snap_{};
    std::vector<HudLine> hud_{};
};

} // namespace retrocc
