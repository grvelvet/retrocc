#include "retrocc/profile_host.hpp"

#include <windows.h>

#include <atomic>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

#include "retrocc/config.hpp"
#include "retrocc/log.hpp"

namespace retrocc {

bool ProfileHost::is_target_process(std::wstring_view target_exe) {
    if (target_exe.empty()) return true;
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n < buf.size()) {
            buf.resize(n);
            break;
        }
        buf.resize(buf.size() * 2);
    }
    return _wcsicmp(std::filesystem::path(buf).filename().c_str(), std::wstring(target_exe).c_str()) == 0;
}

int ProfileHost::run_dll_main(void* hmodule, unsigned long reason, std::wstring_view target_exe,
                              void (*init_fn)(), void (*shutdown_fn)(), void* reserved) {
    static std::optional<std::jthread> init_thread;
    static std::atomic<bool> init_started{false};
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(static_cast<HMODULE>(hmodule));
        if (init_fn && is_target_process(target_exe)) {
            init_started.store(true, std::memory_order_release);
            init_thread.emplace([init_fn](std::stop_token) { init_fn(); });
        }
        break;
    case DLL_PROCESS_DETACH:
        if (reserved != nullptr) {
            // Process is terminating: never join threads or tear down hooks under loader lock.
            if (init_thread && init_thread->joinable()) init_thread->detach();
        } else {
            // Explicit FreeLibrary unload: never join() under OS Loader Lock (deadlocks LdrShutdownThread).
            if (init_thread && init_thread->joinable()) {
                init_thread->request_stop();
                init_thread->detach();
            }
            init_thread.reset();
            if (init_started.exchange(false, std::memory_order_acq_rel)) {
                // Tear down render/input hooks first so process_frame() stops polling sensors.
                run_shutdown_hooks();
                if (shutdown_fn) shutdown_fn();
            }
        }
        break;
    default:
        break;
    }
    return TRUE;
}

namespace {
std::mutex& shutdown_hooks_mtx() {
    static std::mutex m;
    return m;
}
std::vector<void (*)()>& shutdown_hooks_vec() {
    static std::vector<void (*)()> v;
    return v;
}
} // namespace

void ProfileHost::register_shutdown_hook(void (*fn)()) {
    if (!fn) return;
    std::scoped_lock lock(shutdown_hooks_mtx());
    auto& hooks = shutdown_hooks_vec();
    for (auto* existing : hooks) {
        if (existing == fn) return;
    }
    hooks.push_back(fn);
}

void ProfileHost::run_shutdown_hooks() {
    std::vector<void (*)()> hooks;
    {
        std::scoped_lock lock(shutdown_hooks_mtx());
        hooks.swap(shutdown_hooks_vec());
    }
    for (auto it = hooks.rbegin(); it != hooks.rend(); ++it) {
        if (*it) (*it)();
    }
}

void ProfileHost::load_assets() {
    refresh_pack_version();
    if (const auto& pv = pack_version(); !pv.empty()) {
        log("version: RetroCC v{} | Pack v{}", engine_version(), pv);
    } else {
        log("version: RetroCC v{}", engine_version());
    }
    const auto lang_dir = retrocc_dir() / "lang" / config().lang;
    if (auto r = dict.load(lang_dir); !r) {
        log("dictionary: {}", r.error());
    } else {
        log("dictionary: {} sound lines, {} ui lines ({})", dict.sound_count(), dict.ui_count(), config().lang);
    }
    docs.load(lang_dir / "docs.tsv");
    if (docs.count() > 0) log("doc_manager: {} entries loaded", docs.count());
}

void ProfileHost::reload_all() {
    init_config(retrocc_dir() / "config.ini");
    refresh_pack_version();
    const auto lang_dir = retrocc_dir() / "lang" / config().lang;
    if (auto r = dict.load(lang_dir); !r) {
        log("reload dictionary failed: {}", r.error());
    } else {
        log("reload: {} sound lines, {} ui lines ({})", dict.sound_count(), dict.ui_count(), config().lang);
        subs.clear_gameplay_lines();
        docs.load(lang_dir / "docs.tsv");
    }
}

void ProfileHost::init_sensors() {
    for (auto& sensor : sensors) {
        if (auto r = sensor->init(); !r) {
            log("sensor {} init failed: {}", sensor->name(), r.error());
        } else {
            log("sensor {} ready", sensor->name());
        }
    }
}

void ProfileHost::shutdown() {
    for (auto it = sensors.rbegin(); it != sensors.rend(); ++it) {
        if (*it) (*it)->shutdown();
    }
}

void ProfileHost::process_frame() {
    for (auto& sensor : sensors) {
        sensor->poll_state();
    }

    for (const Event& ev : bus.drain()) {
        std::visit(
            [this](const auto& e) {
                using T = std::decay_t<decltype(e)>;
                if constexpr (std::is_same_v<T, AudioEvent>) {
                    if (!srt.is_active()) subs.on_audio(e, dict);
                } else if constexpr (std::is_same_v<T, MediaEvent>) {
                    srt.on_media(e, &dict);
                    if (e.kind == MediaEvent::Kind::Open && srt.is_active()) {
                        subs.clear_gameplay_lines();
                    }
                } else if constexpr (std::is_same_v<T, DocumentEvent>) {
                    docs.on_document(e);
                } else if constexpr (std::is_same_v<T, UiTextEvent>) {
                    subs.on_ui_text(e, dict);
                }
            },
            ev);
    }

    if (srt.is_active()) {
        snap_.movie_mode = true;
        srt.update(snap_.lines);
        hud_.clear();
    } else {
        snap_.movie_mode = false;
        subs.active_lines(snap_.lines);
        subs.active_hud(hud_);
    }

    ui.render_frame(snap_, hud_, docs.active_card(), &subs, &dict, [this] { reload_all(); });
}

} // namespace retrocc
