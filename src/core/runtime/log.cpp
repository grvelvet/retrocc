#include "retrocc/log.hpp"

#include <windows.h>

#include <chrono>
#include <fstream>
#include <mutex>
#include <string>

#ifndef RETROCC_VERSION
#define RETROCC_VERSION "unknown"
#endif

namespace retrocc {
namespace {

std::mutex& pack_version_mtx() {
    static std::mutex m;
    return m;
}

std::string& pack_version_storage() {
    static std::string s;
    return s;
}

std::filesystem::path& game_dir_storage() {
    static std::filesystem::path dir = [] {
        std::wstring buf(MAX_PATH, L'\0');
        for (;;) {
            const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
            if (n < buf.size()) { buf.resize(n); break; }
            buf.resize(buf.size() * 2);
        }
        return std::filesystem::path(buf).parent_path();
    }();
    return dir;
}

} // namespace

const std::filesystem::path& game_dir() {
    return game_dir_storage();
}

void set_game_dir(const std::filesystem::path& dir) {
    if (!dir.empty()) {
        game_dir_storage() = dir;
    }
}

std::filesystem::path retrocc_dir() {
    return game_dir() / "retrocc";
}

const std::filesystem::path& windows_fonts_dir() {
    static const std::filesystem::path dir = [] {
        std::wstring buf(MAX_PATH, L'\0');
        const UINT n = GetWindowsDirectoryW(buf.data(), static_cast<UINT>(buf.size()));
        if (n > 0 && n < buf.size()) {
            buf.resize(n);
            return std::filesystem::path(buf) / L"Fonts";
        }
        return std::filesystem::path(LR"(C:\Windows\Fonts)");
    }();
    return dir;
}

std::string windows_font_path(std::wstring_view filename) {
    std::error_code ec;
    const auto p = windows_fonts_dir() / filename;
    return std::filesystem::exists(p, ec) ? p.string() : std::string{};
}

std::string_view engine_version() noexcept {
    return RETROCC_VERSION;
}

std::string pack_version() {
    std::scoped_lock lock(pack_version_mtx());
    return pack_version_storage();
}

void refresh_pack_version() {
    std::string ver;
    const auto p = retrocc_dir() / "PACK_VERSION";
    if (std::ifstream in(p, std::ios::binary); in) {
        std::string raw;
        if (std::getline(in, raw)) {
            if (raw.starts_with("\xEF\xBB\xBF")) raw.erase(0, 3);
            while (!raw.empty() && (raw.back() == '\r' || raw.back() == '\n' || raw.back() == ' ' || raw.back() == '\t')) {
                raw.pop_back();
            }
            std::size_t start = 0;
            while (start < raw.size() && (raw[start] == ' ' || raw[start] == '\t')) ++start;
            ver = raw.substr(start);
        }
    }
    std::scoped_lock lock(pack_version_mtx());
    pack_version_storage() = std::move(ver);
}

void log_line(std::string_view line) {
    static std::mutex mtx;
    static std::ofstream out(game_dir() / "retrocc.log", std::ios::out | std::ios::trunc);
    const auto now = std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
    std::scoped_lock lock(mtx);
    out << std::format("[{:%T}] {}\n", now, line);
    out.flush();
}

} // namespace retrocc
