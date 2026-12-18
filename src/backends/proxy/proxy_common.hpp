#pragma once
#include <windows.h>

#include <array>
#include <filesystem>

namespace retrocc::backends::proxy {

inline HMODULE load_system_dll(const wchar_t* dll_name) {
    std::array<wchar_t, MAX_PATH> sys{};
    const UINT n = GetSystemDirectoryW(sys.data(), static_cast<UINT>(sys.size()));
    if (n == 0 || n >= sys.size()) return nullptr;
    const auto path = std::filesystem::path(std::wstring_view(sys.data(), n)) / dll_name;
    return LoadLibraryW(path.c_str());
}

template <typename Fn>
Fn resolve_export(HMODULE mod, const char* name) {
    return reinterpret_cast<Fn>(GetProcAddress(mod, name));
}

} // namespace retrocc::backends::proxy
