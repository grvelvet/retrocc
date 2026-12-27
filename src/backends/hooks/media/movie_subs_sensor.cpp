#include "movie_subs_sensor.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>

#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/config.hpp"
#include "retrocc/input_capture.hpp"
#include "retrocc/log.hpp"
#include "retrocc/util.hpp"

namespace retrocc::backends::media {
namespace {

struct State {
    std::atomic<EventBus*> bus{nullptr};
    std::atomic<const SrtPlayer*> player{nullptr};
    MovieSubsSensor::Options opts;
    std::wstring ext_w;
    std::string ext_a;

    safetyhook::InlineHook create_file_w;
    safetyhook::InlineHook create_file_a;
    safetyhook::InlineHook close_handle;

    std::mutex mtx;
    std::unordered_set<HANDLE> open_handles;
    std::chrono::steady_clock::time_point last_open_at{};
    std::atomic<bool> movie_opened{false};
};

State& st() {
    static State& s = *new State;
    return s;
}

std::string path_to_utf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return u8.empty() ? std::string{} : std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool is_movie_path(const std::filesystem::path& path) {
    const auto& s = st();
    const std::string lower = to_lower_ascii(path_to_utf8(path));
    if (!lower.ends_with(s.ext_a)) return false;

    const std::string& tok = s.opts.folder_token;
    if (tok.empty()) return true;
    return lower.find("\\" + tok + "\\") != std::string::npos ||
           lower.find("/" + tok + "/") != std::string::npos ||
           lower.starts_with(tok + "\\") ||
           lower.starts_with(tok + "/");
}

void on_file_open(const std::filesystem::path& path, HANDLE h) noexcept {
    try {
        auto& s = st();
        EventBus* bus = s.bus.load(std::memory_order_acquire);
        if (bus == nullptr) return;
        if (s.opts.track_close_handle && (h == INVALID_HANDLE_VALUE || h == nullptr)) return;
        if (!is_movie_path(path)) return;

        const std::string stem = path_to_utf8(path.stem());
        const std::string stem_low = to_lower_ascii(stem);
        for (const auto& pfx : s.opts.ignore_prefixes) {
            if (!pfx.empty() && stem_low.starts_with(to_lower_ascii(pfx))) return;
        }
        const std::string parent = path_to_utf8(path.parent_path().filename());
        const auto movies_dir = retrocc_dir() / "lang" / config().lang / "movies";
        auto srt_path = movies_dir / (stem + ".srt");
        if (!parent.empty() && _stricmp(parent.c_str(), s.opts.folder_token.c_str()) != 0) {
            const auto scoped = movies_dir / parent / (stem + ".srt");
            std::error_code ec;
            if (std::filesystem::exists(scoped, ec)) srt_path = scoped;
        }

        {
            std::error_code ec;
            if (!std::filesystem::exists(srt_path, ec)) {
                log("movie: skipped '{}' (no .srt)", stem);
                return;
            }
        }

        bool emit_open = true;
        {
            std::scoped_lock lock(s.mtx);
            if (s.opts.track_close_handle) {
                s.open_handles.insert(h);
                const auto now = std::chrono::steady_clock::now();
                emit_open = !s.movie_opened.load() || (now - s.last_open_at) >= std::chrono::milliseconds(500);
                if (emit_open) s.last_open_at = now;
            } else {
                s.last_open_at = std::chrono::steady_clock::now();
            }
        }
        if (emit_open) {
            s.movie_opened.store(true);
            if (s.opts.track_close_handle) log("movie: opened {} (srt: {})", stem, path_to_utf8(srt_path));
            if (EventBus* cur_bus = s.bus.load(std::memory_order_acquire)) {
                cur_bus->push(MediaEvent{.kind = MediaEvent::Kind::Open, .name = stem, .srt_path = srt_path});
            }
        }
    } catch (...) {
        // Never allow C++ exceptions to unwind across Win32 CreateFileW/A hooks.
    }
}

bool ends_with_ci(std::wstring_view s, std::wstring_view suffix) {
    return s.size() >= suffix.size() &&
           _wcsnicmp(s.data() + (s.size() - suffix.size()), suffix.data(), suffix.size()) == 0;
}

bool ends_with_ci(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() &&
           _strnicmp(s.data() + (s.size() - suffix.size()), suffix.data(), suffix.size()) == 0;
}

HANDLE WINAPI hk_CreateFileW(LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
                             LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
                             DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {
    auto& s = st();
    const bool candidate = lpFileName != nullptr && (dwDesiredAccess & GENERIC_WRITE) == 0 &&
                           ends_with_ci(lpFileName, s.ext_w);
    const bool fire_before = s.opts.hook_before_open && !s.opts.track_close_handle;
    if (candidate && fire_before) {
        on_file_open(std::filesystem::path(lpFileName), nullptr);
    }
    const HANDLE h = s.create_file_w.stdcall<HANDLE>(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
                                                     dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    if (candidate && !fire_before && h != INVALID_HANDLE_VALUE) {
        on_file_open(std::filesystem::path(lpFileName), h);
    }
    return h;
}

HANDLE WINAPI hk_CreateFileA(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
                             LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
                             DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {
    auto& s = st();
    const bool candidate = lpFileName != nullptr && (dwDesiredAccess & GENERIC_WRITE) == 0 &&
                           ends_with_ci(lpFileName, s.ext_a);
    const bool fire_before = s.opts.hook_before_open && !s.opts.track_close_handle;
    if (candidate && fire_before) {
        on_file_open(std::filesystem::path(lpFileName), nullptr);
    }
    const HANDLE h = s.create_file_a.stdcall<HANDLE>(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
                                                     dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    if (candidate && !fire_before && h != INVALID_HANDLE_VALUE) {
        on_file_open(std::filesystem::path(lpFileName), h);
    }
    return h;
}

BOOL WINAPI hk_CloseHandle(HANDLE hObject) {
    auto& s = st();
    bool emit_close = false;
    if (hObject != nullptr && hObject != INVALID_HANDLE_VALUE && s.movie_opened.load()) {
        std::scoped_lock lock(s.mtx);
        if (s.open_handles.erase(hObject) > 0 && s.open_handles.empty()) {
            s.movie_opened.store(false);
            const auto elapsed = std::chrono::steady_clock::now() - s.last_open_at;
            if (elapsed >= std::chrono::milliseconds(500)) {
                emit_close = true;
            }
        }
    }
    if (emit_close) {
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(MediaEvent{.kind = MediaEvent::Kind::Close});
        }
    }
    return s.close_handle.stdcall<BOOL>(hObject);
}

} // namespace

MovieSubsSensor::MovieSubsSensor(EventBus& bus, const SrtPlayer& player, Options opts) {
    auto& s = st();
    s.bus.store(&bus, std::memory_order_release);
    s.player.store(&player, std::memory_order_release);
    s.opts = std::move(opts);
    s.ext_a = to_lower_ascii(s.opts.extension);
    s.opts.folder_token = to_lower_ascii(s.opts.folder_token);
    s.ext_w.assign(s.ext_a.begin(), s.ext_a.end());
}

std::expected<void, std::string> MovieSubsSensor::init() {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32 == nullptr) return std::unexpected("kernel32.dll not found");

    auto hook = [k32](safetyhook::InlineHook& h, const char* name, auto detour) -> std::expected<void, std::string> {
        void* target = reinterpret_cast<void*>(GetProcAddress(k32, name));
        if (target == nullptr) return std::unexpected(std::format("export {} not found", name));
        if (!install_inline_hook(h, target, reinterpret_cast<void*>(detour))) {
            return std::unexpected(std::format("install_inline_hook({}) failed", name));
        }
        return {};
    };

    auto& s = st();
    auto res = hook(s.create_file_w, "CreateFileW", &hk_CreateFileW)
                   .and_then([&] { return hook(s.create_file_a, "CreateFileA", &hk_CreateFileA); });
    if (res && s.opts.track_close_handle) {
        res = hook(s.close_handle, "CloseHandle", &hk_CloseHandle);
    }
    if (!res) {
        s.close_handle = {};
        s.create_file_a = {};
        s.create_file_w = {};
    }
    return res;
}

void MovieSubsSensor::poll_state() {
    auto& s = st();
    const SrtPlayer* player = s.player.load(std::memory_order_acquire);
    if (!s.movie_opened.load() || player == nullptr || !player->is_active()) return;

    std::chrono::steady_clock::time_point opened_at;
    {
        std::scoped_lock lock(s.mtx);
        opened_at = s.last_open_at;
    }
    if ((std::chrono::steady_clock::now() - opened_at) < std::chrono::milliseconds(600)) return;
    if (input_capture::is_captured()) return;

    DWORD fg_pid = 0;
    if (HWND fg = GetForegroundWindow(); !fg || (GetWindowThreadProcessId(fg, &fg_pid), fg_pid != GetCurrentProcessId())) {
        return;
    }

    auto pressed = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    if (pressed(VK_ESCAPE) || pressed(VK_SPACE) || pressed(VK_RETURN) || pressed(VK_LBUTTON)) {
        s.movie_opened.store(false);
        if (EventBus* bus = s.bus.load(std::memory_order_acquire)) {
            bus->push(MediaEvent{.kind = MediaEvent::Kind::Close});
        }
    }
}

bool MovieSubsSensor::is_movie_open() const noexcept {
    return st().movie_opened.load(std::memory_order_relaxed);
}

void MovieSubsSensor::shutdown() {
    auto& s = st();
    s.bus.store(nullptr, std::memory_order_release);
    s.player.store(nullptr, std::memory_order_release);
    s.close_handle = {};
    s.create_file_a = {};
    s.create_file_w = {};
    std::scoped_lock lock(s.mtx);
    s.open_handles.clear();
    s.movie_opened.store(false);
}

} // namespace retrocc::backends::media
