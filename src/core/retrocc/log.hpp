#pragma once
#include <filesystem>
#include <format>
#include <string_view>
#include <utility>

namespace retrocc {

// Directory of the host executable (the game folder), or an overridden folder in standalone tools.
const std::filesystem::path& game_dir();
void set_game_dir(const std::filesystem::path& dir);

// Base directory for RetroCC assets: <game_dir>/retrocc
std::filesystem::path retrocc_dir();

// System Windows Fonts directory (via GetWindowsDirectoryW).
const std::filesystem::path& windows_fonts_dir();
std::string windows_font_path(std::wstring_view filename);

// Engine build version (from VERSION) and optional game pack version (<game_dir>/retrocc/PACK_VERSION).
std::string_view engine_version() noexcept;
std::string pack_version();
void refresh_pack_version();

void log_line(std::string_view line);

template <typename... Args>
void log(std::format_string<Args...> fmt, Args&&... args) {
    log_line(std::format(fmt, std::forward<Args>(args)...));
}

} // namespace retrocc
