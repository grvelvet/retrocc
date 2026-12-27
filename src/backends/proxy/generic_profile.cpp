#include <windows.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "render_backend.hpp"
#include "retrocc/config.hpp"
#include "retrocc/log.hpp"
#include "retrocc/profile_host.hpp"
#include "retrocc/util.hpp"

#ifdef RETROCC_HOOK_OPENAL
#include "openal_sensor.hpp"
#endif
#ifdef RETROCC_HOOK_DSOUND
#include "dsound_sensor.hpp"
#endif
#ifdef RETROCC_HOOK_MILES
#include "miles_sensor.hpp"
#endif
#ifdef RETROCC_HOOK_CRYSOUND
#include "crysound_sensor.hpp"
#endif
#ifdef RETROCC_HOOK_XAUDIO2
#include "xaudio2_sensor.hpp"
#endif
#ifdef RETROCC_HOOK_WAVEOUT
#include "waveout_sensor.hpp"
#endif
#ifdef RETROCC_HOOK_MEDIA
#include "movie_subs_sensor.hpp"
#endif

namespace {

using namespace retrocc;

struct ProfileManifest {
    std::string name;
    std::string target_exe;
    std::string hooks;
    std::string movie_ext{".ogv"};
    std::string movie_dir{"movie"};
    std::string movie_ignore;
    bool movie_before_open{true};
    bool movie_track_close{false};
};

std::string_view trim_sv(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) sv.remove_prefix(1);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) sv.remove_suffix(1);
    return sv;
}

bool parse_manifest_file(const std::filesystem::path& path, ProfileManifest& out) {
    std::ifstream in(path);
    if (!in) return false;
    bool in_profile = false;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (first) {
            first = false;
            if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        }
        std::string_view sv = trim_sv(line);
        if (sv.empty() || sv.front() == ';' || sv.front() == '#') continue;
        if (sv.front() == '[' && sv.back() == ']') {
            const std::string sec = to_lower_ascii(trim_sv(sv.substr(1, sv.size() - 2)));
            in_profile = (sec == "profile");
            continue;
        }
        if (!in_profile) continue;
        const auto eq = sv.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string key = to_lower_ascii(trim_sv(sv.substr(0, eq)));
        std::string_view val = sv.substr(eq + 1);
        if (const auto semi = val.find(';'); semi != std::string_view::npos) val = val.substr(0, semi);
        if (const auto hash = val.find('#'); hash != std::string_view::npos) val = val.substr(0, hash);
        val = trim_sv(val);

        if (key == "name" && !val.empty()) out.name = std::string(val);
        else if (key == "target_exe") out.target_exe = std::string(val);
        else if (key == "hooks") out.hooks = to_lower_ascii(val);
        else if (key == "movie_ext" && !val.empty()) out.movie_ext = std::string(val);
        else if (key == "movie_dir") out.movie_dir = std::string(val);
        else if (key == "movie_ignore") out.movie_ignore = to_lower_ascii(val);
        else if (key == "movie_before_open") out.movie_before_open = (val == "1" || to_lower_ascii(val) == "true");
        else if (key == "movie_track_close") out.movie_track_close = (val == "1" || to_lower_ascii(val) == "true");
    }
    return true;
}

const ProfileManifest& manifest() {
    static const ProfileManifest m = [] {
        ProfileManifest out;
#ifdef RETROCC_PROFILE_NAME
        out.name = RETROCC_PROFILE_NAME;
#endif
        const auto dir = retrocc_dir();
        if (!parse_manifest_file(dir / "profile.ini", out)) {
            parse_manifest_file(dir / "preset.ini", out);
        }
        return out;
    }();
    return m;
}

bool hook_enabled(const ProfileManifest& m, std::string_view token) {
    if (m.hooks.empty()) return true;
    const std::string low = to_lower_ascii(token);
    std::size_t pos = 0;
    while (pos < m.hooks.size()) {
        const auto next = m.hooks.find_first_of(", ", pos);
        const auto part = (next == std::string::npos) ? std::string_view(m.hooks).substr(pos)
                                                      : std::string_view(m.hooks).substr(pos, next - pos);
        if (part == low) return true;
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return false;
}

std::atomic<bool> g_host_initialized{false};

ProfileHost& host() {
    static ProfileHost& h = *new ProfileHost;
    return h;
}

bool matches_target_exe(const std::string& tex) {
    if (tex.empty() || tex == "*") return true;
    const int needed = MultiByteToWideChar(CP_UTF8, 0, tex.c_str(), -1, nullptr, 0);
    std::wstring wexe(needed > 0 ? static_cast<std::size_t>(needed - 1) : 0, L'\0');
    if (needed > 1) MultiByteToWideChar(CP_UTF8, 0, tex.c_str(), -1, wexe.data(), needed);
    return ProfileHost::is_target_process(wexe);
}

void init() {
    // Load profile.ini and check target_exe on the worker thread (never under OS Loader Lock in DllMain).
    const auto& m = manifest();
    if (!matches_target_exe(m.target_exe)) return;

    auto& h = host();
    g_host_initialized.store(true, std::memory_order_release);
    log("RetroCC zero-C++ profile '{}' loaded, game dir: {}",
        m.name.empty() ? "generic" : m.name, game_dir().string());

    init_config(retrocc_dir() / "config.ini");
    h.load_assets();

#ifdef RETROCC_HOOK_OPENAL
    if (hook_enabled(m, "openal")) h.sensors.push_back(std::make_unique<backends::openal::OpenALSensor>(h.bus));
#endif
#ifdef RETROCC_HOOK_DSOUND
    if (hook_enabled(m, "dsound")) h.sensors.push_back(std::make_unique<backends::dsound::DirectSoundSensor>(h.bus));
#endif
#ifdef RETROCC_HOOK_MILES
    if (hook_enabled(m, "miles")) h.sensors.push_back(std::make_unique<backends::miles::MilesSensor>(h.bus));
#endif
#ifdef RETROCC_HOOK_CRYSOUND
    if (hook_enabled(m, "crysound")) h.sensors.push_back(std::make_unique<backends::crysound::CrySoundSensor>(h.bus));
#endif
#ifdef RETROCC_HOOK_XAUDIO2
    if (hook_enabled(m, "xaudio2")) h.sensors.push_back(std::make_unique<backends::xaudio2::XAudio2Sensor>(h.bus));
#endif
#ifdef RETROCC_HOOK_WAVEOUT
    if (hook_enabled(m, "waveout")) h.sensors.push_back(std::make_unique<backends::waveout::WaveOutSensor>(h.bus));
#endif
#ifdef RETROCC_HOOK_MEDIA
    if (hook_enabled(m, "media")) {
        std::vector<std::string> ignore_list;
        std::size_t pos = 0;
        while (pos < m.movie_ignore.size()) {
            const auto next = m.movie_ignore.find_first_of(", ", pos);
            const auto part = (next == std::string::npos)
                                  ? std::string_view(m.movie_ignore).substr(pos)
                                  : std::string_view(m.movie_ignore).substr(pos, next - pos);
            if (!part.empty()) ignore_list.emplace_back(part);
            if (next == std::string::npos) break;
            pos = next + 1;
        }
        h.sensors.push_back(std::make_unique<backends::media::MovieSubsSensor>(
            h.bus, h.srt, backends::media::MovieSubsSensor::Options{
                              .extension = m.movie_ext,
                              .folder_token = m.movie_dir,
                              .hook_before_open = m.movie_before_open,
                              .track_close_handle = m.movie_track_close,
                              .ignore_prefixes = std::move(ignore_list),
                          }));
    }
#endif

    h.init_sensors();
    backends::render::install_host(h);
}

void shutdown() {
    if (!g_host_initialized.exchange(false, std::memory_order_acq_rel)) return;
    host().shutdown();
}

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    return ProfileHost::run_dll_main(module, reason, {}, &init, &shutdown, reserved);
}
